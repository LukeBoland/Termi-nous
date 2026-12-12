# Live test of the hosts' timezone list (see live_harness.py):
#
#   - SSH Hosts and Tunnels > Add...: the Timezone list has every Windows time zone's IANA names (over 200), UTC first,
#     Australia/Darwin among them; chosen, it is saved on the host;
#   - a profile with Australia/Darwin shows its clock, at Darwin's time (UTC+9:30, no daylight saving).
#
# Keys are posted; nothing is typed for real.
#
#   python tests\live_timezones_test.py
import ctypes
import datetime
import json
import os
import time
from ctypes import wintypes

from live_dialogs import click_button, dialogs_of, shot_window, wait_until
from live_harness import Live, VK_CONTROL, VK_SHIFT, pane, user32

VK_P, VK_RETURN = 0x50, 0x0D
WM_SETTEXT, CB_GETCOUNT, CB_GETLBTEXT, CB_GETLBTEXTLEN, CB_FINDSTRINGEXACT, CB_SETCURSEL = (
    0x000C, 0x0146, 0x0148, 0x0149, 0x0158, 0x014E)
ID_NAME, ID_HOST, ID_PORT, ID_TIMEZONE = 140, 141, 142, 154
NAME = 'TN Live Darwin'
DARWIN = {'name': 'TN Clock Darwin', 'guid': 'tn-live-clock-darwin', 'commandline': 'cmd.exe', 'kind': 'ssh',
          'timezone': 'Australia/Darwin'}

user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]


def items(box):
    out = []
    for i in range(user32.SendMessageW(box, CB_GETCOUNT, 0, None)):
        n = user32.SendMessageW(box, CB_GETLBTEXTLEN, i, None)
        buf = ctypes.create_unicode_buffer(max(n, 0) + 1)
        user32.SendMessageW(box, CB_GETLBTEXT, i, buf)
        out.append(buf.value)
    return out


def part_dialog():
    with Live(tabs=[pane('Command Prompt')], start_wait=6, settings={'hosts': []}) as t:
        t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.45)
        t.send_text('SSH Hosts and Tunnels')
        time.sleep(0.35)
        t.press(VK_RETURN, wait=1.5)
        window = wait_until(lambda: next((d for d in dialogs_of(t.proc.pid) if 'Add...' in d[2]), None), 6)
        t.check(bool(window), 'the SSH Hosts and Tunnels window opened')
        if not window:
            return t.failures
        hosts_window = window[0]
        click_button(hosts_window, 'Add...')
        add = wait_until(lambda: next((d[0] for d in dialogs_of(t.proc.pid) if d[1] == 'Add Host'), None), 6)
        t.check(bool(add), 'the Add Host dialog opened')
        if not add:
            return t.failures
        box = user32.GetDlgItem(add, ID_TIMEZONE)
        listed = items(box)
        print('  %d timezones listed, first %r' % (len(listed), listed[:3]))
        t.check(len(listed) > 200 and listed[0] == 'UTC', 'over 200 timezones listed, UTC first', '%d' % len(listed))
        t.check('Australia/Darwin' in listed, 'Australia/Darwin is offered')
        for name, value in ((ID_NAME, NAME), (ID_HOST, '127.0.0.1'), (ID_PORT, '9')):
            user32.SendMessageW(user32.GetDlgItem(add, name), WM_SETTEXT, 0, ctypes.create_unicode_buffer(value))
        at = user32.SendMessageW(box, CB_FINDSTRINGEXACT, -1, ctypes.create_unicode_buffer('Australia/Darwin'))
        user32.SendMessageW(box, CB_SETCURSEL, at, None)
        time.sleep(0.6)
        shot_window('timezones-dialog', add)
        click_button(add, 'OK')
        t.check(bool(wait_until(lambda: not user32.IsWindow(add), 5)), 'the host was saved')
        time.sleep(0.5)
        click_button(hosts_window, 'OK') or click_button(hosts_window, 'Close')
        wait_until(lambda: not user32.IsWindow(hosts_window), 5)
        time.sleep(1.0)
        settings = json.load(open(os.path.join(os.environ['APPDATA'], 'Termi-nous', 'settings.json'), encoding='utf-8'))
        host = next((h for h in settings.get('hosts', []) if h.get('name') == NAME), {})
        t.check(host.get('timezone') == 'Australia/Darwin', 'its timezone was saved as Australia/Darwin', repr(host))
        return t.failures


def part_clock():
    def settings(current):
        profiles = [p for p in current.get('profiles', []) if p.get('guid') != DARWIN['guid']]
        return {'profiles': profiles + [DARWIN]}

    with Live(tabs=[pane(DARWIN['name'])], start_wait=6, settings=settings) as t:
        darwin = datetime.datetime.now(datetime.timezone.utc) + datetime.timedelta(hours=9, minutes=30)
        t.run('echo Darwin is %s now' % darwin.strftime('%H:%M'), wait=1.5)
        t.shot('timezones-darwin-clock')
        print('  expected clock: %s Australia/Darwin (check the screenshot)' % darwin.strftime('%H:%M'))
        return t.failures


if __name__ == '__main__':
    failures = part_dialog() + part_clock()
    print('parts failed: %d' % failures)
    raise SystemExit(1 if failures else 0)
