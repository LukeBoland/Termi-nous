# Live test of the Session Finished notification, seen on screen (see live_harness.py): with Termi-nous not in front,
# a session that exits brings up Windows' notification, which Windows shows at the bottom right of the primary
# monitor. That corner is taken before and twice after, and saved to look at; the check is that a new plain
# background (the notification's, around its text and icon) covers a good part of where it shows.
# Windows doesn't show notifications while Do Not Disturb is on, or full screen apps are running.
#
#   python tests\live_notification_test.py
import ctypes
import os
import time

from live_harness import Live, MONITORINFOEXW, pane, save_png, screenshot_rect, user32

OUT = os.path.join(os.environ['TEMP'], 'tn-live')
os.makedirs(OUT, exist_ok=True)


def primary_corner(w=760, h=420):
    """The bottom right of the primary monitor, above the taskbar, where Windows shows notifications."""
    hmon = user32.MonitorFromPoint(ctypes.c_longlong(0), 1)  # MONITOR_DEFAULTTOPRIMARY, the point (0, 0)
    mi = MONITORINFOEXW()
    mi.cbSize = ctypes.sizeof(mi)
    user32.GetMonitorInfoW(hmon, ctypes.byref(mi))
    m = mi.rcMonitor
    return m.right - w, m.bottom - h, w, h


def save(name, shot):
    path = os.path.join(OUT, name + '.png')
    save_png(path, *shot)
    print('shot   %s (%s)' % (name, path), flush=True)


def dominant(shot):
    """The commonest colour (to the nearest 16) where a notification would be, bottom right above the taskbar, and
    the share of that area it covers: a notification fills it with its own plain background."""
    w, h, data = shot
    counts = {}
    total = 0
    for y in range(h - 175, h - 75, 3):
        for x in range(w - 360, w - 30, 3):
            i = (y * w + x) * 4
            key = (data[i] >> 4, data[i + 1] >> 4, data[i + 2] >> 4)
            counts[key] = counts.get(key, 0) + 1
            total += 1
    colour, n = max(counts.items(), key=lambda kv: kv[1])
    return colour, n / max(1, total)


with Live(tabs=[pane('Command Prompt'), pane('Command Prompt')], start_wait=5, settings={'notifications': True}) as t:
    corner = primary_corner()
    print('       primary monitor corner at %d,%d (%dx%d)' % corner, flush=True)
    t.check(user32.GetForegroundWindow() != t.hwnd, 'Termi-nous is not in front (notifications are for then)')
    before = screenshot_rect(*corner)
    save('notify-before', before)
    t.run('exit 3', wait=0.2)
    time.sleep(1.5)
    soon = screenshot_rect(*corner)
    save('notify-1.5s', soon)
    time.sleep(2.5)
    later = screenshot_rect(*corner)
    save('notify-4s', later)
    was, _ = dominant(before)
    shown = [dominant(soon), dominant(later)]
    print('       where a notification shows: %s before, then %s' % (was, shown), flush=True)
    t.check(any(colour != was and share > 0.25 for colour, share in shown),
            'a notification covers the bottom right of the primary monitor (a new plain background there)')
    t.shot('notify-pane')
    failures = t.failures
raise SystemExit(1 if failures else 0)
