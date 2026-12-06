# Live test of starting Termi-nous at sign-in, in the running program (see live_harness.py for how it is driven):
#
#   dialog   the General page's "Start Termi-nous when I sign in to Windows" box: showing what Windows' Run key holds,
#            and turning it on and off with Save, the Run value written and removed.
#   atlogin  started as Windows starts it at sign-in (--at-login): it doesn't come down or take the focus (a pinned
#            bar shows on its own; with auto-hide nothing shows), and the hotkey's message brings the terminal down.
#
# The Run value as it was before (and Task Manager's switch for it) is put back afterwards, as are settings.json and
# workspace.json. Keys aren't typed: the box is ticked and Save pressed by messages. Screenshots in %TEMP%\tn-live\.
#
#   python tests\live_autostart_test.py [dialog] [atlogin]     (both if none are named)
import argparse
import ctypes
import os
import time
import winreg
from ctypes import wintypes

from live_harness import DEFAULT_EXE, Live, user32

parser = argparse.ArgumentParser()
parser.add_argument('phases', nargs='*', choices=['dialog', 'atlogin'])
parser.add_argument('--exe', default=DEFAULT_EXE)
parser.add_argument('--monitor', default=r'\\.\DISPLAY1')
args = parser.parse_args()
args.phases = args.phases or ['dialog', 'atlogin']

RUN = r'Software\Microsoft\Windows\CurrentVersion\Run'
APPROVED = r'Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run'
NAME = 'Termi-nous'
WM_COMMAND, WM_HOTKEY, BM_GETCHECK, BM_SETCHECK = 0x0111, 0x0312, 0x00F0, 0x00F1
IDOK, HOTKEY_TOGGLE, HOTKEY_SETTINGS = 1, 1, 2
BOX_TEXT = 'Start Termi-nous when I sign in to Windows'
failures = 0

user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
user32.FindWindowW.restype = wintypes.HWND
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.SetForegroundWindow.argtypes = [wintypes.HWND]
EnumProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.EnumChildWindows.argtypes = [wintypes.HWND, EnumProc, wintypes.LPARAM]


def read_value(key, name):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key) as k:
            return winreg.QueryValueEx(k, name)
    except OSError:
        return None


def put_value(key, name, saved):
    if saved is None:
        try:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key, 0, winreg.KEY_SET_VALUE) as k:
                winreg.DeleteValue(k, name)
        except OSError:
            pass
    else:
        with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER, key, 0, winreg.KEY_SET_VALUE) as k:
            winreg.SetValueEx(k, name, 0, saved[1], saved[0])


def window_text(hwnd):
    buf = ctypes.create_unicode_buffer(256)
    user32.GetWindowTextW(hwnd, buf, 256)
    return buf.value


def find_child(parent, text):
    found = []

    def each(hwnd, _):
        if window_text(hwnd).replace('&', '') == text:
            found.append(hwnd)
        return True

    user32.EnumChildWindows(parent, EnumProc(each), 0)
    return found[0] if found else None


def wait_until(condition, seconds=5.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def open_settings(t):
    user32.PostMessageW(t.hwnd, WM_HOTKEY, HOTKEY_SETTINGS, 0)
    dialog = wait_until(lambda: user32.FindWindowW('#32770', 'Termi-nous Settings'))
    box = dialog and wait_until(lambda: find_child(dialog, BOX_TEXT))
    return dialog, box


def save(dialog):
    user32.PostMessageW(dialog, WM_COMMAND, IDOK, 0)
    return wait_until(lambda: not user32.FindWindowW('#32770', 'Termi-nous Settings'))


def phase_dialog(command):
    global failures
    with Live(exe=args.exe, monitor=args.monitor, start_wait=4) as t:
        before = user32.GetForegroundWindow()
        try:
            put_value(RUN, NAME, None)
            dialog, box = open_settings(t)
            t.check(bool(box), 'the settings dialog has the start-at-sign-in box')
            if box:
                t.check(user32.SendMessageW(box, BM_GETCHECK, 0, 0) == 0, 'not ticked while the Run value is absent')
                t.shot('autostart-dialog-off', whole_monitor=True)
                user32.SendMessageW(box, BM_SETCHECK, 1, 0)
                t.check(save(dialog), 'the dialog closed on Save')
                value = read_value(RUN, NAME)
                t.check(value is not None and value[0] == command, 'Save wrote the Run value', repr(value))

                dialog, box = open_settings(t)
                t.check(bool(box) and user32.SendMessageW(box, BM_GETCHECK, 0, 0) == 1, 'ticked when opened again')
                t.shot('autostart-dialog-on', whole_monitor=True)
                # Turned off in Task Manager: the box shows it off; ticking it again turns it back on there.
                user32.PostMessageW(dialog, WM_COMMAND, 2, 0)  # IDCANCEL
                wait_until(lambda: not user32.FindWindowW('#32770', 'Termi-nous Settings'))
                put_value(APPROVED, NAME, (b'\x03' + bytes(11), winreg.REG_BINARY))
                dialog, box = open_settings(t)
                t.check(bool(box) and user32.SendMessageW(box, BM_GETCHECK, 0, 0) == 0,
                        'not ticked when Task Manager has turned it off')
                user32.SendMessageW(box, BM_SETCHECK, 1, 0)
                save(dialog)
                t.check(read_value(APPROVED, NAME) is None and read_value(RUN, NAME) is not None,
                        "ticking it again turned it on in Task Manager's record too")

                dialog, box = open_settings(t)
                user32.SendMessageW(box, BM_SETCHECK, 0, 0)
                save(dialog)
                t.check(read_value(RUN, NAME) is None, 'unticking it and saving removed the Run value')
        finally:
            if before:
                user32.SetForegroundWindow(before)  # the dialog came to the front
    failures += t.failures


def phase_atlogin():
    global failures
    for auto_hide in (False, True):
        with Live(exe=args.exe, monitor=args.monitor, start_wait=4, args=['--at-login'],
                  settings={'tabBarAutoHide': auto_hide}) as t:
            before = user32.GetForegroundWindow()
            what = 'auto-hide' if auto_hide else 'pinned bar'
            bar = t.bar()
            t.shot('autostart-atlogin-%s' % ('autohide' if auto_hide else 'pinned'), whole_monitor=True)
            t.check(not user32.IsWindowVisible(t.hwnd), '%s: the terminal stays up at sign-in' % what)
            t.check(bool(user32.IsWindowVisible(bar)) != auto_hide,
                    '%s: the bar %s' % (what, 'stays hidden' if auto_hide else 'shows'))
            fg = user32.GetForegroundWindow()
            t.check(fg not in (t.hwnd, bar), '%s: it took no focus' % what)
            try:
                user32.PostMessageW(t.hwnd, WM_HOTKEY, HOTKEY_TOGGLE, 0)
                t.check(bool(wait_until(lambda: user32.IsWindowVisible(t.hwnd))), '%s: the hotkey brings it down' % what)
                time.sleep(1.0)
                t.shot('autostart-atlogin-%s-shown' % ('autohide' if auto_hide else 'pinned'), whole_monitor=True)
            finally:
                if before:
                    user32.SetForegroundWindow(before)
        failures += t.failures


exe = os.path.abspath(args.exe)
saved_run, saved_approved = read_value(RUN, NAME), read_value(APPROVED, NAME)
try:
    if 'dialog' in args.phases:
        phase_dialog('"%s" --at-login' % exe)
    if 'atlogin' in args.phases:
        phase_atlogin()
finally:
    put_value(RUN, NAME, saved_run)
    put_value(APPROVED, NAME, saved_approved)
print('all phases: %d failed' % failures)
raise SystemExit(1 if failures else 0)
