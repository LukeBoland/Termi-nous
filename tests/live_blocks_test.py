# Live test of command blocks in the running program, in Windows PowerShell with Termi-nous's shell integration (see
# live_harness.py for how it is driven): how long a command took, in the pane's header and on its folded output, and
# the last command run again (Ctrl+Shift+.), copied, and its output copied. The clipboard's text is put back.
#
#   python tests\live_blocks_test.py
import ctypes
import os
import time
from ctypes import wintypes

from live_harness import CTRL, SHIFT, DEFAULT_EXE, Live, pane

VK_OEM_COMMA, VK_OEM_PERIOD, VK_1, VK_2 = 0xBC, 0xBE, 0x31, 0x32
OUT = os.path.join(os.environ['TEMP'], 'tn-live')
os.makedirs(OUT, exist_ok=True)
COUNT = os.path.join(OUT, 'blocks-count.txt')

user32 = ctypes.WinDLL('user32', use_last_error=True)
kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
user32.GetClipboardData.restype = wintypes.HANDLE
kernel32.GlobalLock.restype = ctypes.c_void_p
kernel32.GlobalLock.argtypes = [wintypes.HANDLE]
kernel32.GlobalUnlock.argtypes = [wintypes.HANDLE]
kernel32.GlobalAlloc.restype = wintypes.HANDLE
user32.SetClipboardData.argtypes = [wintypes.UINT, wintypes.HANDLE]


def clipboard():
    for _ in range(10):
        if user32.OpenClipboard(None):
            break
        time.sleep(0.1)
    else:
        return None
    try:
        h = user32.GetClipboardData(13)  # CF_UNICODETEXT
        if not h:
            return None
        p = kernel32.GlobalLock(h)
        try:
            return ctypes.wstring_at(p)
        finally:
            kernel32.GlobalUnlock(h)
    finally:
        user32.CloseClipboard()


def set_clipboard(text):
    if text is None or not user32.OpenClipboard(None):
        return
    try:
        user32.EmptyClipboard()
        data = (text + '\0').encode('utf-16-le')
        h = kernel32.GlobalAlloc(2, len(data))  # GMEM_MOVEABLE
        p = kernel32.GlobalLock(h)
        ctypes.memmove(p, data, len(data))
        kernel32.GlobalUnlock(h)
        user32.SetClipboardData(13, h)
    finally:
        user32.CloseClipboard()


def count():
    try:
        return len(open(COUNT, encoding='utf-8-sig', errors='replace').read().split())
    except OSError:
        return 0


saved_clip = clipboard()
if os.path.exists(COUNT):
    os.remove(COUNT)
failures = 0
command = "Start-Sleep -Milliseconds 2300; 1..6; 'x' | Out-File -Append -Encoding ascii '%s'" % COUNT
try:
    keys = {'copyLastOutput': 'ctrl+shift+1', 'copyLastCommand': 'ctrl+shift+2'}  # they have none by default
    with Live(tabs=[pane('Windows PowerShell')], exe=DEFAULT_EXE, start_wait=5, settings={'keybindings': keys}) as t:
        t.run('clear', wait=1.5)
        t.run(command, wait=4.0)
        t.check(count() == 1, 'the command ran', 'count %d' % count())
        t.shot('blocks-header')  # the header ends "(exit 0, 2.x s)"
        t.press(VK_OEM_COMMA, CTRL + SHIFT, 1.0)
        t.shot('blocks-folded')  # "6 lines of output folded (exit 0, 2.x s)"
        t.press(VK_OEM_COMMA, CTRL + SHIFT, 1.0)

        set_clipboard('before')
        t.press(VK_2, CTRL + SHIFT, 1.0)
        t.check(clipboard() == command, 'the last command copied', repr(clipboard()))
        t.press(VK_1, CTRL + SHIFT, 1.0)
        got = (clipboard() or '').split()
        t.check(got == ['1', '2', '3', '4', '5', '6'], "the last command's output copied", repr(clipboard()))

        t.press(VK_OEM_PERIOD, CTRL + SHIFT, 4.5)
        t.check(count() == 2, 'Ctrl+Shift+. ran it again', 'count %d' % count())
        t.shot('blocks-rerun')

        # Not while one is running: the command isn't typed into it.
        t.run('Start-Sleep 3', wait=0.5)
        t.press(VK_OEM_PERIOD, CTRL + SHIFT, 1.0)
        t.shot('blocks-refused')  # the banner saying why
        time.sleep(3.5)
        t.check(count() == 2, 'not run again while a command is running', 'count %d' % count())
        failures = t.failures
finally:
    set_clipboard(saved_clip)
raise SystemExit(1 if failures else 0)
