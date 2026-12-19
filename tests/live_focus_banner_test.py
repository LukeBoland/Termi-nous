# Live test of the focus mode banner (see live_harness.py). Keys and clicks are posted to Termi-nous's window.
#   In each theme (dark, light, high contrast) and with a split tab:
#   1. Ctrl+Shift+Enter turns focus mode on: the terminal moves up into the tabs' place, and "Click here to leave
#      Focus Mode" shows at the top centre of it (that part of the window changes; a screenshot is kept to look at).
#   2. A click away from the banner leaves focus mode on.
#   3. A click on the banner turns it off: the terminal moves back down and the banner is gone.
#
#   python tests\live_focus_banner_test.py
import ctypes
import time
from ctypes import wintypes

from live_harness import Live, pane, user32, HERE

VK_RETURN, VK_CONTROL, VK_SHIFT = 0x0D, 0x11, 0x10
WM_LBUTTONDOWN, WM_LBUTTONUP = 0x0201, 0x0202


def top_of(hwnd):
    r = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    return r.top


def middle(t):
    """The top centre of the window's client area, where the banner goes, and the pixels of a 300 x 40 box there."""
    w, h, data = t.screenshot()
    cx, cy = w // 2, 32
    box = bytes(data[(y * w + x) * 4 + c] for y in range(cy - 20, cy + 20, 2) for x in range(cx - 150, cx + 150, 2)
                for c in range(3))
    return (cx, cy), box


def differs(a, b):
    return sum(1 for i in range(0, len(a), 3) if a[i:i + 3] != b[i:i + 3])


def click(t, x, y):
    xy = (y << 16) | x
    user32.PostMessageW(t.hwnd, WM_LBUTTONDOWN, 1, xy)
    user32.PostMessageW(t.hwnd, WM_LBUTTONUP, 0, xy)
    time.sleep(1.0)


def split_tab():
    leaf = {'type': 'pane', 'profile': 'Command Prompt', 'cwd': HERE}
    return {'title': '', 'category': 'local', 'broadcast': False,
            'tree': {'type': 'split', 'axis': 'horizontal', 'ratio': 0.5, 'first': leaf, 'second': dict(leaf)}}


def run(theme, tabs, name):
    with Live(tabs=tabs, settings={'theme': theme, 'tabBarAutoHide': False}, start_wait=4) as t:
        time.sleep(1.0)
        normal_top = top_of(t.hwnd)
        _, before = middle(t)
        t.press(VK_RETURN, (VK_CONTROL, VK_SHIFT), wait=1.0)
        focus_top = top_of(t.hwnd)
        t.check(focus_top < normal_top, '%s: focus mode moves the terminal up into the tabs\' place' % name,
                'top %d, was %d' % (focus_top, normal_top))
        (cx, cy), shown = middle(t)
        changed = differs(before, shown)
        t.check(changed > 300, '%s: the banner shows at the top centre' % name, '%d pixels changed' % changed)
        t.shot('focus-banner-' + name)
        w, h, _ = t.screenshot()
        click(t, 20, h - 20)
        t.check(top_of(t.hwnd) == focus_top, '%s: a click away from the banner leaves focus mode on' % name)
        click(t, cx, cy)
        t.check(top_of(t.hwnd) == normal_top, '%s: a click on the banner leaves focus mode' % name,
                'top %d, expected %d' % (top_of(t.hwnd), normal_top))
        _, after = middle(t)
        left = differs(before, after)
        t.check(left < 300, '%s: the banner is gone' % name, '%d pixels still differ' % left)
        t.shot('focus-banner-%s-after' % name)
    return t.failures


def main():
    failures = 0
    for theme in ('dark', 'light', 'highContrast'):
        failures += run(theme, [pane('Command Prompt')], theme)
    failures += run('dark', [split_tab()], 'split')
    print('FAILED %d' % failures if failures else 'All passed')
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
