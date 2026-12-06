# Live test of the tab bar scrolling when it has more sections than F keys (more than 12), in the running program
# (see live_harness.py):
#
#   - 14 made-up sections come first (sectionOrder), so the bar has at least 17 and shows 10 at a time, on F2..F11;
#   - F2 and F11 open the first and tenth shown;
#   - F12 scrolls right one section and opens the one that came into view, again for the next;
#   - F2 then opens the section two along from the start;
#   - F1 scrolls back left one and opens the one that came into view;
#   - the wheel over the tabs scrolls them too (F4 then opens the fifth).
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

from live_harness import Live, pane, user32

WM_HOTKEY, WM_CHAR, WM_KEYDOWN, WM_MOUSEWHEEL = 0x0312, 0x0102, 0x0100, 0x020A
VK_ESCAPE = 0x1B
HOTKEY_SECTION = 100  # + 0 for F1 (TabBar.cpp's kHotkeySection)

T = os.path.join(os.environ['TEMP'], 'tn-live', 'bar-scroll')
EXE = os.path.join(T, 'tnsection.exe')
COUNT = 14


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
              settings=lambda s: {'profiles': list(s.get('profiles', [])) + profiles,
                                  'sectionOrder': [name(i) for i in range(COUNT)],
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

        step([2], 0, 'F2 opens the first section shown')
        step([11], 9, 'F11 opens the tenth')
        t.shot('bar-scroll-start', whole_monitor=True)
        step([12], 10, 'F12 scrolls right one and opens the section that came into view')
        step([12], 11, 'and again for the next')
        step([2], 2, 'F2 then opens the third section (the bar is two along)')
        step([1], 1, 'F1 scrolls left one and opens the section that came into view')
        t.shot('bar-scroll-left', whole_monitor=True)

        # The wheel over the tabs: down scrolls right, so the bar starts at the third.
        bar = t.bar()
        r = wintypes.RECT()
        user32.GetWindowRect(bar, ctypes.byref(r))
        x, y = (r.left + r.right) // 2, r.top + 12
        user32.PostMessageW(bar, WM_MOUSEWHEEL, ctypes.c_uint32((-120 & 0xFFFF) << 16).value,
                            ((y & 0xFFFF) << 16) | (x & 0xFFFF))
        time.sleep(0.8)
        t.shot('bar-scroll-wheel', whole_monitor=True)
        # (A section with a session would offer that first, so this one has none yet.)
        step([4], 4, 'the wheel over the tabs scrolls them (F4 then opens the fifth)')
        failures = t.failures
finally:
    time.sleep(1.0)  # the copies of cmd.exe have closed with Termi-nous
    shutil.rmtree(T, ignore_errors=True)
raise SystemExit(1 if failures else 0)
