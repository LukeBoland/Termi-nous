# Live test of Shared Connection Books in the running program (see live_harness.py):
#   - Configures "connectionBooks" in settings.json pointing at a temporary JSONC team book
#   - Verifies automatic sync on startup merges SSH, RDP, Serial and Quick Command entries into settings.json
#   - Modifies the book on disk while Termi-nous runs (adding a new SSH host and updating an existing host's port)
#   - Runs "Sync Shared Connection Books" from the command palette and verifies settings.json reflects both changes
#   - Its command is asked about before it first runs, and not again once agreed to
#   - Live harness restores settings.json byte-for-byte afterwards
#
#   python tests\live_connection_book_test.py
import json
import os
import tempfile
import time

from live_dialogs import click_button, message_boxes, wait_until
from live_harness import Live, hosts_of, VK_CONTROL, VK_RETURN, VK_SHIFT, pane

VK_P = 0x50
SETTINGS_PATH = os.path.join(os.environ['APPDATA'], 'Termi-nous', 'settings.json')


def read_settings():
    return json.loads(open(SETTINGS_PATH, encoding='utf-8').read())


def main():
    fd, book_path = tempfile.mkstemp(prefix='tn_live_book_', suffix='.jsonc')
    os.close(fd)
    ran = book_path + '.ran'
    try:
        with open(book_path, 'w', encoding='utf-8') as f:
            f.write("""// Shared team connection book (JSONC)
{
  "format": "termi-nous-connection-book",
  "version": 1,
  "name": "Ops Team",
  "hosts": [
    { "name": "Team Shared Web", "host": "web.team.test", "port": 22, "user": "deploy" },
  ],
  "rdpHosts": [
    { "name": "Team Shared Bastion", "host": "rdp.team.test", "port": 3389 },
  ],
  "serialPorts": [
    { "name": "Team Shared Console", "port": "COM9", "baud": 115200 },
  ],
  "commands": [
    { "name": "Team Shared Echo", "command": %s },
  ],
}
""" % json.dumps('echo shared>> "%s"' % ran))

        with Live(tabs=[pane('Command Prompt')], start_wait=5,
                  settings={'connectionBooks': [{'path': book_path, 'overwrite': True}]}) as t:
            # 1. Startup automatically synced all 4 sections into settings.json.
            s1 = read_settings()
            ssh_names = [h.get('name') for h in hosts_of(s1, 'ssh')]
            rdp_names = [h.get('name') for h in hosts_of(s1, 'rdp')]
            ser_names = [h.get('name') for h in s1.get('serialPorts', [])]
            cmd_names = [c.get('name') for c in s1.get('commands', [])]
            t.check('Team Shared Web' in ssh_names, 'startup synced SSH host from connection book', str(ssh_names))
            t.check('Team Shared Bastion' in rdp_names, 'startup synced RDP host from connection book', str(rdp_names))
            t.check('Team Shared Console' in ser_names, 'startup synced Serial port from connection book', str(ser_names))
            t.check('Team Shared Echo' in cmd_names, 'startup synced Quick Command from connection book', str(cmd_names))

            def run_task():
                t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
                t.send_text('Run Task: Team Shared Echo')
                time.sleep(0.4)
                t.press(VK_RETURN, wait=0.2)

            lines = lambda: open(ran).read().count('shared') if os.path.exists(ran) else 0
            boxes = lambda: [b for b in message_boxes(t.proc.pid, 'Termi-nous') if 'came with a shared connection book' in b[1]]
            mark = lambda: next(c for c in read_settings()['commands'] if c['name'] == 'Team Shared Echo').get('fromBook')
            t.check(mark() is True, 'the command is marked as from a book', repr(mark()))
            for answer in ('No', 'Yes'):
                run_task()
                box = wait_until(boxes, 6.0)
                if not t.check(bool(box) and ran in box[0][1], 'it is shown and asked about', repr(box)):
                    break
                click_button(box[0][0], answer)
                wait_until(lambda: not boxes(), 4.0)
                time.sleep(1.5)
                t.check(lines() == (answer == 'Yes'), '%s: it %s' % (answer, 'ran' if answer == 'Yes' else 'did not run'), str(lines()))
            t.check(mark() is False, 'agreeing is remembered', repr(mark()))
            run_task()
            t.check(wait_until(lambda: lines() == 2, 6.0) and not boxes(), 'and it runs without asking then', str(lines()))

            # 2. Update book on disk: change Team Shared Web port to 2222 and add Team Shared DB.
            with open(book_path, 'w', encoding='utf-8') as f:
                f.write("""{
  "format": "termi-nous-connection-book",
  "version": 1,
  "hosts": [
    { "name": "Team Shared Web", "host": "web.team.test", "port": 2222, "user": "deploy" },
    { "name": "Team Shared DB", "host": "db.team.test", "port": 22, "user": "dba" }
  ]
}
""")

            # 3. Run "Sync Shared Connection Books" from the command palette.
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
            t.send_text('Sync Shared Connection Books')
            time.sleep(0.4)
            t.press(VK_RETURN, wait=1.5)

            s2 = read_settings()
            by_name = {h.get('name'): h for h in hosts_of(s2, 'ssh')}
            t.check('Team Shared DB' in by_name, 'on-demand sync added new SSH host', str(list(by_name.keys())))
            t.check(by_name.get('Team Shared Web', {}).get('port') == 2222,
                    'on-demand overwrite sync updated existing host port to 2222',
                    str(by_name.get('Team Shared Web')))

        return 1 if t.failures else 0
    finally:
        if os.path.exists(book_path):
            os.remove(book_path)
        if os.path.exists(ran):
            os.remove(ran)


if __name__ == '__main__':
    raise SystemExit(main())
