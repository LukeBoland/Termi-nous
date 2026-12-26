# Live test of an update check that can't reach GitHub (see live_harness.py). The address it asks is fixed in the
# program, so the test blocks the build's Termi-nous.exe instead: a Windows Firewall rule for that program only, its
# connections out refused, removed afterwards (needs an elevated terminal, and the firewall on).
#   - asked for (Check for Updates... in the palette): a banner says why, no dialog, and the check isn't recorded
#     (lastUpdateCheck unchanged);
#   - the check at start: nothing shown, and not recorded either, so it is tried again an hour later or at the next start.
# The other failures (a project with no releases, an address that isn't HTTPS) are unit-tested (core_tests).
#
#   python tests\live_update_check_fail_test.py
import json
import os
import subprocess
import sys
import time

from live_harness import DEFAULT_EXE, Live, pane
from live_update_test import palette, update_dialog

RULE = 'Termi-nous live test: no network'


def last_check(t):
    with open(t.settings_path, encoding='utf-8') as f:
        return json.load(f).get('lastUpdateCheck', '')


def netsh(*args):
    return subprocess.run(['netsh', 'advfirewall', 'firewall'] + list(args), capture_output=True, text=True)


def main():
    exe = os.path.abspath(DEFAULT_EXE)
    netsh('delete', 'rule', 'name=' + RULE)  # one left by a stopped run
    added = netsh('add', 'rule', 'name=' + RULE, 'dir=out', 'action=block', 'program=' + exe, 'enable=yes')
    if added.returncode != 0:
        raise SystemExit('The firewall rule couldn\'t be added (run elevated): ' + added.stdout + added.stderr)
    print('blocked: %s' % exe, flush=True)
    failures = 0
    try:
        # Asked for: a banner, no dialog, not recorded.
        settings = {'checkForUpdates': False, 'notifications': False, 'lastUpdateCheck': ''}
        with Live(tabs=[pane('Command Prompt')], start_wait=4, settings=settings) as t:
            palette(t, 'Check for Updates')
            time.sleep(3.0)
            t.shot('update-check-fail-blocked')  # "Couldn't check for updates: GitHub couldn't be reached."
            t.check(update_dialog(t.proc.pid) is None, 'asked for: no dialog')
            time.sleep(2)
            t.check(last_check(t) == '', 'asked for: the check isn\'t recorded', last_check(t))
        failures += t.failures

        # At start, never checked: nothing shown, not recorded (the next start tries again).
        settings = {'checkForUpdates': True, 'notifications': False, 'lastUpdateCheck': ''}
        with Live(tabs=[pane('Command Prompt')], start_wait=4, settings=settings) as t:
            time.sleep(14)  # the check runs 10 s after starting
            t.shot('update-check-fail-start')  # no banner
            t.check(update_dialog(t.proc.pid) is None, 'at start: no dialog')
            t.check(last_check(t) == '', 'at start: the failed check isn\'t recorded', last_check(t))
        failures += t.failures
    finally:
        removed = netsh('delete', 'rule', 'name=' + RULE)
        print('firewall rule removed' if removed.returncode == 0 else 'the firewall rule was NOT removed: ' +
              removed.stdout, flush=True)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
