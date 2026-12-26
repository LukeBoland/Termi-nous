# Live test of Detaching Tabs & Panes into standalone windows and merging them back (see live_harness.py):
#   - Opens 2 Command Prompt tabs, splits the second tab into 2 panes
#   - Runs "Detach Active Pane into New Window" from the command palette
#   - Verifies a native WS_OVERLAPPEDWINDOW (TermiNousDetachedWindowClass, Snap Layouts capable) opens
#   - Verifies live keyboard input to the detached window executes a command in its ConPTY shell
#   - Verifies resizing the detached window and inspecting its system menu merge items
#   - Merges the detached pane back into the main window's active tab as a split pane (WM_SYSCOMMAND 0x0020)
#     and verifies the session is still alive in the main window
#   - Detaches an entire tab ("Detach Active Tab into New Window"), merges it back as a tab (WM_SYSCOMMAND 0x0010),
#     and verifies the session stays alive
#   - Detaches again and closes the detached window with WM_CLOSE, verifying the main window stays alive
#
#   python tests\live_detach_test.py
import ctypes
from ctypes import wintypes
import os
import tempfile
import time

from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, WM_CHAR, WM_CLOSE, WM_KEYDOWN, WM_KEYUP, pane

user32 = ctypes.windll.user32
GWL_STYLE = -16
WS_CAPTION = 0x00C00000
WS_THICKFRAME = 0x00040000
WS_MAXIMIZEBOX = 0x00010000
WM_SYSCOMMAND = 0x0112
SWP_NOMOVE = 0x0002
SWP_NOZORDER = 0x0004
MF_BYCOMMAND = 0x00000000
MF_GRAYED = 0x00000001

VK_P = 0x50
SYS_MERGE_TAB = 0x0010
SYS_MERGE_PANE = 0x0020


def find_detached_windows():
    found = []
    EnumProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def cb(hwnd, _):
        if not user32.IsWindowVisible(hwnd):
            return True
        cls = ctypes.create_unicode_buffer(128)
        user32.GetClassNameW(hwnd, cls, 128)
        if cls.value == 'TermiNousDetachedWindowClass':
            found.append(hwnd)
        return True

    user32.EnumWindows(EnumProc(cb), 0)
    return found


def window_title(hwnd):
    n = user32.GetWindowTextLengthW(hwnd)
    buf = ctypes.create_unicode_buffer(n + 2)
    user32.GetWindowTextW(hwnd, buf, n + 2)
    return buf.value


def wait_until(cond, seconds=8.0, step=0.1):
    end = time.time() + seconds
    while time.time() < end:
        v = cond()
        if v:
            return v
        time.sleep(step)
    return cond()


def post_cmd(hwnd, text):
    for ch in text:
        user32.PostMessageW(hwnd, WM_CHAR, ord(ch), 1)
    user32.PostMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 1)
    user32.PostMessageW(hwnd, WM_CHAR, 13, 1)
    user32.PostMessageW(hwnd, WM_KEYUP, VK_RETURN, 0xC0000001)


def wait_file_contains(path, needle, seconds=6.0):
    def check():
        if not os.path.isfile(path):
            return False
        data = open(path, 'rb').read().decode('utf-8', 'replace')
        return needle in data
    return wait_until(check, seconds=seconds)


def run_palette(t, query, wait=0.8):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.45)
    t.send_text(query)
    time.sleep(0.35)
    t.press(VK_RETURN, wait=wait)


def main():
    tmp = tempfile.mkdtemp(prefix='tn_live_detach_')
    f1 = os.path.join(tmp, 'detached_pane.txt')
    f2 = os.path.join(tmp, 'merged_pane.txt')
    f3 = os.path.join(tmp, 'merged_tab.txt')

    try:
        with Live(tabs=[pane('Command Prompt'), pane('Command Prompt')], start_wait=5) as t:
            # 1. Split active tab right so we have 2 panes in Tab 2.
            run_palette(t, 'Split Pane Right', wait=1.5)

            # 2. Detach active pane into a standalone top-level window.
            run_palette(t, 'Detach Active Pane into New Window', wait=1.0)
            wins = wait_until(find_detached_windows, 6.0)
            t.check(len(wins) == 1, 'detached pane window opened', repr(wins))
            if not wins:
                return 1
            dw = wins[0]

            style = user32.GetWindowLongW(dw, GWL_STYLE)
            has_snap_chrome = bool((style & WS_CAPTION) == WS_CAPTION and (style & WS_THICKFRAME) and (style & WS_MAXIMIZEBOX))
            title = window_title(dw)
            t.check(has_snap_chrome, 'detached window has WS_OVERLAPPEDWINDOW chrome for Snap Layouts', hex(style))
            t.check('Termi-nous' in title, 'detached window title includes Termi-nous', repr(title))

            # System menu exposes both Merge Tab and Merge Pane (enabled for single-pane window).
            sys_menu = user32.GetSystemMenu(dw, False)
            state_tab = user32.GetMenuState(sys_menu, SYS_MERGE_TAB, MF_BYCOMMAND)
            state_pane = user32.GetMenuState(sys_menu, SYS_MERGE_PANE, MF_BYCOMMAND)
            t.check(state_tab != 0xFFFFFFFF and state_pane != 0xFFFFFFFF and not (state_pane & MF_GRAYED),
                    'system menu has Merge Tab and enabled Merge Pane items',
                    'tab=%#x pane=%#x' % (state_tab, state_pane))

            # Resize detached window cleanly and run a command directly inside it.
            user32.SetWindowPos(dw, 0, 0, 0, 820, 520, SWP_NOMOVE | SWP_NOZORDER)
            time.sleep(0.3)
            post_cmd(dw, 'echo DETACHED_PANE_OK > "' + f1 + '"')
            t.check(wait_file_contains(f1, 'DETACHED_PANE_OK', 6.0),
                    'detached pane window executes live keyboard commands')

            # 3. Merge detached pane back into main window's active tab as a split pane via system menu.
            user32.PostMessageW(dw, WM_SYSCOMMAND, SYS_MERGE_PANE, 0)
            t.check(wait_until(lambda: not user32.IsWindow(dw), 6.0),
                    'detached pane window closed after merging back as split pane')
            time.sleep(0.6)
            t.give_back_foreground()  # Windows can put Termi-nous in front as a window of its own goes
            t.run('echo MERGED_PANE_STILL_ALIVE > "' + f2 + '"', wait=1.5)
            t.check(wait_file_contains(f2, 'MERGED_PANE_STILL_ALIVE', 6.0),
                    'merged split pane remains alive in main window')

            # 4. Detach the entire active tab into its own window, then merge it back as a tab.
            run_palette(t, 'Detach Active Tab into New Window', wait=1.0)
            wins2 = wait_until(find_detached_windows, 6.0)
            t.check(len(wins2) == 1, 'detached tab window opened', repr(wins2))
            if wins2:
                dw2 = wins2[0]
                user32.PostMessageW(dw2, WM_SYSCOMMAND, SYS_MERGE_TAB, 0)
                t.check(wait_until(lambda: not user32.IsWindow(dw2), 6.0),
                        'detached tab window closed after merging back as tab')
                time.sleep(0.6)
                t.give_back_foreground()
                t.run('echo MERGED_TAB_OK > "' + f3 + '"', wait=1.5)
                t.check(wait_file_contains(f3, 'MERGED_TAB_OK', 6.0),
                        'merged tab remains alive in main window')

            # 5. Detach active tab once more and close the detached window with WM_CLOSE; main window stays alive.
            run_palette(t, 'Detach Active Tab into New Window', wait=1.0)
            wins3 = wait_until(find_detached_windows, 6.0)
            t.check(len(wins3) == 1, 'second detached window opened for close test', repr(wins3))
            if wins3:
                dw3 = wins3[0]
                user32.PostMessageW(dw3, WM_CLOSE, 0, 0)
                t.check(wait_until(lambda: not user32.IsWindow(dw3), 6.0),
                        'detached window closed cleanly via WM_CLOSE')
                t.check(bool(user32.IsWindow(t.hwnd)),
                        'main Termi-nous window stays alive after closing detached window')

        return 1 if t.failures else 0
    finally:
        for p in (f1, f2, f3):
            if os.path.exists(p):
                os.remove(p)
        if os.path.isdir(tmp):
            try:
                os.rmdir(tmp)
            except OSError:
                pass


if __name__ == '__main__':
    raise SystemExit(main())
