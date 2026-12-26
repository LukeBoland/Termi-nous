# Live test of Drag-and-Drop Tab Reordering, Pane Header Swapping, and Tear-Off Detach (see live_harness.py):
#   1. Starts with sectionOrder ["PowerShell", "Command Prompt", "WSL"] and drags the first section tab horizontally
#      past the second on TermiNousTabBar, verifying settings.json persists the reordered sectionOrder.
#   2. Splits a Command Prompt tab right into 2 panes in distinct folders (left_dir, right_dir), drags the right
#      pane's header onto the left pane, and verifies the left pane now holds right_dir (panes swapped).
#   3. Drags the right pane's header outside the bottom edge of the panel and verifies a standalone
#      TermiNousDetachedWindowClass window opens via tear-off detach.
#
#   python tests\live_drag_reorder_test.py
import ctypes
from ctypes import wintypes
import json
import os
import shutil
import tempfile
import time

from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, WM_CLOSE, pane

user32 = ctypes.windll.user32
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
WM_MOUSEMOVE = 0x0200
MK_LBUTTON = 0x0001
VK_P = 0x50
SETTINGS_PATH = os.path.join(os.environ['APPDATA'], 'Termi-nous', 'settings.json')


def lparam_xy(x, y):
    return ((y & 0xFFFF) << 16) | (x & 0xFFFF)


def find_window_by_class(class_name):
    found = []
    EnumProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def cb(hwnd, _):
        if not user32.IsWindowVisible(hwnd):
            return True
        cls = ctypes.create_unicode_buffer(128)
        user32.GetClassNameW(hwnd, cls, 128)
        if cls.value == class_name:
            found.append(hwnd)
        return True

    user32.EnumWindows(EnumProc(cb), 0)
    return found


def wait_until(cond, seconds=8.0, step=0.1):
    end = time.time() + seconds
    while time.time() < end:
        v = cond()
        if v:
            return v
        time.sleep(step)
    return cond()


def drag(hwnd, x0, y0, x1, y1, steps=8):
    user32.PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lparam_xy(x0, y0))
    time.sleep(0.08)
    for i in range(1, steps + 1):
        mx = int(x0 + (x1 - x0) * i / steps)
        my = int(y0 + (y1 - y0) * i / steps)
        user32.PostMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, lparam_xy(mx, my))
        time.sleep(0.04)
    user32.PostMessageW(hwnd, WM_LBUTTONUP, 0, lparam_xy(x1, y1))
    time.sleep(0.35)


def read_section_order():
    return json.loads(open(SETTINGS_PATH, encoding='utf-8').read()).get('sectionOrder', [])


def read_text(path):
    return open(path, 'rb').read().decode('utf-8', 'replace').strip() if os.path.isfile(path) else ''


def main():
    tmp = tempfile.mkdtemp(prefix='tn_live_drag_')
    dir_left = os.path.join(tmp, 'dir_left')
    dir_right = os.path.join(tmp, 'dir_right')
    os.makedirs(dir_left)
    os.makedirs(dir_right)
    out_file = os.path.join(tmp, 'cwd.txt')

    try:
        with Live(tabs=[pane('Command Prompt', dir_left)], start_wait=5,
                  settings={'sectionOrder': ['PowerShell', 'Command Prompt', 'WSL'],
                            'panelWidthPercent': 50}) as t:
            # 1. Drag first section tab ("PowerShell") across second ("Command Prompt") on TermiNousTabBar.
            bars = wait_until(lambda: find_window_by_class('TermiNousTabBar'), 5.0)
            t.check(bool(bars), 'TermiNousTabBar window found')
            if bars:
                bar = bars[0]
                scale = (user32.GetDpiForWindow(bar) or 96) / 96.0
                # Within those two tabs also when there are so many that the bar begins with an arrow to scroll them.
                drag(bar, int(100 * scale), int(18 * scale), int(300 * scale), int(18 * scale), steps=10)
                time.sleep(0.5)
                order = read_section_order()
                ps_idx = order.index('PowerShell') if 'PowerShell' in order else -1
                cmd_idx = order.index('Command Prompt') if 'Command Prompt' in order else -1
                t.check(cmd_idx >= 0 and ps_idx > cmd_idx,
                        'drag-and-drop reordered section tabs and persisted sectionOrder',
                        repr(order[:5]))

            # 2. Split right into 2 panes; move right pane to dir_right; drag right header onto left pane to swap.
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.45)
            t.send_text('Split Pane Right')
            time.sleep(0.35)
            t.press(VK_RETURN, wait=1.5)

            t.run('cd /d "' + dir_right + '"', wait=0.8)

            rc = wintypes.RECT()
            user32.GetClientRect(t.hwnd, ctypes.byref(rc))
            w, h = rc.right - rc.left, rc.bottom - rc.top
            scale_main = (user32.GetDpiForWindow(t.hwnd) or 96) / 96.0
            hdr_y = int(10 * scale_main)
            left_x = int(w * 0.25)
            right_x = int(w * 0.75)

            drag(t.hwnd, right_x, hdr_y, left_x, hdr_y, steps=8)
            time.sleep(0.4)

            # Click the left pane body and check its cwd: after swap, left pane must be in dir_right!
            user32.PostMessageW(t.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lparam_xy(left_x, int(h * 0.5)))
            user32.PostMessageW(t.hwnd, WM_LBUTTONUP, 0, lparam_xy(left_x, int(h * 0.5)))
            time.sleep(0.3)
            t.run('cd > "' + out_file + '"', wait=1.2)
            got_cwd = read_text(out_file)
            t.check(os.path.basename(got_cwd).lower() == 'dir_right',
                    'dragging right pane header onto left pane swapped the panes', repr(got_cwd))

            # 3. Drag right pane header outside the bottom edge of the panel to tear it off into a detached window.
            drag(t.hwnd, right_x, hdr_y, right_x, h + int(80 * scale_main), steps=8)
            detached = wait_until(lambda: find_window_by_class('TermiNousDetachedWindowClass'), 5.0)
            t.check(len(detached) == 1, 'dragging pane header outside panel tore off a detached window', repr(detached))
            for dw in detached:
                user32.PostMessageW(dw, WM_CLOSE, 0, 0)
            wait_until(lambda: not find_window_by_class('TermiNousDetachedWindowClass'), 4.0)

        return 1 if t.failures else 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(main())
