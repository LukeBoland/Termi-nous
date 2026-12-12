# Live test of an update check that fails (see live_harness.py): TN_UPDATE_URL points the check somewhere invalid.
#   - asked for (Check for Updates... in the palette): a banner says why, no dialog, and the check isn't recorded
#     (lastUpdateCheck unchanged), for a host that doesn't exist, a project with no releases and an address that
#     isn't HTTPS;
#   - the check at start: nothing shown, and not recorded either, so the next start tries again.
#
#   python tests\live_update_check_fail_test.py
import json
import os
import sys
import time

from live_harness import Live, pane
from live_update_test import palette, update_dialog

INVALID = [
    ('no-host', 'https://update.invalid/releases/latest'),            # "GitHub wasn't found (is the computer online?)"
    ('no-release', 'https://api.github.com/repos/LukeBoland/no-such-project/releases/latest'),  # "...no release..."
    ('not-https', 'http://update.invalid/releases/latest'),           # "Not an HTTPS address: ..."
]


def last_check(t):
    with open(t.settings_path, encoding='utf-8') as f:
        return json.load(f).get('lastUpdateCheck', '')


def main():
    failures = 0
    try:
        # Asked for: a banner, no dialog, not recorded.
        for name, url in INVALID:
            os.environ['TN_UPDATE_URL'] = url
            settings = {'checkForUpdates': False, 'notifications': False, 'lastUpdateCheck': ''}
            with Live(tabs=[pane('Command Prompt')], start_wait=4, settings=settings) as t:
                palette(t, 'Check for Updates')
                time.sleep(2.0 if name != 'no-host' else 3.0)
                t.shot('update-check-fail-' + name)  # "Couldn't check for updates: ..."
                t.check(update_dialog(t.proc.pid) is None, '%s: no dialog' % name)
                time.sleep(2)
                t.check(last_check(t) == '', '%s: the check isn\'t recorded' % name, last_check(t))
            failures += t.failures

        # At start, never checked: nothing shown, not recorded (the next start tries again).
        os.environ['TN_UPDATE_URL'] = INVALID[0][1]
        settings = {'checkForUpdates': True, 'notifications': False, 'lastUpdateCheck': ''}
        with Live(tabs=[pane('Command Prompt')], start_wait=4, settings=settings) as t:
            time.sleep(13)  # the check runs 10 s after starting
            t.shot('update-check-fail-start')  # no banner
            t.check(update_dialog(t.proc.pid) is None, 'at start: no dialog')
            t.check(last_check(t) == '', 'at start: the failed check isn\'t recorded', last_check(t))
        failures += t.failures
    finally:
        os.environ.pop('TN_UPDATE_URL', None)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
