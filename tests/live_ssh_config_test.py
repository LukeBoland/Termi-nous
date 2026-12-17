# Live test of ~/.ssh/config read again while Termi-nous runs (see live_harness.py): the SSH page in Settings counts
# the config's hosts; a Host line added to ~/.ssh/config, and one in a file it Includes (by a relative pattern, as
# config.d/*), show up within a few seconds without a restart, and are gone again once the config is put back.
#
# ~/.ssh/config is changed for the test and put back as it was afterwards (Live(keep=...)), and the included folder
# is removed. Nothing is typed for real.
#
#   python tests\live_ssh_config_test.py
import os
import shutil
import sys
import time

from live_dialogs import close_dialog, listview_rows, open_settings, show_page, visible_child, wait_until
from live_harness import Live
from live_local_models_test import ID_PLUG_LIST

SSH = os.path.join(os.path.expanduser('~'), '.ssh')
CONFIG = os.path.join(SSH, 'config')
INCLUDED = os.path.join(SSH, 'tn-live-config.d')


def config_hosts(t):
    """The SSH page's count of ~/.ssh/config hosts, or None."""
    dialog = open_settings(t)
    if not dialog or not show_page(dialog, 'SSH'):
        if dialog:
            close_dialog(dialog)
        return None
    lv = visible_child(dialog, ctrl_id=ID_PLUG_LIST)
    rows = dict(listview_rows(lv, t.proc.pid)) if lv else {}
    close_dialog(dialog)
    t.give_back_foreground()
    try:
        return int(rows.get('~/.ssh/config hosts', ''))
    except ValueError:
        return None


def main():
    original = open(CONFIG, 'rb').read() if os.path.exists(CONFIG) else None
    shutil.rmtree(INCLUDED, ignore_errors=True)
    try:
        with Live(keep=[CONFIG]) as t:
            before = config_hosts(t)
            t.check(before is not None, 'the SSH page counts ~/.ssh/config hosts', 'got %r' % before)
            os.makedirs(INCLUDED)
            with open(os.path.join(INCLUDED, 'lab'), 'w', newline='\n') as f:
                f.write('Host tn-live-included\n  HostName 192.0.2.7\n')
            with open(CONFIG, 'ab') as f:
                f.write(b'\r\n# Termi-nous live test (removed afterwards)\r\n'
                        b'Include tn-live-config.d/*\r\nHost=tn-live-added\r\n  HostName 192.0.2.8\r\n')
            time.sleep(5)
            after = config_hosts(t)
            t.check(before is not None and after == before + 2,
                    'a Host added to ~/.ssh/config and one in a file it Includes are listed without a restart',
                    'before %r, after %r' % (before, after))
            with open(CONFIG, 'wb') as f:
                f.write(original or b'')
            time.sleep(5)
            back = config_hosts(t)
            t.check(back == before, 'with the config put back, they are gone again', 'now %r' % back)
    finally:
        shutil.rmtree(INCLUDED, ignore_errors=True)
        if original is not None and open(CONFIG, 'rb').read() != original:
            open(CONFIG, 'wb').write(original)
    print('ssh config: %d failed' % t.failures)
    return 1 if t.failures else 0


if __name__ == '__main__':
    sys.exit(main())
