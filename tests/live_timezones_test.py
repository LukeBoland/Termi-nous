# Live test of the timezone box in the host editors, in the running program (see live_harness.py): SSH, Telnet, Remote
# Desktop, VNC, FTP, RCON, and Cloud & VMs' hosts and scopes. (Web Consoles is live_editors_test.py's.)
#
# In each, what isn't a timezone, and a made-up one that looks like one, are refused with a message that says what is
# taken, and the editor stays open; then a real one is taken and is in settings.json.
#
# Only messages are posted; nothing connects (192.0.2.1 is an address for documentation). settings.json is put back by
# the harness.
#
#   python tests\live_timezones_test.py
import json

from live_dialogs import IDOK, dismiss_box, message_boxes, shot_window, wait_until
from live_editors_test import TAG, WM_CLOSE, click, closed, fill, palette, saved, window
from live_harness import Live, pane, user32

GOOD = 'Australia/Darwin'

# What, its command, its list's title and Add button, the editor's title, name, address and timezone boxes, the title
# of its message boxes, the key in settings.json.
EDITORS = [
    ('SSH', 'SSH Hosts and Tunnels', 'SSH Hosts and Tunnels', 301, 'Add Host', 140, 141, 154, 'Termi-nous', 'hosts'),
    ('Telnet', 'Telnet Hosts', 'Telnet Hosts', 301, 'Add Telnet Host', 140, 141, 144, 'Termi-nous', 'telnetHosts'),
    ('Remote Desktop', 'Remote Desktop Hosts', 'Remote Desktop Hosts', 301, 'Add Remote Desktop Host', 140, 141, 150,
     'Termi-nous', 'rdpHosts'),
    ('VNC', 'VNC Hosts', 'VNC Hosts', 301, 'Add VNC Host', 140, 141, 151, 'Termi-nous', 'vncHosts'),
    ('FTP', 'FTP Sites', 'FTP', 103, 'New FTP Site', 200, 201, 209, 'FTP Site', 'ftpSites'),
    ('RCON', 'RCON Servers', 'RCON Game Servers', 301, 'Add RCON Server', 140, 141, 147, 'Termi-nous', 'rconServers'),
    ('Cloud host', 'Cloud Hosts, Profiles', 'Cloud & VMs', 301, 'Add Cloud / VM Host', 141, 142, 147, 'Cloud & VMs',
     'cloud'),
    ('Cloud scope', 'Cloud Hosts, Profiles', 'Cloud & VMs', 321, 'Add Cloud Profile / Region Scope', 143, 144, 147,
     'Cloud & VMs', 'cloud'),
]


def entries(t, what, key):
    value = saved(t, key) or []
    if key == 'cloud':
        value = (value or {}).get('scopes' if what == 'Cloud scope' else 'hosts') or []
    return value


def refused(t, dialog, editor, title, what, says):
    """OK pressed on an editor that should answer with a message box and stay open. (Cloud & VMs' list has the same
    title as its message boxes.)"""
    def boxes():
        return [b for b in message_boxes(t.proc.pid, title) if b[0] != dialog]
    click(editor, IDOK)
    found = wait_until(boxes, 5.0) or []
    t.check(len(found) == 1 and says in found[0][1] and user32.IsWindow(editor), what, repr(found))
    for box, _ in found:
        dismiss_box(box)
    wait_until(lambda: not boxes(), 3.0)


def main():
    with Live(tabs=[pane('Command Prompt')], start_wait=5,
              settings={'hosts': [], 'tunnels': [], 'telnetHosts': [], 'rdpHosts': [], 'vncHosts': [], 'ftpSites': [],
                        'rconServers': [],
                        'cloud': {'hyperv': False, 'awsSsm': False, 'azure': False, 'gcp': False}}) as t:
        for what, command, list_title, add, editor_title, name_id, host_id, zone_id, box_title, key in EDITORS:
            palette(t, command)
            dialog = window(list_title)
            t.check(bool(dialog), what + ': the list opened')
            if not dialog:
                continue
            wait_until(lambda: user32.GetDlgItem(dialog, add), 3.0)
            click(dialog, add)
            editor = window(editor_title)
            t.check(bool(editor), what + ': the editor opened')
            if not editor:
                user32.PostMessageW(dialog, WM_CLOSE, 0, 0)
                continue
            wait_until(lambda: user32.GetDlgItem(editor, zone_id), 3.0)
            wait_until(lambda: False, 0.3)
            name = what.replace(' ', '-').lower() + '-' + TAG
            fill(editor, name_id, name)
            fill(editor, host_id, {'Cloud scope': 'us-east-1', 'Cloud host': 'i-0123456789abcdef0'}.get(what, '192.0.2.1'))
            for bad in ('Not a timezone!', 'Nowhere/Atall'):
                fill(editor, zone_id, bad)
                refused(t, dialog, editor, box_title, '%s: "%s" is refused' % (what, bad), 'America/New_York')
            shot_window('timezone-' + what.lower().replace(' ', '-'), editor)
            fill(editor, zone_id, GOOD)
            click(editor, IDOK)
            t.check(closed(editor), '%s: %s is taken' % (what, GOOD))
            if key == 'ftpSites':  # its window saves as each site is entered
                user32.PostMessageW(dialog, WM_CLOSE, 0, 0)
            else:
                click(dialog, IDOK)
            closed(dialog)
            wait_until(lambda: any(e.get('timezone') == GOOD for e in entries(t, what, key)), 6.0)
            t.check([e.get('timezone') for e in entries(t, what, key)] == [GOOD], what + ': and saved',
                    json.dumps(entries(t, what, key)))
            t.give_back_foreground()
        return t.failures


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
