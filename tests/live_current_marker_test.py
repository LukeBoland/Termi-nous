# Live test of the marker on the tab in use (see live_harness.py). No keys are typed.
#   1. In the bar, the section holding the session in use is outlined in its colour with a taller strip: with a
#      PowerShell and a Command Prompt session open, the bar has clearly more of PowerShell's blue when the PowerShell
#      one is in use than when the Command Prompt one is (both are open, so both have their strip either way).
#   2. In the section's menu, the session in use has a bar in the section's colour at its left: the menu is opened by a
#      click posted to the tab bar, and a screenshot kept to look at.
#
#   python tests\live_current_marker_test.py [dark|light|highContrast]   (dark if not given; the blue-pixel check is
#   left out in high contrast, which has its own colours: look at the screenshots)
import ctypes
import sys
import time
from ctypes import wintypes

from live_harness import MONITORINFOEXW, Live, pane, user32

POWERSHELL_BLUE = (0x2D, 0x7D, 0xD2)
SECTIONS = ['PowerShell', 'Command Prompt', 'WSL']


def tab_bar():
    found = []

    def each(h, _):
        buf = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(h, buf, 64)
        if buf.value == 'TermiNousTabBar' and user32.IsWindowVisible(h):
            found.append(h)
        return True

    user32.EnumWindows(ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)(each), 0)
    return found[0] if found else None


def count_in_bar(t, bar, colour):
    """Pixels of `colour` in the tab bar, from a screenshot of its monitor."""
    w, h, data = t.screenshot(whole_monitor=True)
    info = MONITORINFOEXW()
    info.cbSize = ctypes.sizeof(MONITORINFOEXW)
    user32.GetMonitorInfoW(user32.MonitorFromWindow(bar, 2), ctypes.byref(info))
    r = wintypes.RECT()
    user32.GetWindowRect(bar, ctypes.byref(r))
    left, top = max(0, r.left - info.rcMonitor.left), max(0, r.top - info.rcMonitor.top)
    right, bottom = min(w, r.right - info.rcMonitor.left), min(h, r.bottom - info.rcMonitor.top)
    count = 0
    for y in range(top, bottom):
        row = y * w * 4
        for x in range(left, right):
            i = row + x * 4
            if abs(data[i + 2] - colour[0]) < 10 and abs(data[i + 1] - colour[1]) < 10 and abs(data[i] - colour[2]) < 10:
                count += 1
    return count


def main(theme):
    failures = 0
    counts = {}
    # The first tab in workspace.json is the one in use.
    for name, tabs in (('powershell', [pane('Windows PowerShell'), pane('Command Prompt')]),
                       ('cmd', [pane('Command Prompt'), pane('Windows PowerShell')])):
        with Live(tabs=tabs, settings={'sectionOrder': SECTIONS, 'theme': theme}, start_wait=5) as t:
            bar = tab_bar()
            t.check(bool(bar), 'the tab bar is there')
            if bar:
                time.sleep(1.0)
                counts[name] = count_in_bar(t, bar, POWERSHELL_BLUE)
                t.shot('current-marker-bar-%s-%s' % (theme, name), whole_monitor=True)
                if name == 'powershell':
                    scale = (user32.GetDpiForWindow(bar) or 96) / 96.0
                    xy = (int(18 * scale) << 16) | int(110 * scale)  # within the first tab, PowerShell
                    user32.PostMessageW(bar, 0x0201, 1, xy)
                    user32.PostMessageW(bar, 0x0202, 0, xy)
                    time.sleep(1.5)
                    t.shot('current-marker-menu-' + theme, whole_monitor=True)
                    user32.PostMessageW(t.hwnd, 0x0100, 0x1B, 0)  # Escape closes the menu
        failures += t.failures  # after the with: an error inside it is counted there
    if len(counts) == 2 and theme != 'highContrast':
        ok = counts['powershell'] >= counts['cmd'] + 300
        print('%s the PowerShell section is marked when its session is in use (blue pixels in the bar: %d in use, '
              '%d not)' % ('ok    ' if ok else 'FAILED', counts['powershell'], counts['cmd']))
        failures += 0 if ok else 1
    return failures


if __name__ == '__main__':
    raise SystemExit(1 if main(sys.argv[1] if len(sys.argv) > 1 else 'dark') else 0)
