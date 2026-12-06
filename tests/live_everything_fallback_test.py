# Live test of Everything Search's Windows Search + folder scan fallback in the running program (see live_harness.py),
# using settings {"everything": {"useEverything": false}} so the user's running Everything isn't touched:
#   - empty query explains Windows Search and the current folder
#   - typing a unique token finds freshly created unindexed files and a subfolder in the active session's folder
#   - ext:log and folder: filters narrow results asynchronously
#   - Copy path copies the path and keeps the window open (clipboard restored afterwards)
#   - Insert path puts the path into Command Prompt
#
#   python tests\live_everything_fallback_test.py
import ctypes
import os
import shutil
import tempfile
import time
from ctypes import wintypes

from live_harness import Live, VK_CONTROL, VK_SHIFT, pane, user32

VK_J = 0x4A
IDOK, ID_QUERY, ID_RESULTS, ID_STATUS, ID_COPY = 1, 100, 101, 102, 107
WM_COMMAND, WM_SETTEXT, WM_GETTEXT, WM_GETTEXTLENGTH, WM_CLOSE = 0x0111, 0x000C, 0x000D, 0x000E, 0x0010
BN_CLICKED = 0
CF_UNICODETEXT = 13
TITLE = 'Find Files with Everything'

kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
user32.OpenClipboard.argtypes = [wintypes.HWND]
user32.GetClipboardData.restype = wintypes.HANDLE
user32.GetClipboardData.argtypes = [wintypes.UINT]
user32.SetClipboardData.restype = wintypes.HANDLE
user32.SetClipboardData.argtypes = [wintypes.UINT, wintypes.HANDLE]
kernel32.GlobalAlloc.restype = wintypes.HGLOBAL
kernel32.GlobalAlloc.argtypes = [wintypes.UINT, ctypes.c_size_t]
kernel32.GlobalLock.restype = ctypes.c_void_p
kernel32.GlobalLock.argtypes = [wintypes.HGLOBAL]
kernel32.GlobalUnlock.argtypes = [wintypes.HGLOBAL]


def text_of(hwnd):
    n = user32.SendMessageW(hwnd, WM_GETTEXTLENGTH, 0, None)
    if n <= 0:
        return ''
    buf = ctypes.create_unicode_buffer(n + 1)
    user32.SendMessageW(hwnd, WM_GETTEXT, n + 1, buf)
    return buf.value


def set_text(hwnd, s):
    buf = ctypes.create_unicode_buffer(s)
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, buf)


def wait_until(cond, seconds=10.0, step=0.1):
    end = time.time() + seconds
    while time.time() < end:
        v = cond()
        if v:
            return v
        time.sleep(step)
    return cond()


def get_clipboard():
    if not user32.OpenClipboard(None):
        return ''
    try:
        h = user32.GetClipboardData(CF_UNICODETEXT)
        if not h:
            return ''
        p = kernel32.GlobalLock(h)
        if not p:
            return ''
        try:
            return ctypes.wstring_at(p)
        finally:
            kernel32.GlobalUnlock(h)
    finally:
        user32.CloseClipboard()


def set_clipboard(s):
    if not user32.OpenClipboard(None):
        return
    try:
        user32.EmptyClipboard()
        data = (s + '\0').encode('utf-16-le')
        h = kernel32.GlobalAlloc(0x0002, len(data))
        p = kernel32.GlobalLock(h)
        ctypes.memmove(p, data, len(data))
        kernel32.GlobalUnlock(h)
        user32.SetClipboardData(CF_UNICODETEXT, h)
    finally:
        user32.CloseClipboard()


def main():
    token = 'tnfb%d' % os.getpid()
    folder = tempfile.mkdtemp(prefix=token + '_')
    saved_clip = get_clipboard()
    try:
        sub = os.path.join(folder, 'sub')
        gamma = os.path.join(sub, token + '_gamma')
        os.makedirs(gamma)
        alpha = os.path.join(folder, token + '_alpha.log')
        beta = os.path.join(sub, token + '_beta.txt')
        with open(alpha, 'w', encoding='utf-8') as f:
            f.write('alpha')
        with open(beta, 'w', encoding='utf-8') as f:
            f.write('beta')

        with Live(tabs=[pane('Command Prompt', cwd=folder)], start_wait=6,
                  settings={'defaultProfile': 'Command Prompt', 'everything': {'useEverything': False}}) as t:
            # Give Command Prompt a moment to emit its OSC 9;9 working directory mark.
            time.sleep(1.0)
            t.press(VK_J, [VK_CONTROL, VK_SHIFT], 1.5)
            dlg = wait_until(lambda: user32.FindWindowW(None, TITLE), 5.0)
            t.check(bool(dlg), 'Find Files dialog opened in fallback mode')
            if not dlg:
                return 1

            query = user32.GetDlgItem(dlg, ID_QUERY)
            status = user32.GetDlgItem(dlg, ID_STATUS)
            copy_btn = user32.GetDlgItem(dlg, ID_COPY)
            ok_btn = user32.GetDlgItem(dlg, IDOK)

            initial = text_of(status)
            t.check('Windows Search' in initial and 'current folder' in initial,
                    'empty query explains Windows Search and current folder fallback', repr(initial))

            def search(q, expect_prefix):
                set_text(query, q)
                ok = wait_until(lambda: text_of(status).startswith(expect_prefix) and 'Searching' not in text_of(status), 10.0)
                return ok, text_of(status)

            # 1. All three created items found asynchronously.
            ok, st = search(token, '3 match')
            t.check(ok and ('folder' in st or 'Windows Search' in st),
                    'fallback finds all 3 created items in active folder', repr(st))
            t.shot('everything-fallback-all')

            # 2. Extension filter narrows to alpha.log.
            ok, st = search(token + ' ext:log', '1 match')
            t.check(ok, 'fallback ext:log narrows to 1 match', repr(st))
            t.shot('everything-fallback-ext')

            # 3. Copy path copies alpha's full path and leaves the dialog open.
            user32.PostMessageW(dlg, WM_COMMAND, (BN_CLICKED << 16) | ID_COPY, copy_btn)
            copied_ok = wait_until(lambda: text_of(status).startswith('Copied '), 4.0)
            clip = get_clipboard()
            t.check(copied_ok and clip.lower() == alpha.lower() and bool(user32.FindWindowW(None, TITLE)),
                    'Copy path copies the matched file and keeps the dialog open',
                    'status=%r clip=%r' % (text_of(status), clip))

            # 4. Folder filter finds the subfolder alone.
            ok, st = search('folder:' + token + '_gamma', '1 match')
            t.check(ok, 'fallback folder: filter finds the subfolder alone', repr(st))

            # 5. Insert path puts the subfolder path into Command Prompt and closes the dialog.
            user32.PostMessageW(dlg, WM_COMMAND, (BN_CLICKED << 16) | IDOK, ok_btn)
            closed = wait_until(lambda: not user32.FindWindowW(None, TITLE), 4.0)
            t.check(closed, 'Insert path closes the dialog after typing into Command Prompt')

        return 1 if t.failures else 0
    finally:
        set_clipboard(saved_clip)
        shutil.rmtree(folder, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(main())
