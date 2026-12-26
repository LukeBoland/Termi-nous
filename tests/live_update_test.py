# Live test of the update check against the real GitHub releases (see live_harness.py):
#   - Check for Updates... in the command palette, on the newest version: the banner says so (screenshot);
#   - pretending to be older (TN_UPDATE_AS_VERSION=0.1.0): the offer dialog, with the release's notes and, as this
#     copy isn't the installed one, only the release's page offered, not Download and install;
#   - the About page's Check for Updates... button: the same dialog, over the Settings dialog;
#   - the check at start (10 s after it), never made before: the banner "Click here to update", a click on it
#     opening the offer, and "lastUpdateCheck" written to settings.json (no notification: "notifications" is off);
#   - Settings' General page: the box ticked, when updates were last looked for, and unticking it saving
#     "checkForUpdates": false;
#   - no check at start when the last was an hour ago, nor when "checkForUpdates" is false;
#   - left open: the hourly look (its timer is posted, not waited for) checks once a day has passed, and not before.
#
# It asks GitHub's API a few times (unauthenticated: 60 an hour from one address).
#
#   python tests\live_update_test.py
import calendar
import ctypes
import json
import os
import sys
import time
from ctypes import wintypes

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

        # 3. The check at start, never made before: a banner saying "Click here to update", which a click answers
        #    with the offer; when it was made is written to settings.json.
        with Live(tabs=[pane('Command Prompt')], start_wait=4,
                  settings={'checkForUpdates': True, 'notifications': False, 'lastUpdateCheck': ''}) as t:
            time.sleep(10)  # the check is 10 s after starting (4 s of them waited above)
            t.shot('update-automatic')  # "Termi-nous 0.1.x is available. Click here to update."
            t.check(update_dialog(t.proc.pid) is None, 'the check at start opens no dialog by itself')
            last = settings_now(t).get('lastUpdateCheck', '')
            t.check(len(last) == 20 and last.endswith('Z') and abs(time.time() - utc_seconds(last)) < 120,
                    'lastUpdateCheck written to settings.json', last)
            click_banner(t)
            check_offer(t, 'banner')
            # Settings: the box ticked, and when updates were last looked for.
            dialog = open_settings(t)
            if dialog and show_page(dialog, 'General'):
                box = find_child(dialog, ID_CHECK_UPDATES)
                t.check(bool(box) and user32.SendMessageW(box, BM_GETCHECK, 0, 0) == 1, 'the box is ticked')
                line = find_child(dialog, ID_LAST_CHECK)
                t.check(bool(line) and text_of(line).startswith('Updates were last looked for on '),
                        'Settings says when updates were last looked for', text_of(line) if line else '')
                shot_window('update-settings-general', dialog)
                # Unticked and saved: "checkForUpdates": false.
                user32.SendMessageW(box, BM_CLICK, 0, 0)
                user32.SendMessageW(dialog, WM_COMMAND, IDOK, 0)
                t.check(wait_until(lambda: settings_now(t).get('checkForUpdates') is False, 4),
                        'unticking it saves "checkForUpdates": false')
        failures += t.failures

        # 4. Checked an hour ago: no check at start (settings.json's date stays as it was).
        recent = time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime(time.time() - 3600))
        with Live(tabs=[pane('Command Prompt')], start_wait=4,
                  settings={'checkForUpdates': True, 'notifications': False, 'lastUpdateCheck': recent}) as t:
            time.sleep(13)
            t.check(settings_now(t).get('lastUpdateCheck') == recent, 'no check within a day of the last')
        failures += t.failures

        # 5. Turned off: no check at start, though none was ever made.
        with Live(tabs=[pane('Command Prompt')], start_wait=4,
                  settings={'checkForUpdates': False, 'notifications': False, 'lastUpdateCheck': ''}) as t:
            time.sleep(13)
            t.check(settings_now(t).get('lastUpdateCheck') == '', 'no check when "checkForUpdates" is false')
        failures += t.failures

        # 6. Left open while the day since the last check runs out, 40 s from here. With TN_LIVE_TICK, for a build whose
        #    hourly look comes every few seconds, that is waited for instead of posted.
        due = time.time() + 40
        last = time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime(due - 24 * 60 * 60))
        with Live(tabs=[pane('Command Prompt')], start_wait=4,
                  settings={'checkForUpdates': True, 'notifications': False, 'lastUpdateCheck': last}) as t:
            def look():
                if not os.environ.get('TN_LIVE_TICK'):
                    user32.PostMessageW(t.hwnd, 0x0113, 4, 0)  # WM_TIMER, kTimerUpdateCheck

            time.sleep(12)
            look()
            time.sleep(3)
            t.check(time.time() < due and settings_now(t).get('lastUpdateCheck') == last, 'left open: no check before the day has passed')
            time.sleep(max(0.0, due + 2 - time.time()))
            look()
            t.check(wait_until(lambda: settings_now(t).get('lastUpdateCheck') != last, 25), 'left open: a check once it has',
                    settings_now(t).get('lastUpdateCheck'))
            t.shot('update-left-open')
        failures += t.failures
    finally:
        os.environ.pop('TN_UPDATE_AS_VERSION', None)
    sys.exit(1 if failures else 0)


ID_CHECK_UPDATES, ID_LAST_CHECK = 120, 121  # the General page's box and the line under it (SettingsDialog.cpp)
BM_GETCHECK, BM_CLICK, WM_COMMAND, IDOK = 0x00F0, 0x00F5, 0x0111, 1
WM_LBUTTONDOWN, WM_LBUTTONUP = 0x0201, 0x0202
user32.GetDlgCtrlID.argtypes = [wintypes.HWND]
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]


def settings_now(t):
    with open(t.settings_path, encoding='utf-8') as f:
        return json.load(f)


def utc_seconds(text):
    return calendar.timegm(time.strptime(text, '%Y-%m-%dT%H:%M:%SZ'))


def find_child(parent, ctrl_id):
    for c in children(parent):
        if user32.GetDlgCtrlID(c) == ctrl_id:
            return c
    return None


def click_banner(t):
    """A click on the status message, at the bottom right of the panel."""
    r = wintypes.RECT()
    user32.GetClientRect(t.hwnd, ctypes.byref(r))
    x, y = r.right - 40, r.bottom - 20
    user32.PostMessageW(t.hwnd, WM_LBUTTONDOWN, 1, (y << 16) | x)
    user32.PostMessageW(t.hwnd, WM_LBUTTONUP, 0, (y << 16) | x)


def dialog_about_page(dialog):
    """The About page: the child dialog holding the Check for Updates... button."""
    for page in children(dialog):
        if class_of(page) == '#32770' and user32.IsWindowVisible(page):
            if any(class_of(c) == 'Button' and text_of(c).replace('&', '') == 'Check for Updates...' for c in children(page)):
                return page
    return dialog


if __name__ == '__main__':
    main()
