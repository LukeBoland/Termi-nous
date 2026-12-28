# Live test of the Network Scanner plugin and the host lookup list, in the running program (see live_harness.py):
#
#   - the window opens with nothing scanned; an address and a port that aren't ones are refused, with Help;
#   - this computer is found with the port of this test's own server open;
#   - added to Telnet: Telnet Hosts... lists it next to Telnet's own host, and its tab connects;
#   - added again (had already), to Web Consoles (the same machine in the lookup list), and to VNC, turned off;
#   - removed from Telnet, it stays for Web Consoles, and Telnet's own host is left as it was;
#   - a long scan is stopped, with the window answering meanwhile;
#   - a machine of the lookup list that every plugin uses is in each one's window next to its own host, and removed in
#     each in turn, the others keep it;
#   - ports: one in the list of port services is named by it and not asked anything; one that isn't is asked for a web
#     page, over http and https (with a certificate Windows doesn't trust), and goes to Web Consoles with the right
#     address; one that serves none stays without a name. The list is edited, and is the same after a restart;
#   - a computer added by hand: refused if it isn't one, listed once, its ports scanned alone, kept by the next scan,
#     and saved for SSH though nothing by that name answers;
#   - new open ports: asked about together once a scan ends, but not one that is a host already; Yes asks which plugin
#     opens each, and they are hosts of it at once; what was answered isn't asked again, and what was cancelled is;
#   - the same with a plugin that is off, a settings.json that can't be written and many ports; and the question waits
#     while Termi-nous's main window is in front (it is brought there for some seconds) or the scanner is minimised.
#
# Only 127.0.0.x is scanned, and only messages are posted. settings.json is put back by the harness.
#
#   python tests\live_scanner_test.py [main] [every_plugin] [ports_and_by_hand] [new_ports] [new_ports_rest]     (all by default)
import ctypes
import json
import os
import socket
import stat
import subprocess
import sys
import tempfile
import threading
import time

from live_dialogs import (IDCANCEL, IDOK, WM_COMMAND, class_of, click_button, dismiss_box, listview_rows, listview_select, message_boxes,
                          shot_window, text_of, wait_until)
from live_editors_test import CB_GETCOUNT, click, closed, combo_items, fill, palette, saved, window
from live_harness import hosts_of, DEFAULT_EXE, Live, pane, to_front, user32
from live_help_test import helped
from live_web_consoles_test import Server, make_certificate

CB_SETCURSEL, WM_GETTEXTLENGTH = 0x014E, 0x000E
RANGE, PORTS, SCAN, STATUS, HOSTS, ADD_AS, ADD = 400, 401, 402, 404, 405, 406, 407
SERVICES, HAND, ADD_BY_HAND, SCAN_SELECTED = 408, 409, 410, 411
TITLE = 'Network Scanner'
OWN = {'name': 'Own host', 'host': '192.0.2.1', 'port': 2323, 'oddValue': [1, 'two']}


def status(d):
    return text_of(user32.GetDlgItem(d, STATUS))


def refused(t, d, says, section, button=SCAN):
    click(d, button)
    boxes = wait_until(lambda: [b for b in message_boxes(t.proc.pid, TITLE) if b[0] != d], 5.0) or []
    t.check(bool(boxes) and says in boxes[0][1], 'refused, naming "%s"' % says, repr(boxes))
    for box, _ in boxes:
        t.check(click_button(box, 'Help'), 'with a Help button')
        helped(t, 'the refusal', TITLE, section)
        dismiss_box(box)


def new_ports_box(t, d, wait=2.0):
    """The box that asks about new ports, and its text; (None, '') if there is none."""
    boxes = wait_until(lambda: [b for b in message_boxes(t.proc.pid, TITLE) if b[0] != d], wait) or []
    return boxes[0] if boxes else (None, '')


def say_no(t, d):
    box, text = new_ports_box(t, d)
    if box:
        t.check('direct connection' in text and click_button(box, 'No'), 'No to the new ports', text)
        wait_until(lambda: user32.IsWindowEnabled(d), 4.0)


def add(t, d, label, says):
    combo = user32.GetDlgItem(d, ADD_AS)
    items = combo_items(d, ADD_AS)
    if not t.check(label in items, 'it can be added to "%s"' % label, repr(items)):
        return
    user32.SendMessageW(combo, CB_SETCURSEL, items.index(label), 0)
    click(d, ADD)
    t.check(wait_until(lambda: says in status(d), 5.0), 'the answer says "%s"' % says, status(d))


def listed(t, command, title):
    """The rows of a plugin's window of hosts, and the window."""
    palette(t, command)
    d = window(title)
    t.check(bool(d), command + ' opened')
    return (listview_rows(user32.GetDlgItem(d, 300), t.proc.pid, 2) if d else []), d


# Plugin id, its command, its window's title, and its own list with a host in it.
WINDOWS = [
    ('ssh', 'SSH Hosts and Tunnels...', 'SSH Hosts and Tunnels', 'hosts'),
    ('telnet', 'Telnet Hosts...', 'Telnet Hosts', 'telnetHosts'),
    ('rdp', 'Remote Desktop Hosts...', 'Remote Desktop Hosts', 'rdpHosts'),
    ('vnc', 'VNC Hosts...', 'VNC Hosts', 'vncHosts'),
    ('rcon', 'RCON Servers...', 'RCON Game Servers', 'rconServers'),
    ('webconsoles', 'Web Consoles...', 'Web Consoles', 'webConsoles'),
    ('cloud', 'Cloud Hosts, Profiles & Regions...', 'Cloud & VMs', 'cloud'),
]


def every_plugin():
    own = {'name': 'Own', 'host': '192.0.2.1'}
    settings = {key: [own] for _, _, _, key in WINDOWS}
    settings['ftpSites'] = [own]
    settings['webConsoles'] = [{'name': 'Own', 'url': 'http://192.0.2.1/'}]
    settings['cloud'] = {'hyperv': False, 'awsSsm': False, 'azure': False, 'gcp': False,
                         'hosts': [{'name': 'Own', 'provider': 'azure', 'target': 'own-vm', 'resourceGroup': 'rg'}]}
    parts = {plugin: {} for plugin, _, _, _ in WINDOWS}
    parts.update({'ftp': {}, 'webconsoles': {'url': 'https://{host}:5001/'},
                  'cloud': {'provider': 'azure', 'target': 'shared-vm', 'resourceGroup': 'rg'}})
    settings.update({'tunnels': [], 'disabledPlugins': [],
                     'hostLookup': [{'name': 'Shared box', 'host': '192.0.2.9', 'plugins': parts}]})
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=settings) as t:
        palette(t, 'FTP Sites...')
        ftp = window('FTP')
        sites = combo_items(ftp, 100) if ftp else []
        t.check(len(sites) == 2 and 'Own' in sites[0] and 'Shared box' in sites[1], 'FTP offers both', repr(sites))
        if ftp:
            user32.PostMessageW(ftp, 0x0010, 0, 0)  # WM_CLOSE
            closed(ftp)
        for plugin, command, title, key in WINDOWS:
            rows, d = listed(t, command, title)
            names = [r[0] for r in rows]
            if not t.check(names == ['Own', 'Shared box'], '%s lists both' % title, repr(rows)):
                if d:
                    click(d, IDCANCEL)
                    closed(d)
                continue
            listview_select(user32.GetDlgItem(d, 300), t.proc.pid, 1)
            click(d, 303)
            wait_until(lambda: len(listview_rows(user32.GetDlgItem(d, 300), t.proc.pid, 1)) == 1, 4.0)
            click(d, IDOK)
            closed(d)
            del parts[plugin]
            left = lambda: sorted(next((r for r in saved(t, 'hostLookup') or [] if r['name'] == 'Shared box'), {}).get('plugins', {}))
            t.check(wait_until(lambda: left() == sorted(parts), 5.0), 'removed there, the others keep it', repr(left()))
            mine = hosts_of(saved(t, None), plugin)
            t.check([h.get('name') for h in mine] == ['Own'], 'and its own host is still there', json.dumps(mine))
    return t.failures


class Plain:
    """A server that isn't a web server: it says one line. `asked`: what was requested of it; `greeted`: those who stayed."""

    def __init__(self, address='127.0.0.1'):
        self.server = socket.create_server((address, 0))
        self.port = self.server.getsockname()[1]
        self.asked, self.greeted = [], []
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        while True:
            try:
                s, _ = self.server.accept()
            except OSError:
                return
            threading.Thread(target=self.talk, args=(s,), daemon=True).start()

    def talk(self, s):
        try:
            s.sendall(b'scanner test server\r\n')
            s.settimeout(3)
            got = s.recv(100)
            if got.startswith((b'GET ', b'\x16')):  # a request, or the start of TLS
                self.asked.append(got)
                s.close()
            elif got:
                self.greeted.append(True)
        except socket.timeout:
            self.greeted.append(True)
        except OSError:
            pass


def scan(t, d, address, ports, button=SCAN, answer=True):
    """Scans, and gives the rows of the list once it has finished. Unless `answer` is False, says No to new ports."""
    if address:
        fill(d, RANGE, address)
    fill(d, PORTS, ', '.join(map(str, ports)))
    user32.PostMessageW(d, WM_COMMAND, button, 0)  # Windows ignores BM_CLICK while the dialog isn't the active window
    wait_until(lambda: status(d).startswith('Scanning:'), 1.0, 0.05)
    t.check(wait_until(lambda: status(d).startswith('Finished:'), 20.0), 'a scan finishes', status(d))
    if answer:
        say_no(t, d)
    return listview_rows(user32.GetDlgItem(d, HOSTS), t.proc.pid, 3)


def open_scanner(t):
    palette(t, 'Network Scanner...')
    d = window(TITLE)
    t.check(bool(d), 'Network Scanner... opened')
    time.sleep(0.5)
    return d


def edit_services(t, d):
    click(d, SERVICES)
    services = window('Port Services')
    t.check(bool(services), 'Port Services... opened')
    return services


def ports_and_by_hand():
    plain, other = Plain(), Plain('127.0.0.9')
    with tempfile.TemporaryDirectory() as folder:
        web, secure = Server(), Server(make_certificate(folder))
    ports = sorted([plain.port, web.port, secure.port])
    shown = lambda names: ', '.join('%d%s' % (p, names.get(p, '')) for p in ports)
    pages = {web.port: ' web page', secure.port: ' web page (HTTPS)'}
    with Live(tabs=[pane('Command Prompt')], start_wait=5,
              settings={'hosts': [], 'webConsoles': [], 'hostLookup': [], 'portServices': None, 'disabledPlugins': []}) as t:
        d = open_scanner(t)
        hosts = user32.GetDlgItem(d, HOSTS)
        rows = scan(t, d, '127.0.0.1', ports)
        t.check(len(rows) == 1 and rows[0][2] == shown(pages), 'the web pages are found, and the other has no name', repr(rows))
        t.check(len(plain.asked) == 2, 'the other was asked over http and https', repr(plain.asked))
        listview_select(hosts, t.proc.pid, 0)
        time.sleep(0.5)
        shot_window('scanner-web', d)
        add(t, d, 'Web Consoles, port %d' % secure.port, 'is added to Web Consoles')
        add(t, d, 'Web Consoles, port %d' % web.port, 'is added to Web Consoles')
        urls = lambda: [h['url'] for h in hosts_of(saved(t, None), 'webconsoles')]
        wait_until(lambda: len(urls()) == 2, 4.0)  # the answer reads the same as the last one
        t.check(urls() == ['https://127.0.0.1:%d/' % secure.port, 'http://127.0.0.1:%d/' % web.port] and len(saved(t, 'hostLookup')) == 1,
                'each with its address, of one computer', repr(urls()))

        services = edit_services(t, d)
        lv = user32.GetDlgItem(services, 300)
        before = listview_rows(lv, t.proc.pid, 3)
        t.check(['22', 'SSH', 'SSH'] in before and ['443', 'Web page (HTTPS)', 'Web Consoles, https'] in before, 'it has the built-in list')
        shot_window('scanner-services', services)
        click(services, 301)
        editor = window('Add Port Service')
        time.sleep(0.5)
        for number, name, says in (('0', 'x', '1 to 65535'), ('70000', 'x', '1 to 65535'), ('22', 'x', 'already'), (str(plain.port), '', 'name')):
            fill(editor, 140, number)
            fill(editor, 141, name)
            click(editor, IDOK)
            boxes = wait_until(lambda: [b for b in message_boxes(t.proc.pid, TITLE) if b[0] != d], 5.0) or []
            t.check(bool(boxes) and says in boxes[0][1], 'refused: port %s called "%s"' % (number, name), repr(boxes))
            for box, _ in boxes:
                dismiss_box(box)
        fill(editor, 141, 'My SSH')
        uses = combo_items(editor, 142)
        user32.SendMessageW(user32.GetDlgItem(editor, 142), CB_SETCURSEL, uses.index('SSH'), 0)
        click(editor, IDOK)
        t.check(closed(editor), 'a good entry is taken')
        rows = listview_rows(lv, t.proc.pid, 3)
        listview_select(lv, t.proc.pid, rows.index(['21', 'FTP', 'FTP']))
        click(services, 303)
        wait_until(lambda: len(listview_rows(lv, t.proc.pid, 1)) == len(before), 4.0)
        listview_select(lv, t.proc.pid, [r[0] for r in before].index('3306') - 1)
        click(services, 302)
        editor = window('Edit Port Service')
        time.sleep(0.5)
        fill(editor, 141, 'My database')
        click(editor, IDOK)
        closed(editor)
        click(services, IDOK)
        t.check(closed(services), 'and the list')
        mine = saved(t, 'portServices') or []
        t.check({'port': plain.port, 'name': 'My SSH', 'plugin': 'ssh'} in mine and {'port': 3306, 'name': 'My database'} in mine and
                not [s for s in mine if s['port'] == 21], 'one added, one changed and one removed, in settings.json', json.dumps(mine)[:400])
        named = {**pages, plain.port: ' My SSH'}
        t.check(wait_until(lambda: listview_rows(hosts, t.proc.pid, 3)[0][2] == shown(named), 4.0), 'the port has its new name at once')
        plain.asked.clear()
        rows = scan(t, d, '127.0.0.1', ports)
        t.check(rows[0][2] == shown(named) and not plain.asked, 'and is not asked for a web page any more', repr((rows, plain.asked)))

        # By hand.
        for typed, says in (('', 'Type the name'), ('10.0.0.0/24', 'one computer'), ('http://box', 'without http://')):
            fill(d, HAND, typed)
            refused(t, d, says, 'Adding a computer by hand', ADD_BY_HAND)
        fill(d, HAND, 'tn-live-box.invalid')
        click(d, ADD_BY_HAND)
        t.check(wait_until(lambda: 'tn-live-box.invalid is in the list.' in status(d), 4.0), 'a computer that answers nothing is listed', status(d))
        add(t, d, 'SSH, its usual port', 'tn-live-box.invalid is added to SSH')
        fill(d, HAND, 'TN-LIVE-BOX.invalid')
        click(d, ADD_BY_HAND)
        t.check(wait_until(lambda: 'already' in status(d), 4.0), 'but only once', status(d))
        fill(d, HAND, '127.0.0.9')
        click(d, ADD_BY_HAND)
        wait_until(lambda: '127.0.0.9 is in' in status(d), 4.0)
        rows = scan(t, d, None, [other.port], SCAN_SELECTED)
        t.check(len(rows) == 3 and rows[2][0] == '127.0.0.9' and rows[2][2] == str(other.port) and rows[0][2] == shown(named),
                'its ports are scanned, and the others left as they are', repr(rows))
        shot_window('scanner-by-hand', d)
        t.check(user32.IsWindowEnabled(user32.GetDlgItem(d, SCAN_SELECTED)), 'and it can be scanned again')
        rows = scan(t, d, '127.0.0.1', [plain.port])
        t.check(len(rows) == 3 and rows[0][1] == 'tn-live-box.invalid' and rows[1][0] == '127.0.0.9' and rows[2][0] == '127.0.0.1',
                'the next scan keeps those added by hand', repr(rows))
        rows, ssh = listed(t, 'SSH Hosts and Tunnels...', 'SSH Hosts and Tunnels')
        t.check('tn-live-box.invalid' in [r[0] for r in rows], 'SSH has the one added by hand', repr(rows))
        click(ssh, IDCANCEL)
        closed(ssh)
        user32.PostMessageW(t.hwnd, 0x0010, 0, 0)  # WM_CLOSE
        t.proc.wait(15)
        kept = json.load(open(t.settings_path, encoding='utf-8'))
        failures = t
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=kept) as t:
        d = open_scanner(t)
        services = edit_services(t, d)
        lv = user32.GetDlgItem(services, 300)
        rows = listview_rows(lv, t.proc.pid, 3)
        t.check([str(plain.port), 'My SSH', 'SSH'] in rows and ['3306', 'My database', ''] in rows and '21' not in [r[0] for r in rows],
                'after a restart the list is as it was edited')
        click(services, 304)
        t.check(wait_until(lambda: listview_rows(lv, t.proc.pid, 3) == before, 4.0), 'Built-in List brings the first one back')
        click(services, IDOK)
        closed(services)
        t.check(wait_until(lambda: saved(t, 'portServices') is None, 4.0), 'and nothing of it is saved')
        click(d, IDCANCEL)
    return failures.failures + t.failures


def new_ports():
    saved_one, plain, late, web = Plain(), Plain(), Plain(), Server()
    ports = [saved_one.port, plain.port, web.port]
    with Live(tabs=[pane('Command Prompt')], start_wait=5,
              settings={'telnetHosts': [{'name': 'Mine', 'host': '127.0.0.1', 'port': saved_one.port}], 'webConsoles': [], 'hostLookup': [],
                        'portServices': None, 'scannedPorts': None, 'disabledPlugins': []}) as t:
        d = open_scanner(t)
        labels = lambda w: {r[1]: r[2] for r in listview_rows(user32.GetDlgItem(w, 300), t.proc.pid, 3)}

        def asked_and_yes():
            box, text = new_ports_box(t, d, 5.0)
            t.check(bool(box) and '2 new open ports' in text and str(plain.port) in text and '%d web page' % web.port in text and
                    str(saved_one.port) not in text, 'it asks about the two new ports, not the one that is a host', text)
            if box:
                shot_window('scanner-new-ports', box)
                click_button(box, 'Yes')
            w = window('Open Ports With')
            t.check(bool(w), 'Yes asks which plugins')
            time.sleep(0.5)
            return w

        scan(t, d, '127.0.0.1', ports, answer=False)
        w = asked_and_yes()
        t.check(labels(w) == {str(plain.port): "(don't add)", '%d web page' % web.port: 'Web Consoles, http'}, 'with the likeliest chosen',
                repr(labels(w)))
        shot_window('scanner-open-with', w)
        click(w, IDCANCEL)
        t.check(closed(w) and wait_until(lambda: 'Nothing was added' in status(d), 4.0), 'Cancel adds nothing', status(d))
        t.check([h['name'] for h in hosts_of(saved(t, None), 'telnet')] == ['Mine'] and saved(t, 'scannedPorts') is None, 'and saves nothing')

        scan(t, d, '127.0.0.1', ports, answer=False)
        w = asked_and_yes()
        rows = listview_rows(user32.GetDlgItem(w, 300), t.proc.pid, 3)
        listview_select(user32.GetDlgItem(w, 300), t.proc.pid, [r[1] for r in rows].index(str(plain.port)))
        time.sleep(0.3)
        combo = user32.GetDlgItem(w, 150)
        user32.SendMessageW(combo, CB_SETCURSEL, combo_items(w, 150).index('Telnet'), 0)
        user32.SendMessageW(w, WM_COMMAND, (1 << 16) | 150, combo)  # CBN_SELCHANGE
        t.check(wait_until(lambda: labels(w).get(str(plain.port)) == 'Telnet', 4.0), 'another plugin is chosen', repr(labels(w)))
        click(w, IDOK)
        t.check(closed(w) and wait_until(lambda: '2 ports are in' in status(d), 5.0), 'OK adds both', status(d))
        shared = saved(t, 'hostLookup') or []
        telnets = hosts_of(saved(t, None), 'telnet')
        t.check(len(shared) == 1 and [h['port'] for h in telnets] == [saved_one.port, plain.port] and
                [h['url'] for h in hosts_of(saved(t, None), 'webconsoles')] == ['http://127.0.0.1:%d/' % web.port], 'as hosts of those plugins', json.dumps(shared))
        t.check(saved(t, 'scannedPorts') == {'127.0.0.1': sorted([plain.port, web.port])}, 'and remembers them', json.dumps(saved(t, 'scannedPorts')))
        plain.greeted.clear()
        subprocess.run([os.path.abspath(DEFAULT_EXE), '--profile', 'Telnet: ' + telnets[-1]['name']], timeout=15, check=False)
        t.check(wait_until(lambda: plain.greeted, 10.0), 'the new Telnet host connects')
        t.give_back_foreground()

        scan(t, d, '127.0.0.1', ports, answer=False)
        t.check(new_ports_box(t, d)[0] is None, 'the next scan has nothing to ask')
        scan(t, d, '127.0.0.1', ports + [late.port], answer=False)
        box, text = new_ports_box(t, d, 5.0)
        t.check(bool(box) and 'A new open port' in text and str(late.port) in text and str(plain.port) not in text, 'one more port is asked about alone', text)
        if box:
            click_button(box, 'No')
        t.check(wait_until(lambda: 'No new ports were added' in status(d), 4.0), 'No adds nothing', status(d))
        scan(t, d, '127.0.0.1', ports + [late.port], answer=False)
        t.check(new_ports_box(t, d)[0] is None, 'and is remembered')
        t.check(json.dumps(saved(t, 'hostLookup')) == json.dumps(shared), 'with the hosts as they were')
        click(d, IDCANCEL)
        t.check(closed(d), 'the window closes')
    return t.failures


def idle_seconds():
    """How long nobody has used the real mouse or keyboard."""
    last = (ctypes.c_uint * 2)(8, 0)  # LASTINPUTINFO
    user32.GetLastInputInfo(ctypes.byref(last))
    return ((ctypes.windll.kernel32.GetTickCount() - last[1]) & 0xFFFFFFFF) / 1000


def new_ports_rest():
    """A plugin that is off, hosts that can't be added, answers that can't be saved, many ports, and when the question waits."""
    one, two = Plain(), Plain()
    many = [Plain() for _ in range(14)]
    settings = {'telnetHosts': [], 'webConsoles': [], 'hostLookup': [], 'portServices': None, 'scannedPorts': None, 'disabledPlugins': ['telnet']}
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=settings) as t:
        d = open_scanner(t)
        rows = lambda w: listview_rows(user32.GetDlgItem(w, 300), t.proc.pid, 3)

        def choose(ports, plugin, rows_to_change):
            """Scans, says Yes, has `plugin` open those rows, and OK."""
            scan(t, d, '127.0.0.1', ports, answer=False)
            box, text = new_ports_box(t, d, 5.0)
            if not t.check(bool(box), 'it asks', status(d)):
                return ''
            click_button(box, 'Yes')
            w = window('Open Ports With')
            time.sleep(0.5)
            lines = user32.GetDlgItem(w, 300)
            for row in rows_to_change:
                listview_select(lines, t.proc.pid, row)
            time.sleep(0.3)
            combo = user32.GetDlgItem(w, 150)
            user32.SendMessageW(combo, CB_SETCURSEL, combo_items(w, 150).index(plugin), 0)
            user32.SendMessageW(w, WM_COMMAND, (1 << 16) | 150, combo)  # CBN_SELCHANGE
            time.sleep(0.5)
            t.check([r[2] for r in rows(w)] == [plugin if i in rows_to_change else "(don't add)" for i in range(len(rows(w)))], 'the plugin is chosen',
                    repr(rows(w)))
            click(w, IDOK)
            t.check(closed(w), 'OK closes it')
            return text

        # A plugin that is turned off.
        choose([one.port], 'Telnet', [0])
        t.check(wait_until(lambda: status(d).startswith('1 port is saved. Telnet is turned off'), 4.0), 'it says that the plugin is off', status(d))
        shared = saved(t, 'hostLookup') or []
        t.check(len(shared) == 1 and shared[0]['plugins'].get('telnet', {}).get('port') == one.port, 'and the host is there for it', json.dumps(shared))

        # settings.json can't be written: nothing is added or remembered.
        os.chmod(t.settings_path, stat.S_IREAD)
        try:
            choose([two.port], 'Telnet', [0])
            t.check(wait_until(lambda: "couldn't be added to Telnet" in status(d), 4.0), "a host that can't be saved is said", status(d))
        finally:
            os.chmod(t.settings_path, stat.S_IWRITE)
        t.check(len(saved(t, 'hostLookup')) == 1 and saved(t, 'scannedPorts') == {'127.0.0.1': [one.port]}, 'and is not taken as answered',
                json.dumps(saved(t, 'scannedPorts')))

        # The question waits while the main window is in front, and while the scanner is minimised.
        def cancel(box):
            """Yes, then Cancel, so that it is asked again."""
            w = None
            for _ in range(4):  # Windows ignores the first click on a box that isn't active
                w = w or (click_button(box, 'Yes') and window('Open Ports With', 1.5))
            time.sleep(0.5)
            if t.check(bool(w), 'Yes opens the window'):
                click(w, IDCANCEL)
                t.check(closed(w), 'and Cancel closes it')

        for what, hide, show, hidden in (
                ('Termi-nous is in front', lambda: to_front(t.hwnd), lambda: to_front(d), lambda: user32.GetForegroundWindow() == t.hwnd),
                ('the scanner is minimised', lambda: user32.ShowWindow(d, 6), lambda: user32.ShowWindow(d, 9), lambda: bool(user32.IsIconic(d)))):
            if what.endswith('in front') and not wait_until(lambda: idle_seconds() > 15, 60.0, 1.0):
                print('NOT CHECKED: the question waits while %s (the PC is in use)' % what)
                continue
            for _ in range(4):  # another program may come to the front meanwhile, and then it is right to ask
                hide()
                scan(t, d, '127.0.0.1', [two.port], answer=False)
                early = wait_until(lambda: new_ports_box(t, d, 0.05)[0] or not hidden(), 3.0)
                if not early or hidden():
                    break
                print('       in front instead: ' + class_of(user32.GetForegroundWindow()))
                show()
                box = new_ports_box(t, d, 5.0)[0]
                if box:
                    cancel(box)
            t.check(not early and hidden(), 'the question waits while ' + what, 'asked or shown: %r, still so: %s' % (early, hidden()))
            show()
            box, text = new_ports_box(t, d, 5.0)
            t.check(bool(box) and str(two.port) in text, 'and comes after', text)
            if box:
                cancel(box)
            t.give_back_foreground()

        # Many ports: the box names twelve, the window lists all, and all can be changed together.
        text = choose([p.port for p in many], 'SSH', range(len(many)))
        t.check('14 new open ports' in text and 'and 2 more' in text, 'the box says how many more there are', text)
        t.check(wait_until(lambda: status(d).startswith('14 ports are in'), 40.0), 'all of them are added', status(d))
        t.check(len(saved(t, 'scannedPorts')['127.0.0.1']) == 15, 'and remembered', json.dumps(saved(t, 'scannedPorts')))
        names = [h['name'] for h in hosts_of(saved(t, None), 'ssh')]
        t.check(len(names) == len(set(names)) == 14, 'each host with a name of its own', repr(names))
        click(d, IDCANCEL)
        t.check(closed(d), 'the window closes')
    return t.failures


def here(t):
    """The records of this computer, by address."""
    return [r for r in saved(t, 'hostLookup') or [] if r.get('host') == '127.0.0.1']


def main():
    plain = Plain()
    port, greeted = plain.port, plain.greeted
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5,
                  settings={'telnetHosts': [OWN], 'webConsoles': [], 'vncHosts': [], 'hostLookup': [],
                            'disabledPlugins': ['vnc']}) as t:
            palette(t, 'Network Scanner...')
            d = window(TITLE)
            if not t.check(bool(d), 'Network Scanner... opened'):
                return t.failures
            time.sleep(1.0)
            t.check('Nothing is scanned' in status(d) and not listview_rows(user32.GetDlgItem(d, HOSTS), t.proc.pid, 3),
                    'nothing is scanned by itself', status(d))
            print('suggested: %s' % ('a range' if user32.SendMessageW(user32.GetDlgItem(d, RANGE), WM_GETTEXTLENGTH, 0, 0) else 'nothing'))

            fill(d, RANGE, '127.0.0.300')
            refused(t, d, '127.0.0.300', 'Addresses to scan')
            fill(d, RANGE, '127.0.0.1')
            fill(d, PORTS, '70000')
            refused(t, d, '70000', 'Ports to look for')

            fill(d, PORTS, '1-2, %d-%d' % (port, port))  # ranges
            click(d, SCAN)
            t.check(wait_until(lambda: status(d).startswith('Finished: 1 computer in the list.'), 15.0), 'the scan finishes', status(d))
            say_no(t, d)
            hosts = user32.GetDlgItem(d, HOSTS)
            rows = listview_rows(hosts, t.proc.pid, 3)
            t.check(len(rows) == 1 and rows[0][0] == '127.0.0.1' and rows[0][2] == str(port), 'this computer, with the port', repr(rows))
            t.check(user32.SendMessageW(user32.GetDlgItem(d, ADD_AS), CB_GETCOUNT, 0, 0) == 0, 'nothing to add before one is selected')
            listview_select(hosts, t.proc.pid, 0)
            time.sleep(0.5)
            add(t, d, 'Telnet, port %d' % port, 'is added to Telnet')
            shot_window('scanner', d)
            shared = here(t)
            t.check(len(shared) == 1 and shared[0].get('host') == '127.0.0.1' and
                    shared[0].get('plugins', {}).get('telnet', {}).get('port') == port, 'it is in the host lookup list',
                    json.dumps(shared))
            name = shared[0]['name'] if shared else '?'
            t.check([h['name'] for h in hosts_of(saved(t, None), 'telnet')] == ['Own host', name], 'and Telnet has both', json.dumps(shared))
            add(t, d, 'Telnet, port %d' % port, 'Telnet has it already')
            add(t, d, 'Web Consoles, port %d' % port, 'is added to Web Consoles')
            add(t, d, 'VNC, port %d' % port, 'turned off')
            shared = here(t)
            t.check(len(shared) == 1 and sorted(shared[0]['plugins']) == ['telnet', 'vnc', 'webconsoles'],
                    'one machine there, with its three plugins', json.dumps(shared))

            t.check(not greeted, 'the scan does not stay')
            subprocess.run([os.path.abspath(DEFAULT_EXE), '--profile', 'Telnet: ' + name], timeout=15, check=False)
            t.check(wait_until(lambda: greeted, 10.0), 'its Telnet tab connects, with no restart')
            t.give_back_foreground()  # which --profile gives to the panel

            rows, web = listed(t, 'Web Consoles...', 'Web Consoles')
            t.check([name, 'http://127.0.0.1:%d/' % port] in rows, 'Web Consoles lists it', repr(rows))
            t.check(not user32.IsWindowEnabled(t.hwnd), 'the panel waits for that window')
            user32.PostMessageW(d, WM_COMMAND, ADD, 0)  # BM_CLICK does nothing in a window that isn't active
            t.check(wait_until(lambda: 'Close the window' in status(d), 4.0), 'nothing is added under an open list of hosts', status(d))
            click(web, IDCANCEL)
            closed(web)
            rows, telnet = listed(t, 'Telnet Hosts...', 'Telnet Hosts')
            t.check([r[0] for r in rows] == ['Own host', name], "Telnet Hosts lists it after Telnet's own", repr(rows))
            if len(rows) == 2:
                listview_select(user32.GetDlgItem(telnet, 300), t.proc.pid, 1)
                click(telnet, 303)
                wait_until(lambda: len(listview_rows(user32.GetDlgItem(telnet, 300), t.proc.pid, 2)) == 1, 4.0)
                click(telnet, IDOK)
                closed(telnet)
                gone = wait_until(lambda: 'telnet' not in here(t)[0]['plugins'], 5.0)
                t.check(gone and 'webconsoles' in here(t)[0]['plugins'], 'removed from Telnet, it stays for the others',
                        json.dumps(saved(t, 'hostLookup')))
                # Telnet's window writes what it knows of its own hosts, as it always has: the odd value goes.
                t.check([h['name'] for h in hosts_of(saved(t, None), 'telnet')] == ['Own host'], "and Telnet's own host is still there",
                        json.dumps(saved(t, 'hostLookup')))

            fill(d, RANGE, '127.0.0.0/24')
            fill(d, PORTS, '1-3000')
            click(d, SCAN)
            t.check(wait_until(lambda: status(d).startswith('Scanning:'), 5.0), 'a long scan is under way', status(d))
            slowest = 0
            for _ in range(20):
                start = time.time()
                status(d)
                slowest = max(slowest, time.time() - start)
                time.sleep(0.1)
            t.check(slowest < 0.5, 'the window answers meanwhile', '%.2f s' % slowest)
            start = time.time()
            click(d, SCAN)
            t.check(wait_until(lambda: status(d).startswith('Stopped:'), 5.0), 'Stop stops it', status(d))
            print('stopped in %.1f s' % (time.time() - start))
            say_no(t, d)
            click(d, IDCANCEL)
            t.check(closed(d), 'the window closes')
        return t.failures
    finally:
        plain.server.close()


if __name__ == '__main__':
    parts = [main, every_plugin, ports_and_by_hand, new_ports, new_ports_rest]
    raise SystemExit(1 if sum(p() for p in parts if not sys.argv[1:] or p.__name__ in sys.argv[1:]) else 0)
