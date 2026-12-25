# Live test of the Password Managers plugin with Windows Credential Manager, in the running program (see
# live_harness.py), with a made-up credential (cmdkey, deleted afterwards; nothing real is typed):
#
#   - Password and Enter answers a prompt (`set /p`), the password reaching it whole;
#   - Type user name types the user name;
#   - while typing goes to all the panes of the tab (broadcast), it refuses, saying why, and the window stays;
#   - in a session whose profile keeps a command history, the password doesn't enter it: the history's second row,
#     clicked, runs the command before `set /p` (with the password in it, it would be `set /p` itself).
#
# Messages are posted to the plugin's window; typing a password brings Termi-nous to the front, so afterwards the
# window that was in front is given it back.
#
#   python tests\live_vault_test.py
import ctypes
import os
import shutil
import subprocess
import time
from ctypes import wintypes

from live_harness import VK_CONTROL, VK_RETURN, VK_SHIFT, VK_TAB, Live, pane, user32

VK_B, VK_U, VK_Y = 0x42, 0x55, 0x59
WM_SETTEXT, WM_GETTEXT, WM_CLOSE, BM_CLICK = 0x000C, 0x000D, 0x0010, 0x00F5
WM_LBUTTONDOWN, WM_LBUTTONUP, MK_LBUTTON = 0x0201, 0x0202, 0x0001
LVM_GETITEMCOUNT, LVM_GETNEXTITEM, LVNI_SELECTED = 0x1004, 0x100C, 0x0002
IDOK, ID_QUERY, ID_LIST, ID_STATUS, ID_ENTER, ID_USER = 1, 100, 101, 102, 103, 104
TITLE = 'Type a Password'
TARGET, USER, SECRET = 'TN-live-test', 'tn-tester', 'tn-Fake-Secret-123'
OUT = os.path.join(os.environ['TEMP'], 'tn-live', 'vault')

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]


def set_text(hwnd, value):
    buf = ctypes.create_unicode_buffer(value)
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, ctypes.cast(buf, ctypes.c_void_p).value)


def text(hwnd):
    buf = ctypes.create_unicode_buffer(1024)
    user32.SendMessageW(hwnd, WM_GETTEXT, 1024, ctypes.cast(buf, ctypes.c_void_p).value)
    return buf.value


def wait_until(condition, seconds=6.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def read(name):
    path = os.path.join(OUT, name)
    return open(path, 'rb').read().decode('utf-8', 'replace').strip() if os.path.exists(path) else ''


def history_settings(user):
    profiles = [p for p in user.get('profiles', []) if p.get('name') != 'History Prompt']
    profiles.append({'name': 'History Prompt', 'commandline': 'cmd.exe', 'commandHistory': True})
    return {'profiles': profiles}


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
subprocess.run(['cmdkey', '/generic:' + TARGET, '/user:' + USER, '/pass:' + SECRET], capture_output=True, check=True)
user_window = user32.GetForegroundWindow()
failures = 1
try:
    with Live(tabs=[pane('Command Prompt', OUT), pane('History Prompt', OUT)], start_wait=6,
              settings=history_settings) as t:
        def give_back():
            time.sleep(0.4)
            if user_window and user32.GetForegroundWindow() != user_window:
                user32.SetForegroundWindow(user_window)
                time.sleep(0.4)

        def open_window():
            t.press(VK_U, [VK_CONTROL, VK_SHIFT], 0.3)
            window = wait_until(lambda: user32.FindWindowW('#32770', TITLE))
            if not window:
                raise SystemExit('The password window did not open.')
            set_text(user32.GetDlgItem(window, ID_QUERY), TARGET)
            items = user32.GetDlgItem(window, ID_LIST)
            wait_until(lambda: user32.SendMessageW(items, LVM_GETITEMCOUNT, 0, 0) == 1 and
                       user32.SendMessageW(items, LVM_GETNEXTITEM, -1, LVNI_SELECTED) == 0, 8.0)
            return window

        def use(button):
            window = open_window()
            user32.PostMessageW(user32.GetDlgItem(window, button), BM_CLICK, 0, 0)
            closed = wait_until(lambda: not user32.FindWindowW('#32770', TITLE), 4.0)
            give_back()
            return closed

        # Password and Enter, answering set /p.
        t.run('set /p X=', wait=0.8)
        t.check(use(ID_ENTER), 'Password and Enter: the window closes')
        time.sleep(0.8)
        t.run('>"%s" echo %%X%%' % os.path.join(OUT, 'pw.txt'), wait=1.2)
        t.check(wait_until(lambda: read('pw.txt'), 8.0) == SECRET, 'and the prompt got the password, whole')

        # Type user name.
        t.send_text('>"%s" echo ' % os.path.join(OUT, 'user.txt'))
        time.sleep(1.0)  # taken before Ctrl+Shift go down: a space with Ctrl held is dropped
        t.check(use(ID_USER), 'Type user name: the window closes')
        t.press(VK_RETURN, wait=1.2)
        t.check(wait_until(lambda: read('user.txt'), 8.0) == USER, 'and the user name was typed',
                read('user.txt') or 'nothing written')
        t.shot('vault-user-name')

        # Broadcast: refused.
        t.press(VK_B, [VK_CONTROL, VK_SHIFT], 0.6)
        window = open_window()
        user32.PostMessageW(user32.GetDlgItem(window, IDOK), BM_CLICK, 0, 0)
        time.sleep(1.0)
        status = text(user32.GetDlgItem(window, ID_STATUS))
        t.check(user32.FindWindowW('#32770', TITLE) == window and 'all the panes' in status,
                'while typing goes to all panes, it refuses and says why', status)
        user32.PostMessageW(window, WM_CLOSE, 0, 0)
        wait_until(lambda: not user32.FindWindowW('#32770', TITLE), 3.0)
        give_back()
        t.press(VK_B, [VK_CONTROL, VK_SHIFT], 0.6)

        # The command history kept out of it.
        t.press(VK_TAB, [VK_CONTROL], 1.5)
        mark = os.path.join(OUT, 'hist.txt')
        t.run('echo before>"%s"' % mark, wait=1.0)
        t.run('set /p Y=', wait=0.8)
        t.check(use(ID_ENTER), 'Password and Enter in a session that keeps a history')
        time.sleep(0.8)
        os.remove(mark)
        t.press(VK_Y, [VK_CONTROL, VK_SHIFT], 0.8)
        scale = user32.GetDpiForWindow(t.hwnd) / 96.0
        r = wintypes.RECT()
        user32.GetClientRect(t.hwnd, ctypes.byref(r))
        lparam = (int((48 + 42 + 1 * 28 + 14) * scale) << 16) | int(r.right / 2)  # the second row
        user32.PostMessageW(t.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lparam)
        user32.PostMessageW(t.hwnd, WM_LBUTTONUP, 0, lparam)
        time.sleep(1.5)
        t.check(read('hist.txt') == 'before', 'the password is not in the command history (its second row is the command '
                'before set /p)', read('hist.txt') or 'that row was not it')
        t.press(VK_RETURN, wait=0.5)  # in case set /p is waiting after all
        t.shot('vault-done')
        failures = t.failures
finally:
    subprocess.run(['cmdkey', '/delete:' + TARGET], capture_output=True)
    print('test credential deleted', flush=True)
raise SystemExit(1 if failures else 0)
