# Live test of the Network Scanner plugin and the hosts directory, in the running program (see live_harness.py):
#
#   - the window opens with nothing scanned; an address and a port that aren't ones are refused, with Help;
#   - this computer is found with the port of this test's own server open;
#   - added to Telnet: Telnet Hosts... lists it next to Telnet's own host, and its tab connects;
#   - added again (had already), to Web Consoles (the same machine in the directory), and to VNC, turned off;
#   - removed from Telnet, it stays for Web Consoles, and Telnet's own host is left as it was;
#   - a long scan is stopped, with the window answering meanwhile;
#   - a machine of the directory that every plugin uses is in each one's window next to its own host, and removed in
#     each in turn, the others keep it.
#
# Only 127.0.0.x is scanned, and only messages are posted. settings.json is put back by the harness.
#
#   python tests\live_scanner_test.py
import json
import os
import socket
import subprocess
import threading
import time

from live_dialogs import (IDCANCEL, IDOK, WM_COMMAND, click_button, dismiss_box, listview_rows, listview_select, message_boxes,
                          shot_window, text_of, wait_until)
from live_editors_test import CB_GETCOUNT, click, closed, combo_items, fill, palette, saved, window
from live_harness import DEFAULT_EXE, Live, pane, user32
from live_help_test import helped

CB_SETCURSEL, WM_GETTEXTLENGTH = 0x014E, 0x000E
RANGE, PORTS, SCAN, STATUS, HOSTS, ADD_AS, ADD = 400, 401, 402, 404, 405, 406, 407
TITLE = 'Network Scanner'
OWN = {'name': 'Own host', 'host': '192.0.2.1', 'port': 2323, 'oddValue': [1, 'two']}


def status(d):
    return text_of(user32.GetDlgItem(d, STATUS))


def refused(t, d, says, section):
    click(d, SCAN)
    boxes = wait_until(lambda: [b for b in message_boxes(t.proc.pid, TITLE) if b[0] != d], 5.0) or []
    t.check(bool(boxes) and says in boxes[0][1], 'refused, naming "%s"' % says, repr(boxes))
    for box, _ in boxes:
        t.check(click_button(box, 'Help'), 'with a Help button')
        helped(t, 'the refusal', TITLE, section)
        dismiss_box(box)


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
                     'hostDirectory': [{'name': 'Shared box', 'host': '192.0.2.9', 'plugins': parts}]})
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
            left = lambda: sorted((saved(t, 'hostDirectory') or [{}])[0].get('plugins', {}))
            t.check(wait_until(lambda: left() == sorted(parts), 5.0), 'removed there, the others keep it', repr(left()))
            mine = saved(t, key)
            mine = mine['hosts'] if plugin == 'cloud' else mine
            t.check([h.get('name') for h in mine] == ['Own'], 'and its own host is still there', json.dumps(mine))
    return t.failures


def main():
    server = socket.create_server(('127.0.0.1', 0))
    port = server.getsockname()[1]
    greeted = []

    def serve():
        while True:
            try:
                s, _ = server.accept()
            except OSError:
                return
            try:
                s.sendall(b'scanner test server\r\n')
                s.settimeout(3)
                if s.recv(100) != b'':  # the scan closes at once, saying nothing
                    greeted.append(True)
            except socket.timeout:
                greeted.append(True)  # still connected
            except OSError:
                pass

    threading.Thread(target=serve, daemon=True).start()
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5,
                  settings={'telnetHosts': [OWN], 'webConsoles': [], 'vncHosts': [], 'hostDirectory': [],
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

            fill(d, PORTS, str(port))
            click(d, SCAN)
            t.check(wait_until(lambda: status(d).startswith('Finished. Found 1 computer.'), 15.0), 'the scan finishes', status(d))
            hosts = user32.GetDlgItem(d, HOSTS)
            rows = listview_rows(hosts, t.proc.pid, 3)
            t.check(len(rows) == 1 and rows[0][0] == '127.0.0.1' and rows[0][2] == str(port), 'this computer, with the port', repr(rows))
            t.check(user32.SendMessageW(user32.GetDlgItem(d, ADD_AS), CB_GETCOUNT, 0, 0) == 0, 'nothing to add before one is selected')
            listview_select(hosts, t.proc.pid, 0)
            time.sleep(0.5)
            add(t, d, 'Telnet, port %d' % port, 'is added to Telnet')
            shot_window('scanner', d)
            directory = saved(t, 'hostDirectory') or []
            t.check(len(directory) == 1 and directory[0].get('host') == '127.0.0.1' and
                    directory[0].get('plugins', {}).get('telnet', {}).get('port') == port, 'it is in the hosts directory',
                    json.dumps(directory))
            name = directory[0]['name'] if directory else '?'
            t.check(saved(t, 'telnetHosts') == [OWN], "and Telnet's own list is as it was", json.dumps(saved(t, 'telnetHosts')))
            add(t, d, 'Telnet, port %d' % port, 'Telnet has it already')
            add(t, d, 'Web Consoles, port %d' % port, 'is added to Web Consoles')
            add(t, d, 'VNC, port %d' % port, 'turned off')
            directory = saved(t, 'hostDirectory') or []
            t.check(len(directory) == 1 and sorted(directory[0]['plugins']) == ['telnet', 'vnc', 'webconsoles'],
                    'one machine there, with its three plugins', json.dumps(directory))

            t.check(not greeted, 'the scan only connected and left')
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
                gone = wait_until(lambda: 'telnet' not in saved(t, 'hostDirectory')[0]['plugins'], 5.0)
                t.check(gone and 'webconsoles' in saved(t, 'hostDirectory')[0]['plugins'], 'removed from Telnet, it stays for the others',
                        json.dumps(saved(t, 'hostDirectory')))
                # Telnet's window writes what it knows of its own hosts, as it always has: the odd value goes.
                t.check([h.get('name') for h in saved(t, 'telnetHosts')] == ['Own host'], "and Telnet's own host is still there",
                        json.dumps(saved(t, 'telnetHosts')))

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
            t.check(wait_until(lambda: status(d).startswith('Stopped.'), 5.0), 'Stop stops it', status(d))
            print('stopped in %.1f s' % (time.time() - start))
            click(d, IDCANCEL)
            t.check(closed(d), 'the window closes')
        return t.failures
    finally:
        server.close()


if __name__ == '__main__':
    raise SystemExit(1 if main() + every_plugin() else 0)
