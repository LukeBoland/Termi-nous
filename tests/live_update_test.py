# Live test of the update check against the real GitHub releases (see live_harness.py):
#   - Check for Updates... in the command palette, on the newest version: the banner says so (screenshot);
#   - pretending to be older (TN_UPDATE_AS_VERSION=0.1.0): the offer dialog, with the release's notes and, as this
#     copy isn't the installed one, only the release's page offered, not Download and install;
#   - the About page's Check for Updates... button: the same dialog, over the Settings dialog;
#   - the automatic check, 20 s after starting: a banner (no notification, as "notifications" is off for the test).
#
# It asks GitHub's API a few times (unauthenticated: 60 an hour from one address).
#
#   python tests\live_update_test.py
import os
import sys
import time

from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane
from live_dialogs import (close_dialog, dialogs_of, open_settings, show_page, shot_window, wait_until, click_button,
                          children, class_of, text_of, user32)

VK_P = 0x50
TITLE = 'Termi-nous Update'


def update_dialog(pid):
    found = [d for d in dialogs_of(pid) if d[1] == TITLE]
    return found[0] if found else None


def palette(t, text):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.6)
    t.send_text(text)
    time.sleep(0.5)
    t.press(VK_RETURN, wait=0.5)


def check_offer(t, where):
    dialog = wait_until(lambda: update_dialog(t.proc.pid), 15)
    t.check(bool(dialog), 'the update dialog opened (%s)' % where)
    if not dialog:
        return
    hwnd, _, buttons = dialog
    shot_window('update-offer-' + where, hwnd)
    joined = ' | '.join(buttons)
    t.check(any(b.startswith("Open the release's page") for b in buttons), "it offers the release's page", joined)
    t.check(not any(b.startswith('Download and install') for b in buttons),
            "it doesn't offer to install (this copy isn't the installed one)", joined)
    t.check(click_button(hwnd, 'Close'), 'Close pressed', joined)
    t.check(wait_until(lambda: not user32.IsWindow(hwnd), 4), 'the dialog closed')


def main():
    failures = 0
    settings = {'checkForUpdates': False, 'notifications': False}

    # 1. The newest version: a banner says so.
    os.environ.pop('TN_UPDATE_AS_VERSION', None)
    with Live(tabs=[pane('Command Prompt')], start_wait=4, settings=settings) as t:
        palette(t, 'Check for Updates')
        time.sleep(2.5)  # GitHub answers; the banner shows for about 5 s
        t.shot('update-newest')  # "Termi-nous 0.1.x is the newest version."
        t.check(update_dialog(t.proc.pid) is None, 'no dialog when this is the newest version')
    failures += t.failures

    # 2. Pretending to be older: the offer, from the command palette and from the About page.
    os.environ['TN_UPDATE_AS_VERSION'] = '0.1.0'
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=4, settings=settings) as t:
            palette(t, 'Check for Updates')
            check_offer(t, 'palette')
            dialog = open_settings(t)
            t.check(bool(dialog), 'Settings opened')
            if dialog and show_page(dialog, 'About'):
                t.check(click_button(dialog_about_page(dialog), 'Check for Updates...'), 'About: Check for Updates... pressed')
                check_offer(t, 'about')
                close_dialog(dialog)
        failures += t.failures

        # 3. The automatic check, a little after starting: only a banner.
        with Live(tabs=[pane('Command Prompt')], start_wait=4,
                  settings={'checkForUpdates': True, 'notifications': False}) as t:
            time.sleep(19)  # the check is 20 s after the window appears (4 s of them waited above); its banner, 10 s
            t.shot('update-automatic')  # "Termi-nous 0.1.x is available. Choose Check for Updates..."
            t.check(update_dialog(t.proc.pid) is None, 'the automatic check opens no dialog')
        failures += t.failures
    finally:
        os.environ.pop('TN_UPDATE_AS_VERSION', None)
    sys.exit(1 if failures else 0)


def dialog_about_page(dialog):
    """The About page: the child dialog holding the Check for Updates... button."""
    for page in children(dialog):
        if class_of(page) == '#32770' and user32.IsWindowVisible(page):
            if any(class_of(c) == 'Button' and text_of(c).replace('&', '') == 'Check for Updates...' for c in children(page)):
                return page
    return dialog


if __name__ == '__main__':
    main()
