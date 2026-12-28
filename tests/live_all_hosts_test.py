# Live test of All Hosts, and of each host being kept in one record, in the running program (see live_harness.py):
#   - hosts in the plugins' own lists, as earlier versions saved them, are moved to "hostLookup" at the start, those at one
#     address in one record, and a copy of settings.json from before is kept
#   - All Hosts lists them and finds them; one is edited (production, a port's name) and hidden from Telnet, whose window
#     no longer has it, but whose settings are kept; the Network Map has the name of the port at once
#   - seen by Telnet again, it is as it was; one is added, then removed after a question
#
#   python tests\live_all_hosts_test.py
import glob
import json
import os
import time

from live_dialogs import click_button, listview_rows, listview_select, message_boxes, shot_window, text_of, wait_until
from live_editors_test import click, closed, fill, palette, refused, saved, window
from live_harness import Live, hosts_of, pane, user32
from live_netmap_test import canvas_of, select

FIND, HOSTS, ADD, EDIT, REMOVE = 700, 701, 702, 703, 704
NAME, ADDRESS, PRODUCTION = 720, 721, 722
PORT, PORT_NAME, SET = 727, 728, 729
SSH, TELNET, MAP = 740, 741, 748
IDOK, IDCANCEL = 1, 2
WINDOW = 'All Hosts'


def main():
    settings = {'hosts': [{'name': 'box', 'host': '127.0.0.9', 'user': 'me'}],
                'telnetHosts': [{'name': 'box console', 'host': '127.0.0.9', 'port': 2323}],
                'webConsoles': [{'name': 'other', 'url': 'http://127.0.0.8:8080/'}],
                'rdpHosts': [], 'vncHosts': [], 'ftpSites': [], 'rconServers': [], 'tunnels': [], 'connectionBooks': [],
                'hostLookup': [], 'networkMap': None, 'disabledPlugins': []}
    with Live(tabs=[pane('Command Prompt'), pane('Network Map')], start_wait=5, settings=settings) as t:
        records = saved(t, 'hostLookup') or []
        t.check([(r['name'], r['host'], sorted(r['plugins'])) for r in records if r['host'].startswith('127.')] ==
                [('box', '127.0.0.9', ['ssh', 'telnet']), ('other', '127.0.0.8', ['webconsoles'])], 'moved to one list, one record for each address', json.dumps(records))
        t.check(not saved(t, 'hosts') and not saved(t, 'telnetHosts') and not saved(t, 'webConsoles'), "and out of the plugins' own")
        copies = [json.load(open(p, encoding='utf-8')) for p in glob.glob(os.path.join(os.path.dirname(t.settings_path), 'settings.before-one-host-list-*.json'))]
        t.check(any(c.get('telnetHosts') == settings['telnetHosts'] for c in copies), 'with a copy of the settings from before')

        def open_all():
            palette(t, 'All Hosts...')
            d = window(WINDOW)
            t.check(bool(d), 'All Hosts... opens')
            return d

        rows = lambda: listview_rows(user32.GetDlgItem(d, HOSTS), t.proc.pid, 6)

        def edit(row=0):
            listview_select(user32.GetDlgItem(d, HOSTS), t.proc.pid, row)
            click(d, EDIT)
            return window('Edit Host')

        def flip(e, id_):
            click(e, id_)
            time.sleep(0.3)

        d = open_all()
        if not d:
            return t.failures
        there = {r[0]: r for r in rows()}
        t.check('SSH, Telnet, Network Map' == there.get('box', [''] * 6)[4] and there['box'][5] == '22, 2323', 'it lists them, with who sees them and their ports', repr(there))
        shot_window('all-hosts', d)
        fill(d, FIND, 'BOX CON')  # what a plugin calls it is found too
        t.check(wait_until(lambda: [r[0] for r in rows()] == ['box'], 3.0), 'and finds one', repr(rows()))

        e = edit()
        if t.check(bool(e), 'Edit Host opens'):
            fill(e, PORT, '2323')
            fill(e, PORT_NAME, 'Grafana')
            flip(e, SET)
            flip(e, PRODUCTION)
            flip(e, TELNET)
            shot_window('all-hosts-edit', e)
            fill(e, ADDRESS, '127.0.0.8')
            refused(t, e, 'Termi-nous', 'another computer\'s address is refused', 'has that address already')
            fill(e, ADDRESS, '127.0.0.9')
            click(e, IDOK)
            t.check(closed(e), 'it is saved')
        record = next((r for r in saved(t, 'hostLookup') or [] if r['name'] == 'box'), {})
        t.check(record.get('production') is True and record.get('portNames') == [{'port': 2323, 'name': 'Grafana'}] and record.get('hiddenFrom') == ['telnet'] and
                record['plugins']['telnet'].get('port') == 2323, 'all in its record, with what Telnet had', json.dumps(record))
        t.check(rows()[0][2] == 'PROD' and rows()[0][4] == 'SSH, Network Map' and rows()[0][5] == '22, 2323 Grafana', 'and the list shows it', repr(rows()))
        click(d, IDCANCEL)
        closed(d)

        t.check(not hosts_of(saved(t, None), 'telnet'), 'Telnet has no host')
        palette(t, 'Telnet Hosts...')
        telnet = window('Telnet Hosts')
        t.check(bool(telnet) and not listview_rows(user32.GetDlgItem(telnet, 300), t.proc.pid, 2), 'and its window lists none')
        click(telnet, IDOK)  # saves the hosts it has: none
        closed(telnet)
        record = next((r for r in saved(t, 'hostLookup') or [] if r['name'] == 'box'), {})
        t.check(record.get('plugins', {}).get('telnet', {}).get('port') == 2323, 'saving there leaves the hidden one', json.dumps(record))

        d = open_all()
        fill(d, FIND, 'box')
        wait_until(lambda: len(rows()) == 1, 3.0)
        e = edit()
        flip(e, TELNET)
        click(e, IDOK)
        closed(e)
        telnets = hosts_of(saved(t, None), 'telnet')
        t.check([(h['name'], h['port'], h.get('production')) for h in telnets] == [('box console', 2323, True)], 'seen by Telnet again, it is as it was, and production there too', repr(telnets))

        click(d, ADD)
        e = window('Add Host')
        if t.check(bool(e), 'Add Host opens'):
            fill(e, NAME, 'new one')
            fill(e, ADDRESS, 'bad address')
            refused(t, e, 'Termi-nous', 'an address with a space is refused', 'address')
            fill(e, ADDRESS, '127.0.0.7')
            flip(e, SSH)
            click(e, IDOK)
            closed(e)
        t.check([h['name'] for h in hosts_of(saved(t, None), 'ssh') if h['host'].startswith('127.')] == ['box', 'new one'], 'one is added, for SSH')
        fill(d, FIND, 'new one')
        wait_until(lambda: len(rows()) == 1, 3.0)
        listview_select(user32.GetDlgItem(d, HOSTS), t.proc.pid, 0)
        for answer in ('No', 'Yes'):
            click(d, REMOVE)
            box = wait_until(lambda: [b for b in message_boxes(t.proc.pid, WINDOW) if b[0] != d], 4.0)
            t.check(bool(box) and 'SSH' in box[0][1] and click_button(box[0][0], answer), 'Remove asks, and says where from', repr(box))
            time.sleep(0.6)
            t.check(any(r['name'] == 'new one' for r in saved(t, 'hostLookup')) == (answer == 'No'), answer + ' is done')
        click(d, IDCANCEL)
        closed(d)
        t.give_back_foreground()

        palette(t, 'Network Map')
        canvas = wait_until(lambda: canvas_of(t), 6.0)
        t.check(bool(canvas) and select(canvas, 'box') and '2323 Grafana' in text_of(canvas), 'the map has the name of the port', canvas and text_of(canvas))
    return t.failures


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
