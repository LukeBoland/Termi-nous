# Live test of the tab bar scrolling when it has more sections than F keys (more than 12), in the running program
# (see live_harness.py). Plugins are turned off and the user's profiles hidden, so the bar has 17 sections: Extra 01,
# Command Prompt (the open session's), then Extra 02..Extra 16. The sections Termi-nous finds itself (PowerShell, WSL)
# are hidden too.
#
#   - at the far left, F1 opens the first section (no left arrow key) and F11 the eleventh;
#   - F12 scrolls right and opens the section that came into view (the first step skips one, for the left arrow);
#   - in the middle F2 opens the first section shown;
#   - at the far right (reached with the wheel), F12 opens the last section and F2 the first shown;
#   - F1 scrolls back left one and opens the section that came into view;
#   - the wheel over the tabs scrolls them too (F4 then opens the fourth shown, after the left arrow);
#   - a click on an arrow scrolls the tabs by one without opening a section, and one on a dimmed arrow does nothing.
#
# Each section has one profile: a copy of cmd.exe (named so its section is the profile's name) that writes a marker
# file when started, which tells which section's menu the keys opened. The copy and the markers are in %TEMP%\tn-live
# and removed afterwards; settings.json and workspace.json are put back by the harness.
#
#   python tests\live_bar_scroll_test.py
import ctypes
import glob
import os
import shutil
import time
from ctypes import wintypes

from live_harness import Live, pane, screenshot_rect, user32

WM_HOTKEY, WM_CHAR, WM_KEYDOWN, WM_MOUSEWHEEL = 0x0312, 0x0102, 0x0100, 0x020A
VK_ESCAPE = 0x1B
HOTKEY_SECTION = 100  # + 0 for F1 (TabBar.cpp's kHotkeySection)

T = os.path.join(os.environ['TEMP'], 'tn-live', 'bar-scroll')
EXE = os.path.join(T, 'tnsection.exe')
COUNT = 16
BUILT_IN = ['PowerShell', 'Windows PowerShell', 'WSL', 'Git Bash', 'Azure Cloud Shell', 'Developer Command Prompt',
            'Developer PowerShell']
PLUGINS = sorted(d for d in os.listdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'plugins'))
                 if os.path.isdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'plugins', d)))


def name(i):
    return 'Extra %02d' % (i + 1)


def marker(i):
    return os.path.join(T, 'opened-%02d.txt' % (i + 1))


def opened():
    """The sections whose profile has started since the markers were last cleared (0-based)."""
    return sorted(int(os.path.basename(p)[7:9]) - 1 for p in glob.glob(os.path.join(T, 'opened-*.txt')))


def clear():
    for p in glob.glob(os.path.join(T, 'opened-*.txt')):
        os.remove(p)


shutil.rmtree(T, ignore_errors=True)
os.makedirs(T)
shutil.copy(os.path.join(os.environ['SystemRoot'], 'System32', 'cmd.exe'), EXE)
profiles = [{'name': name(i), 'commandline': '"%s" /k type nul > "%s"' % (EXE, marker(i))} for i in range(COUNT)]
user_window = user32.GetForegroundWindow()
failures = 1
try:
    with Live(tabs=[pane('Command Prompt')], start_wait=6,
              settings=lambda s: {'profiles': [dict(p, hidden=True) for p in s.get('profiles', [])
                                               if p.get('name') != 'Command Prompt'] + profiles,
                                  'disabledPlugins': PLUGINS,
                                  # Sections Termi-nous finds itself, not from profiles in settings.json.
                                  'hiddenSections': BUILT_IN,
                                  'sectionOrder': [name(0), 'Command Prompt'] + [name(i) for i in range(1, COUNT)],
                                  'tabSwitchFKeys': True}) as t:

        def give_back():
            if user_window and user32.GetForegroundWindow() != user_window:
                user32.SetForegroundWindow(user_window)
                time.sleep(0.4)

        def key(n):
            """Ctrl+Alt+F(n), as the system-wide hotkey arrives."""
            user32.PostMessageW(t.hwnd, WM_HOTKEY, HOTKEY_SECTION + n - 1, 0)
            time.sleep(1.0)

        def launch():
            """The open menu's first row: a new session of the section's profile."""
            user32.PostMessageW(t.bar(), WM_CHAR, ord('1'), 0)
            time.sleep(2.5)
            give_back()

        def step(keys, expect, what):
            clear()
            for n in keys:
                key(n)
            launch()
            got = opened()
            t.check(got == [expect], what, 'opened %s, expected %s' % ([name(i) for i in got], name(expect)))

        def wheel(times):
            bar = t.bar()
            r = wintypes.RECT()
            user32.GetWindowRect(bar, ctypes.byref(r))
            x, y = (r.left + r.right) // 2, r.top + 12
            for _ in range(times):
                user32.PostMessageW(bar, WM_MOUSEWHEEL, ctypes.c_uint32((-120 & 0xFFFF) << 16).value,
                                    ((y & 0xFFFF) << 16) | (x & 0xFFFF))
                time.sleep(0.5)

        step([1], 0, 'far left: F1 opens the first section')
        step([11], 9, 'far left: F11 opens the eleventh (Extra 10)')
        t.shot('bar-scroll-far-left', whole_monitor=True)
        step([12], 10, 'F12 scrolls right and opens the section that came into view (Extra 11)')
        step([12], 11, 'and again for the next (Extra 12)')
        step([2], 2, 'F2 then opens the first shown (Extra 03)')
        wheel(5)
        t.shot('bar-scroll-far-right', whole_monitor=True)
        step([12], 15, 'far right: F12 opens the last section (Extra 16)')
        step([2], 5, 'far right: F2 opens the first shown (Extra 06), so F12 did not scroll')
        step([1], 4, 'F1 scrolls left one and opens the section that came into view (Extra 05)')
        step([1, 1, 1, 1, 1, 3], 1, 'back at the far left, F3 opens the third section (Extra 02)')
        wheel(1)
        t.shot('bar-scroll-wheel', whole_monitor=True)
        step([4], 3, 'the wheel over the tabs scrolls them (F4 then opens Extra 04)')

        def click_arrow(right, times=1):
            bar, y = t.bar(), 20
            for _ in range(times):
                # The bar's contents are centred: the left arrow's tab is the first thing that isn't background, and
                # the right arrow's triangle is just before the blue track of the first switch.
                row = bar_picture()
                row = [tuple(row[i:i + 3]) for i in range(y * bar_width() * 4, (y + 1) * bar_width() * 4, 4)]  # BGR
                if right:
                    x = next(i for i in range(len(row) // 2, len(row)) if all(c[0] > 200 and c[2] < 100 for c in row[i:i + 8])) - 34
                else:
                    x = next(i for i, c in enumerate(row) if i > 3 and c != row[3]) + 14
                user32.PostMessageW(bar, 0x0201, 1, (y << 16) | x)  # WM_LBUTTONDOWN
                user32.PostMessageW(bar, 0x0202, 0, (y << 16) | x)
                time.sleep(0.5)

        def bar_width():
            r = wintypes.RECT()
            user32.GetWindowRect(t.bar(), ctypes.byref(r))
            return r.right - r.left

        def bar_picture():
            r = wintypes.RECT()
            user32.GetWindowRect(t.bar(), ctypes.byref(r))
            return screenshot_rect(r.left, r.top, r.right - r.left, 32)[2]

        clear()
        click_arrow(True)
        t.check(not opened(), 'a click on the right arrow opens no section')
        # Sections with no session yet, as the first row of the others' menus is the one they have open.
        step([6], 6, 'and scrolls the tabs by one (F6 then opens Extra 07)')
        click_arrow(False)
        step([8], 7, 'a click on the left arrow scrolls them back (F8 then opens Extra 08)')
        click_arrow(False, 6)
        before = bar_picture()
        click_arrow(False)
        t.check(bar_picture() == before, 'a click on the dimmed left arrow does nothing')
        step([10], 8, 'and F10 still opens the tenth section (Extra 09)')
        t.shot('bar-scroll-arrows', whole_monitor=True)
        failures = t.failures
finally:
    time.sleep(1.0)  # the copies of cmd.exe have closed with Termi-nous
    shutil.rmtree(T, ignore_errors=True)
raise SystemExit(1 if failures else 0)
