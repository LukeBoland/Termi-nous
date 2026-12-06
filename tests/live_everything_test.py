# Live test of the Everything Search plugin, in the running program (see live_harness.py), with Everything running:
#
#   - Up and Down in the search box move through the results;
#   - Copy path puts the file's path on the clipboard, and the window stays;
#   - Insert path types the path, as each shell takes it, into PowerShell, Command Prompt, WSL bash and Git Bash; the shell finds
#     the file there (the name has a space and a +, so it must be quoted);
#   - New session there opens a session in the folder;
#   - Open opens the folder in Explorer, and Show in folder opens its parent with the file selected (both windows
#     closed again).
#
# A folder in %TEMP%\tn-live with a made-up name, new each run, holds the files searched for. Messages are posted to
# the dialog; it comes to the front when it opens, so afterwards the window that was in front is given it back. The
# clipboard is put back afterwards. (Start Everything, when it isn't running, isn't tried: that would close the
# user's Everything.)
#
#   python tests\live_everything_test.py
import ctypes
import os
import random
import shutil
import time
from ctypes import wintypes

from live_harness import (VK_CONTROL, VK_RETURN, VK_SHIFT, VK_TAB, Live, get_clipboard, pane, set_clipboard, user32)

VK_J = 0x4A
WM_SETTEXT, WM_GETTEXT, WM_KEYDOWN, WM_CLOSE, BM_CLICK = 0x000C, 0x000D, 0x0100, 0x0010, 0x00F5
LVM_GETNEXTITEM, LVNI_SELECTED = 0x100C, 0x0002
IDOK, ID_QUERY, ID_RESULTS, ID_STATUS, ID_CD, ID_SESSION, ID_OPEN, ID_SHOW, ID_COPY = 1, 100, 101, 102, 103, 104, 105, 106, 107
VK_UP, VK_DOWN = 0x26, 0x28
TITLE = 'Find Files with Everything'

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
EnumProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

TOKEN = 'tnev%06x' % random.randrange(1 << 24)
BASE = os.path.join(os.environ['TEMP'], 'tn-live', 'every')
FOLDER = os.path.join(BASE, TOKEN)
FILE = os.path.join(FOLDER, TOKEN + ' a+b.txt')  # a space and a +: quoted in every shell
OUT = os.path.join(BASE, 'out')


def wsl_path(p, root='/mnt/'):
    drive, rest = p[0].lower(), p[2:].replace('\\', '/')
    return root + drive + rest


def wait_until(condition, seconds=6.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def set_text(hwnd, value):
    buf = ctypes.create_unicode_buffer(value)  # kept until the message is done (a temporary would be freed)
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, ctypes.cast(buf, ctypes.c_void_p).value)


def text(hwnd):
    buf = ctypes.create_unicode_buffer(1024)
    user32.SendMessageW(hwnd, WM_GETTEXT, 1024, ctypes.cast(buf, ctypes.c_void_p).value)
    return buf.value


def explorer_windows():
    """Explorer's windows: their handles and titles."""
    found = {}

    def each(h, _):
        cls = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(h, cls, 64)
        if cls.value == 'CabinetWClass' and user32.IsWindowVisible(h):
            title = ctypes.create_unicode_buffer(260)
            user32.GetWindowTextW(h, title, 260)
            found[h] = title.value
        return True

    user32.EnumWindows(EnumProc(each), 0)
    return found


def shows_folder(title):
    # Explorer's title is the folder's name, or its whole path when set to show it, with " - File Explorer" or not.
    title = title.lower()
    return title in (TOKEN, FOLDER.lower()) or title.startswith((TOKEN + ' - ', FOLDER.lower() + ' - '))


def read(name):
    path = os.path.join(OUT, name)
    if not os.path.exists(path):
        return ''
    data = open(path, 'rb').read()
    return (data.decode('utf-16', 'replace') if data[:2] in (b'\xff\xfe', b'\xfe\xff') else data.decode('utf-8', 'replace')).strip()


shutil.rmtree(BASE, ignore_errors=True)
os.makedirs(OUT)
os.makedirs(FOLDER)
for name in (TOKEN + ' a+b.txt', TOKEN + '-2.txt', TOKEN + '-3.txt'):
    open(os.path.join(FOLDER, name), 'w').write('test\n')
clipboard_before = get_clipboard()
user_window = user32.GetForegroundWindow()
failures = 1

try:
    # In the tab bar's order (by section), which Ctrl+Tab follows.
    with Live(tabs=[pane('Windows PowerShell', BASE), pane('Command Prompt', BASE), pane('Ubuntu (WSL)', BASE),
                    pane('Git Bash', BASE)],
              start_wait=8, settings={'defaultProfile': 'Command Prompt'}) as t:
        shots = []

        def give_back():
            if user32.GetForegroundWindow() != user_window and user_window:
                user32.SetForegroundWindow(user_window)
                time.sleep(0.4)

        def open_dialog(query, matches=None):
            t.press(VK_J, [VK_CONTROL, VK_SHIFT], 0.3)
            dialog = wait_until(lambda: user32.FindWindowW('#32770', TITLE))
            if not dialog:
                raise SystemExit('The Everything window did not open.')
            set_text(user32.GetDlgItem(dialog, ID_QUERY), query)
            status = user32.GetDlgItem(dialog, ID_STATUS)
            wait_until(lambda: 'match' in text(status) or 'Nothing' in text(status), 5.0)
            if matches is not None:
                wait_until(lambda: text(status).startswith('%d match' % matches), 4.0)
            return dialog

        def click(dialog, button):
            user32.PostMessageW(user32.GetDlgItem(dialog, button), BM_CLICK, 0, 0)
            time.sleep(0.8)

        def closed():
            return wait_until(lambda: not user32.FindWindowW('#32770', TITLE), 3.0)

        # --- Up and Down from the search box, and Copy path ---
        dialog = open_dialog(TOKEN, 4)  # the folder and its three files
        status = text(user32.GetDlgItem(dialog, ID_STATUS))
        t.check(status.startswith('4 match'), 'Everything finds the folder and its three files', status)
        query, results = user32.GetDlgItem(dialog, ID_QUERY), user32.GetDlgItem(dialog, ID_RESULTS)

        def selected():
            return user32.SendMessageW(results, LVM_GETNEXTITEM, -1, LVNI_SELECTED)

        rows = [selected()]
        for vk in (VK_DOWN, VK_DOWN, VK_UP):
            user32.PostMessageW(query, WM_KEYDOWN, vk, 0)
            time.sleep(0.3)
            rows.append(selected())
        t.check(rows == [0, 1, 2, 1], 'Down, Down and Up in the search box move through the results', str(rows))

        set_text(query, TOKEN + ' a+b')
        wait_until(lambda: text(user32.GetDlgItem(dialog, ID_STATUS)).startswith('1 match'), 4.0)
        click(dialog, ID_COPY)
        t.check(get_clipboard() == FILE, 'Copy path puts the path on the clipboard', ascii(get_clipboard()))
        t.check(user32.FindWindowW('#32770', TITLE) == dialog and
                text(user32.GetDlgItem(dialog, ID_STATUS)).startswith('Copied'), 'and the window stays, saying so')
        user32.PostMessageW(dialog, WM_CLOSE, 0, 0)
        closed()
        give_back()

        # --- Insert path, into each shell ---
        def insert_into(before, after):
            t.send_text(before)
            dialog = open_dialog(TOKEN + ' a+b', 1)
            click(dialog, IDOK)
            ok = closed()
            give_back()
            t.run(after, wait=2.5)
            shots.append(1)
            t.shot('everything-insert-%d' % len(shots))
            return ok

        ok = insert_into('Test-Path -LiteralPath ', '> "%s"' % os.path.join(OUT, 'ps.txt'))
        t.check(ok and read('ps.txt') == 'True', 'Insert path in PowerShell: the shell finds the file', read('ps.txt'))

        t.press(VK_TAB, [VK_CONTROL], 1.2)
        target = os.path.join(OUT, 'cmd.txt')
        ok = insert_into('if exist ', '(echo yes> "%s") else (echo no> "%s")' % (target, target))
        t.check(ok and read('cmd.txt') == 'yes', 'Insert path in Command Prompt: the shell finds the file',
                read('cmd.txt') or 'nothing written')

        t.press(VK_TAB, [VK_CONTROL], 1.2)
        target = wsl_path(os.path.join(OUT, 'wsl.txt'))
        ok = insert_into('test -e ', "&& echo yes > '%s' || echo no > '%s'" % (target, target))
        t.check(ok and read('wsl.txt') == 'yes', 'Insert path in WSL bash (as /mnt/c/...): the shell finds the file',
                read('wsl.txt') or 'nothing written')

        t.press(VK_TAB, [VK_CONTROL], 1.2)
        target = wsl_path(os.path.join(OUT, 'bash.txt'), '/')
        ok = insert_into('test -e ', "&& echo yes > '%s' || echo no > '%s'" % (target, target))
        t.check(ok and read('bash.txt') == 'yes', 'Insert path in Git Bash (as /c/...): the shell finds the file',
                read('bash.txt') or 'nothing written')

        # --- New session there (of the default profile, Command Prompt for the test) ---
        dialog = open_dialog('folder:' + TOKEN, 1)
        click(dialog, ID_SESSION)
        closed()
        give_back()
        time.sleep(2.5)  # the new session's shell starts
        t.run('cd > "%s"' % os.path.join(OUT, 'where.txt'), wait=2.0)
        t.check(read('where.txt').lower() == FOLDER.lower(), 'New session there opens a session in the folder',
                read('where.txt') or 'nothing written')

        # --- Open, and Show in folder: Explorer's windows ---
        before = explorer_windows()
        dialog = open_dialog('folder:' + TOKEN, 1)
        click(dialog, ID_OPEN)
        closed()
        opened = wait_until(lambda: {h: n for h, n in explorer_windows().items() if h not in before and shows_folder(n)}, 6.0)
        t.check(bool(opened), 'Open opens the folder in Explorer', ascii(list(explorer_windows().values())))
        for h in opened or {}:
            user32.PostMessageW(h, WM_CLOSE, 0, 0)
        time.sleep(1.0)
        give_back()

        before = explorer_windows()
        dialog = open_dialog(TOKEN + '-2', 1)
        click(dialog, ID_SHOW)
        closed()
        shown = wait_until(lambda: {h: n for h, n in explorer_windows().items() if h not in before and shows_folder(n)}, 6.0)
        t.check(bool(shown), 'Show in folder opens the folder the file is in', ascii(list(explorer_windows().values())))
        for h in shown or {}:
            user32.PostMessageW(h, WM_CLOSE, 0, 0)
        time.sleep(1.0)
        give_back()
        failures = t.failures
finally:
    restored = set_clipboard(clipboard_before)
    print('clipboard %s' % ('put back' if restored and get_clipboard() == clipboard_before else 'NOT put back'), flush=True)
raise SystemExit(1 if failures else 0)
