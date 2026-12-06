# Live test of selecting across panes, in the running program (see live_harness.py): two Command Prompt panes side by
# side, each printing a list (one line differs); text selected in each by a drag (mouse messages posted), both kept;
# *Copy the Selections of All Panes* copying them together, each under its pane's name, the left pane's first; and
# *Compare the Selections of Two Panes* opening a diff of them in a tab of its own (a screenshot, to look at).
# The clipboard is put back afterwards.
#
# Rows are where the default font puts them at 100% scaling (16 pixels apart, the first at 37), after `cls`; the
# right pane's text starts just past the middle of the window (the split is half and half).
#
#   python tests\live_selections_test.py
import ctypes
import time
from ctypes import wintypes

from live_harness import VK_CONTROL, VK_MENU, VK_RETURN, VK_SHIFT, Live, get_clipboard, pane, set_clipboard, user32

VK_P, VK_OEM_PLUS = 0x50, 0xBB
WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP, MK_LBUTTON = 0x0200, 0x0201, 0x0202, 0x0001


def palette(t, words):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.6)
    t.send_text(words)
    time.sleep(0.4)
    t.press(VK_RETURN, wait=1.0)


clipboard_before = get_clipboard()
failures = 1
try:
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'defaultProfile': 'Command Prompt'}) as t:
        r = wintypes.RECT()
        user32.GetClientRect(t.hwnd, ctypes.byref(r))

        def drag(left, row_from, row_to, cols=10):
            def at(col, row):
                # Near a character's left edge: past its middle would be the boundary after it.
                return ((37 + row * 16) << 16) | (left + col * 7 + 1)
            user32.PostMessageW(t.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, at(0, row_from))
            for row in range(row_from, row_to + 1):
                user32.PostMessageW(t.hwnd, WM_MOUSEMOVE, MK_LBUTTON, at(cols, row))
                time.sleep(0.05)
            user32.PostMessageW(t.hwnd, WM_LBUTTONUP, 0, at(cols, row_to))
            time.sleep(0.5)

        t.run('cls', wait=0.8)
        t.run('echo apple& echo banana& echo cherry', wait=1.0)
        t.press(VK_OEM_PLUS, [VK_MENU, VK_SHIFT], 3.0)  # split right: a second Command Prompt
        t.run('cls', wait=0.8)
        t.run('echo apple& echo blueberry& echo cherry', wait=1.0)
        # After cls: row 0 blank, row 1 the command, rows 2 to 4 the list.
        drag(6, 2, 4)  # where each pane's text starts
        drag(r.right // 2 + 8, 2, 4)
        t.shot('selections-1-both')

        set_clipboard('')
        palette(t, 'Copy the Selections of All')
        copied = get_clipboard() or ''
        print('       copied: %s' % ascii(copied), flush=True)
        parts = copied.split('\r\n\r\n')
        t.check(len(parts) == 2 and parts[0].startswith('--- ') and parts[1].startswith('--- '),
                'both panes\' selections copied, each under its pane\'s name')
        t.check(len(parts) == 2 and parts[0].endswith('apple\r\nbanana\r\ncherry') and
                parts[1].endswith('apple\r\nblueberry\r\ncherry'), 'the left pane\'s first, each whole')

        palette(t, 'Compare the Selections')
        time.sleep(0.5)
        t.shot('selections-2-compared')
        failures = t.failures
finally:
    set_clipboard(clipboard_before)
    print('clipboard %s' % ('put back' if get_clipboard() == clipboard_before else 'NOT put back'), flush=True)
raise SystemExit(1 if failures else 0)
