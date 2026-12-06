# Live test of the themes and backdrops, in the running program (see live_harness.py): Termi-nous started with each
# of dark, light and highContrast, and with Mica and Acrylic behind a partly see-through panel, each screenshotted
# (the panel, its tab bar with the switches, and the command palette over it). The tab bar's colour is measured
# (its most common one); the rest is for looking at.
#
# settings.json is put back after each run.
#
#   python tests\live_themes_test.py
import collections
import ctypes
import time
from ctypes import wintypes

from live_harness import CTRL, MONITORINFOEXW, SHIFT, VK_ESCAPE, Live, user32

VK_P = 0x50
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]

RUNS = [
    # name, settings, expected tab bar colour, expected pane header colour, expected palette bg colour
    ('dark', {'theme': 'dark', 'backdrop': 'none', 'opacity': 1.0},
     (0x18, 0x1C, 0x24), (0x1F, 0x26, 0x33), (0x16, 0x1B, 0x24)),
    ('light', {'theme': 'light', 'backdrop': 'none', 'opacity': 1.0},
     (0xDF, 0xE3, 0xE8), (0xE5, 0xEA, 0xF0), (0xFF, 0xFF, 0xFF)),
    ('highContrast', {'theme': 'highContrast', 'backdrop': 'none', 'opacity': 1.0},
     (0x00, 0x00, 0x00), (0x00, 0x00, 0x00), (0x00, 0x00, 0x00)),
    ('mica', {'theme': 'dark', 'backdrop': 'mica', 'opacity': 0.8}, None, None, None),
    ('acrylic', {'theme': 'dark', 'backdrop': 'acrylic', 'opacity': 0.8}, None, None, None),
    ('light-acrylic', {'theme': 'light', 'backdrop': 'acrylic', 'opacity': 0.8}, None, None, None),
]


def window_rect(hwnd):
    r = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    return r


def common_colour(w, h, data, rect, origin):
    """The most common colour in a rectangle of a screenshot (screen coordinates; the shot starts at origin)."""
    counts = collections.Counter()
    for y in range(max(0, rect.top - origin[1]), min(h, rect.bottom - origin[1]), 2):
        for x in range(max(0, rect.left - origin[0]), min(w, rect.right - origin[0]), 3):
            i = (y * w + x) * 4
            counts[(data[i + 2], data[i + 1], data[i])] += 1
    return counts.most_common(1)[0][0] if counts else None


def near(a, b, tolerance=6):
    return a is not None and all(abs(x - y) <= tolerance for x, y in zip(a, b))


def run(name, settings, bar_colour, header_colour, palette_colour):
    with Live(start_wait=5, settings=settings) as t:
        w, h, data = t.screenshot(whole_monitor=True)
        panel = window_rect(t.hwnd)
        mi = MONITORINFOEXW()
        mi.cbSize = ctypes.sizeof(mi)
        user32.GetMonitorInfoW(user32.MonitorFromWindow(t.hwnd, 2), ctypes.byref(mi))
        origin = (mi.rcMonitor.left, mi.rcMonitor.top)
        bar = t.bar()
        got = common_colour(w, h, data, window_rect(bar), origin) if bar else None
        hdr = common_colour(w, h, data, wintypes.RECT(panel.left + 80, panel.top + 3, panel.right - 20, panel.top + 18), origin)
        corner = common_colour(w, h, data, wintypes.RECT(panel.left, panel.bottom - 8, panel.left + 8, panel.bottom), origin)
        print('       %s: tab bar %s, pane header %s, panel corner %s' % (
            name, got and '#%02X%02X%02X' % got, hdr and '#%02X%02X%02X' % hdr,
            corner and '#%02X%02X%02X' % corner), flush=True)
        if bar_colour:
            t.check(near(got, bar_colour), '%s: the tab bar is #%02X%02X%02X' % ((name,) + bar_colour),
                    got and '#%02X%02X%02X' % got)
        if header_colour:
            t.check(near(hdr, header_colour), '%s: the pane header is #%02X%02X%02X' % ((name,) + header_colour),
                    hdr and '#%02X%02X%02X' % hdr)
        t.shot('theme-%s' % name, whole_monitor=True)
        t.press(VK_P, CTRL + SHIFT, 0.8)
        w2, h2, data2 = t.screenshot(whole_monitor=True)
        cx = (panel.left + panel.right) // 2
        pal = common_colour(w2, h2, data2, wintypes.RECT(cx - 120, panel.top + 56, cx + 120, panel.top + 140), origin)
        print('       %s: palette bg %s' % (name, pal and '#%02X%02X%02X' % pal), flush=True)
        if palette_colour:
            t.check(near(pal, palette_colour), '%s: the command palette is #%02X%02X%02X' % ((name,) + palette_colour),
                    pal and '#%02X%02X%02X' % pal)
        t.shot('theme-%s-palette' % name, whole_monitor=True)
        t.press(VK_ESCAPE, wait=0.5)
        return t.failures


# One run a process, named on the command line (all of them, one after another, if none is): a Termi-nous started
# straight after another closed comes up in front with no window to give the focus back to.
import subprocess
import sys

if len(sys.argv) > 1:
    chosen = [r for r in RUNS if r[0] == sys.argv[1]]
    raise SystemExit(1 if not chosen or run(*chosen[0]) else 0)
failures = 0
for row in RUNS:
    failures += subprocess.call([sys.executable, __file__, row[0]]) != 0
    time.sleep(3.0)
print('%d of %d runs failed' % (failures, len(RUNS)), flush=True)
raise SystemExit(1 if failures else 0)
