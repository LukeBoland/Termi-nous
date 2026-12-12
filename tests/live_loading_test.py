# Live test of the loading screen (see live_harness.py). TN_TEST_PLUGIN_DELAY_MS makes each plugin step slower, as a
# first start after installing (the new DLLs scanned) is.
#   - slow start: the loading screen shows on Termi-nous's monitor, says which plugin is loading, its bar moves, and it
#     doesn't take the focus; the panel and the tab bar stay hidden until it has gone; then the palette opens;
#   - quick start (no delay): no loading screen;
#   - started at sign-in (--at-login), slow: no loading screen (Termi-nous starts hidden).
#
#   python tests\live_loading_test.py
import os
import sys
import time

from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane, user32
from live_dialogs import SETTINGS_TITLE, close_dialog, shot_window, wait_until

VK_P = 0x50
LOADING = 'TermiNousLoading'
SETTINGS = {'checkForUpdates': False, 'notifications': False}


def loading_window():
    hwnd = user32.FindWindowW(LOADING, None)
    return hwnd if hwnd and user32.IsWindowVisible(hwnd) else None


def bar_visible():
    bar = user32.FindWindowW('TermiNousTabBar', None)
    return bool(bar and user32.IsWindowVisible(bar))


def main():
    failures = 0

    # 1. A slow start: the loading screen, then Termi-nous.
    os.environ['TN_TEST_PLUGIN_DELAY_MS'] = '250'
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=0.3, settings=SETTINGS, ready=False) as t:
            screen = wait_until(loading_window, 5, 0.05)
            t.check(bool(screen), 'the loading screen shows')
            if screen:
                t.check(t.monitor_of(screen) == t.monitor, "it is on Termi-nous's monitor", t.monitor_of(screen))
                t.check(user32.GetForegroundWindow() != screen, "it doesn't take the focus")
                t.check(not user32.IsWindowVisible(t.hwnd), 'the panel is hidden while it shows')
                t.check(not bar_visible(), 'the tab bar is hidden while it shows')
                time.sleep(0.8)
                shot_window('loading-early', screen)
                time.sleep(3.0)
                if loading_window():
                    shot_window('loading-later', screen)  # further along
                gone = wait_until(lambda: not loading_window(), 30, 0.1)
                t.check(bool(gone), 'it goes once everything has loaded')
                t.check(bool(wait_until(lambda: user32.IsWindowVisible(t.hwnd), 5)), 'then the panel shows')
                time.sleep(1.5)  # the panel slides in
                t.ready()
                # Ready: the command palette opens, and runs Settings... from it.
                t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.8)
                t.shot('loading-ready')  # the command palette
                t.send_text('Settings...')
                time.sleep(0.5)
                t.press(VK_RETURN, wait=0.5)
                dialog = wait_until(lambda: user32.FindWindowW('#32770', SETTINGS_TITLE), 6)
                t.check(bool(dialog), 'then Ctrl+Shift+P opens the palette, and Settings... from it')
                if dialog:
                    close_dialog(dialog)
        failures += t.failures
    finally:
        os.environ.pop('TN_TEST_PLUGIN_DELAY_MS', None)

    # 2. A quick start: none.
    with Live(tabs=[pane('Command Prompt')], start_wait=0.2, settings=SETTINGS) as t:
        seen = wait_until(loading_window, 3, 0.02)
        t.check(not seen, 'no loading screen on a quick start')
    failures += t.failures

    # 3. Started at sign-in, slowly: none (Termi-nous starts hidden).
    os.environ['TN_TEST_PLUGIN_DELAY_MS'] = '150'
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=0.2, settings=SETTINGS, args=['--at-login'],
                  ready=False) as t:
            seen = wait_until(loading_window, 7, 0.05)
            t.check(not seen, 'no loading screen when started at sign-in')
            t._wait_answering(t.hwnd, 60)
            t.check(True, 'it finished starting')
    finally:
        os.environ.pop('TN_TEST_PLUGIN_DELAY_MS', None)
    failures += t.failures
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
