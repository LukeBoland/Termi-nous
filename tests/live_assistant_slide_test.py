# Live test of the AI Assistant's panel after the terminal slides away and back, in the running program (see
# live_harness.py): with the panel open, the terminal hidden and shown again by the hotkey and by the tray icon, with
# the tab bar pinned and auto-hiding. The panel must be drawn whole afterwards (its background, buttons and status
# line), with nothing of what was behind the window showing through: its side of the window is compared with a
# screenshot taken before, and the keyboard must be back in its box. No model is needed; the panel only has to be
# open.
#
# The hotkey is pressed with the real keyboard (Ctrl+Alt+`), so the test doesn't start while the PC is in use. Showing
# the terminal brings it to the front; the window that was in front is given it back at the end.
#
#   python tests\live_assistant_slide_test.py
import subprocess
import sys
import time

import ctypes

from live_harness import KEYEVENTF_KEYUP, VK_CONTROL, VK_MENU, VK_SHIFT, Live, _key, _send, pane, user32

VK_X, VK_OEM_3 = 0x58, 0xC0  # X, and ` (the global hotkey is Ctrl+Alt+`)


class LASTINPUTINFO(ctypes.Structure):
    _fields_ = [('cbSize', ctypes.c_uint), ('dwTime', ctypes.c_uint)]


def idle_seconds():
    info = LASTINPUTINFO(ctypes.sizeof(LASTINPUTINFO), 0)
    user32.GetLastInputInfo(ctypes.byref(info))
    return (ctypes.windll.kernel32.GetTickCount() - info.dwTime) / 1000.0


def press_hotkey():
    """The global hotkey pressed for real: a posted one can't bring Termi-nous to the front, as a real one does."""
    mods = [VK_CONTROL, VK_MENU]
    _send([_key(m) for m in mods] + [_key(VK_OEM_3), _key(VK_OEM_3, 0, KEYEVENTF_KEYUP)] +
          [_key(m, 0, KEYEVENTF_KEYUP) for m in reversed(mods)])
WM_HOTKEY, WM_APP_TRAY, WM_LBUTTONUP = 0x0312, 0x8000 + 3, 0x0202
HOTKEY_TOGGLE = 1


def wait_until(condition, seconds=6.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.1)
    return condition()


def right_side(shot):
    """The right 40% of the window, where the panel is, below the panes' headers."""
    w, h, data = shot
    left = int(w * 0.6)
    return [data[(y * w + left) * 4:(y * w + w) * 4] for y in range(40, h - 4)]


def differing(a, b):
    rows = sum(1 for ra, rb in zip(a, b) if ra != rb)
    return rows / max(1, len(a))


class GUITHREADINFO(ctypes.Structure):
    _fields_ = [('cbSize', ctypes.c_uint), ('flags', ctypes.c_uint), ('hwndActive', ctypes.c_void_p),
                ('hwndFocus', ctypes.c_void_p), ('hwndCapture', ctypes.c_void_p), ('hwndMenuOwner', ctypes.c_void_p),
                ('hwndMoveSize', ctypes.c_void_p), ('hwndCaret', ctypes.c_void_p), ('rc', ctypes.c_long * 4)]


EnumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)


def focus_of(hwnd):
    info = GUITHREADINFO()
    info.cbSize = ctypes.sizeof(info)
    user32.GetGUIThreadInfo(user32.GetWindowThreadProcessId(hwnd, None), ctypes.byref(info))
    return info.hwndFocus or 0


def assistant_box(hwnd):
    """The box a question is typed in: the last visible edit box among the window's children (the panel's)."""
    found = []

    def each(h, _):
        name = ctypes.create_unicode_buffer(64)
        ctypes.windll.user32.GetClassNameW(ctypes.c_void_p(h), name, 64)
        if ctypes.windll.user32.IsWindowVisible(ctypes.c_void_p(h)) and name.value.lower().startswith(('edit', 'richedit')):
            found.append(h)
        return True

    ctypes.windll.user32.EnumChildWindows(ctypes.c_void_p(hwnd), EnumProc(each), None)  # (no argtypes there)
    return found[-1] if found else 0


def run(auto_hide):
    what = 'auto-hiding bar' if auto_hide else 'pinned bar'
    tag = 'auto' if auto_hide else 'pinned'
    user_window = user32.GetForegroundWindow()
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'tabBarAutoHide': auto_hide}) as t:
        try:
            t.press(VK_X, [VK_CONTROL, VK_SHIFT], 2.0)  # the panel opened
            press_hotkey()  # the terminal in use, as the user would have it
            wait_until(lambda: user32.GetForegroundWindow() == t.hwnd, 3.0)
            time.sleep(1.2)
            box = assistant_box(t.hwnd)
            if box:
                user32.SetFocus(ctypes.c_void_p(box))  # typing a question (the test's thread is attached to Termi-nous's)
                time.sleep(0.4)
            t.check(box and focus_of(t.hwnd) == box, '%s: the AI Assistant open, typing in its box' % what)
            before = t.screenshot()
            t.shot('slide-%s-0-open' % tag)

            for how in ('hotkey', 'tray'):
                def toggle():
                    if how == 'hotkey':
                        press_hotkey()
                    else:
                        user32.PostMessageW(t.hwnd, WM_APP_TRAY, 0, WM_LBUTTONUP)

                toggle()
                hidden = wait_until(lambda: not user32.IsWindowVisible(t.hwnd), 3.0)
                t.check(hidden, '%s, %s: the terminal slides away' % (what, how))
                time.sleep(0.8)
                toggle()
                shown = wait_until(lambda: user32.IsWindowVisible(t.hwnd), 3.0)
                time.sleep(1.5)  # the slide finished
                after = t.screenshot()
                t.shot('slide-%s-%s' % (tag, how))
                share = differing(right_side(before), right_side(after))
                t.check(shown and share < 0.02, '%s, %s: back, the panel drawn as it was' % (what, how),
                        '%.0f%% of its rows differ' % (share * 100))
                t.check(focus_of(t.hwnd) == box, '%s, %s: and the keyboard back in its box' % (what, how))
        finally:
            if user_window:
                user32.SetForegroundWindow(user_window)
        return t.failures


if __name__ == '__main__':
    if sys.argv[1:] == ['--auto']:  # (the first run's own keys would look like the PC in use)
        raise SystemExit(1 if run(True) != 0 else 0)
    if idle_seconds() < 3:
        raise SystemExit('The PC is being used: not starting (the hotkey is pressed with the real keyboard).')
    failures = run(False)
    failures = 1 if failures is None else failures
    failures += subprocess.call([sys.executable, __file__, '--auto'])  # another process, as Live needs
    raise SystemExit(1 if failures else 0)
