# Live test of clicking in the lists drawn over the terminal, other than the palette, in the running program (see
# live_harness.py): the session launcher, clipboard history and command history. A click on a row chooses it, as Enter
# does; and in a list first scrolled down with the arrow keys, the row clicked is the one drawn there (the rows follow
# the scroll), not the one that was there before.
#
# Twelve Command Prompt tabs, each in its own folder, tell which tab is in front (`cd` written to a file). In the first,
# twelve commands each write their own word to a file, telling which one ran; each is also copied (Copy the Last
# Command, given keys for the test), filling the clipboard history; that tab's profile keeps a command history. Clicks are posted to the window, in its pixels.
# The clipboard is put back afterwards.
#
#   python tests\live_lists_click_test.py
import ctypes
import os
import shutil
import time
from ctypes import wintypes

from live_harness import VK_CONTROL, VK_DOWN, VK_ESCAPE, VK_MENU, VK_RETURN, VK_SHIFT, Live, pane, user32

VK_H, VK_K, VK_T, VK_Y = 0x48, 0x4B, 0x54, 0x59
WM_LBUTTONDOWN, WM_LBUTTONUP, MK_LBUTTON = 0x0201, 0x0202, 0x0001
CF_UNICODETEXT = 13
OUT = os.path.join(os.environ['TEMP'], 'tn-live', 'lists')
WORDS = ['w%02d' % i for i in range(1, 13)]

kernel32 = ctypes.windll.kernel32
user32.GetDpiForWindow.argtypes = [wintypes.HWND]
user32.GetClipboardData.restype = ctypes.c_void_p
user32.SetClipboardData.argtypes = [wintypes.UINT, ctypes.c_void_p]
kernel32.GlobalLock.argtypes = [ctypes.c_void_p]
kernel32.GlobalLock.restype = ctypes.c_void_p
kernel32.GlobalUnlock.argtypes = [ctypes.c_void_p]
kernel32.GlobalAlloc.restype = ctypes.c_void_p


def get_clipboard():
    if not user32.OpenClipboard(None):
        return None
    try:
        handle = user32.GetClipboardData(CF_UNICODETEXT)
        if not handle:
            return None
        ptr = kernel32.GlobalLock(handle)
        try:
            return ctypes.wstring_at(ptr)
        finally:
            kernel32.GlobalUnlock(handle)
    finally:
        user32.CloseClipboard()


def set_clipboard(text):
    for _ in range(10):
        if user32.OpenClipboard(None):
            break
        time.sleep(0.1)
    else:
        return False
    try:
        user32.EmptyClipboard()
        if text is None:
            return True
        data = ctypes.create_unicode_buffer(text)
        handle = kernel32.GlobalAlloc(0x0002, ctypes.sizeof(data))  # GMEM_MOVEABLE
        ptr = kernel32.GlobalLock(handle)
        ctypes.memmove(ptr, data, ctypes.sizeof(data))
        kernel32.GlobalUnlock(handle)
        return bool(user32.SetClipboardData(CF_UNICODETEXT, handle))
    finally:
        user32.CloseClipboard()


def read(path):
    if not os.path.exists(path):
        return ''
    return open(path, 'rb').read().decode('utf-8', 'replace').strip()


shutil.rmtree(OUT, ignore_errors=True)
folders = [os.path.join(OUT, 'd%02d' % i) for i in range(1, 13)]
for f in folders:
    os.makedirs(f)
WHERE, RAN = os.path.join(OUT, 'where.txt'), os.path.join(OUT, 'ran.txt')
clipboard_before = get_clipboard()

try:
    def settings(user):
        # Command history is kept for profiles that ask for it (for shells without their own): a Command Prompt that
        # does, for the first tab.
        profiles = [p for p in user.get('profiles', []) if p.get('name') != 'History Prompt']
        profiles.append({'name': 'History Prompt', 'commandline': 'cmd.exe', 'commandHistory': True})
        return {'clipboardHistory': True, 'shellIntegration': True, 'profiles': profiles,
                'keybindings': {'copyLastCommand': 'ctrl+alt+shift+k'}}

    with Live(tabs=[pane('History Prompt', folders[0])] + [pane('Command Prompt', f) for f in folders[1:]],
              start_wait=8, settings=settings) as t:
        scale = user32.GetDpiForWindow(t.hwnd) / 96.0
        r = wintypes.RECT()
        user32.GetClientRect(t.hwnd, ctypes.byref(r))

        def click_row(row):
            """A click on a row of the list shown, as Renderer::OverlayHit lays them out (in DIPs)."""
            x = int(r.right / 2)
            y = int((48 + 42 + row * 28 + 14) * scale)
            lparam = (y << 16) | x
            user32.PostMessageW(t.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lparam)
            user32.PostMessageW(t.hwnd, WM_LBUTTONUP, 0, lparam)
            time.sleep(1.2)

        def tab_in_front():
            if os.path.exists(WHERE):
                os.remove(WHERE)
            t.run('cd > "%s"' % WHERE, wait=1.5)
            return os.path.basename(read(WHERE))

        def what_ran():
            return read(RAN)

        t.check(tab_in_front() == 'd01', 'the first tab is in front at first', tab_in_front())

        # --- Command history, and the clipboard history filled from it ---
        for w in WORDS:
            t.run('echo %s> "%s"' % (w, RAN), wait=0.9)
            t.press(VK_K, [VK_CONTROL, VK_MENU, VK_SHIFT], 0.5)
        t.check(what_ran() == 'w12', 'the twelve commands ran', what_ran())
        os.remove(RAN)
        # The list, newest first: w12, w11, ..., w01, and tab_in_front's `cd`.

        t.press(VK_Y, [VK_CONTROL, VK_SHIFT], 0.8)
        t.shot('lists-history')
        click_row(3)  # w12, w11, w10, [w09]
        t.check(what_ran() == 'w09', 'command history: a click on the fourth row runs that command', what_ran() or 'nothing ran')
        os.remove(RAN) if os.path.exists(RAN) else None

        t.press(VK_Y, [VK_CONTROL, VK_SHIFT], 0.8)
        for _ in range(11):
            t.press(VK_DOWN, wait=0.15)
        t.shot('lists-history-scrolled')
        # Ten rows shown and the twelfth selected: the list starts at its third item. Whether running w10 from the list
        # put it first again decides what that is: w10 (not put) or w11 (put, ahead of w12).
        click_row(6)
        ran = what_ran()
        t.check(ran in ('w04', 'w05'), 'command history scrolled: a click runs the row drawn there',
                ran or 'nothing ran')
        print('       (ran %s: running from the list %s it to the history)' % (ran, 'adds' if ran == 'w05' else 'does not add'),
              flush=True)
        if os.path.exists(RAN):
            os.remove(RAN)

        # --- Clipboard history: the copied commands, newest first ---
        t.press(VK_H, [VK_CONTROL, VK_SHIFT], 0.8)
        t.shot('lists-clipboard')
        click_row(2)  # w12, w11, [w10]
        time.sleep(0.5)
        t.press(VK_RETURN, wait=1.2)  # what was pasted, run
        t.check(what_ran() == 'w10', 'clipboard history: a click on the third row pastes that', what_ran() or 'nothing ran')
        if os.path.exists(RAN):
            os.remove(RAN)

        t.press(VK_H, [VK_CONTROL, VK_SHIFT], 0.8)
        for _ in range(11):
            t.press(VK_DOWN, wait=0.15)
        t.shot('lists-clipboard-scrolled')
        click_row(9)  # from the third item: [w01], the twelfth
        t.press(VK_RETURN, wait=1.2)
        t.check(what_ran() == 'w01', 'clipboard history scrolled: a click on the last row drawn pastes the twelfth item',
                what_ran() or 'nothing ran')

        # --- Session launcher: the open tabs first ---
        t.press(VK_T, [VK_CONTROL, VK_SHIFT], 0.8)
        t.shot('lists-launcher')
        click_row(4)
        t.check(tab_in_front() == 'd05', 'session launcher: a click on the fifth row goes to the fifth tab', tab_in_front())

        t.press(VK_T, [VK_CONTROL, VK_SHIFT], 0.8)
        for _ in range(11):
            t.press(VK_DOWN, wait=0.15)
        t.shot('lists-launcher-scrolled')
        click_row(7)  # from the third item: the tenth tab
        t.check(tab_in_front() == 'd10', 'session launcher scrolled: a click goes to the tab drawn on that row', tab_in_front())
        t.press(VK_ESCAPE, wait=0.3)
        failures = t.failures
finally:
    restored = set_clipboard(clipboard_before)
    print('clipboard %s' % ('put back' if restored and get_clipboard() == clipboard_before else 'NOT put back'), flush=True)
raise SystemExit(1 if failures else 0)
