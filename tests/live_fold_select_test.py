# Live test of selecting across folded output, in the running program (see live_harness.py), in Command Prompt with
# shell integration: a drag (mouse messages posted to the window) from the line above a fold to one below it, the
# selection drawn across the fold (its row too, as what it hides is taken in), and Ctrl+Shift+C copying it, the
# folded lines with the rest. The clipboard is put back afterwards.
#
# The rows are where the default font puts them at 100% scaling (16 pixels apart, the first at 37), after `cls`.
#
#   python tests\live_fold_select_test.py
import time

from live_harness import VK_CONTROL, VK_SHIFT, Live, get_clipboard, pane, set_clipboard, user32

VK_C, VK_OEM_COMMA = 0x43, 0xBC
WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP, MK_LBUTTON = 0x0200, 0x0201, 0x0202, 0x0001


def at(col, row):
    x, y = 6 + col * 7 + 3, 37 + row * 16
    return (y << 16) | x


clipboard_before = get_clipboard()
failures = 1
try:
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'shellIntegration': True, 'copyOnSelect': False}) as t:
        t.run('cls', wait=1.0)
        t.run('echo before-fold', wait=0.8)
        t.run('for /L %i in (1,1,10) do @echo hidden-%i', wait=1.0)
        t.press(VK_OEM_COMMA, [VK_CONTROL, VK_SHIFT], 0.6)
        t.run('echo after-fold', wait=0.8)
        # Rows: 0 blank (cls leaves it), 1 prompt>echo before-fold, 2 before-fold, 3 blank, 4 prompt>for..., 5 the
        # fold, 6 prompt>echo after-fold, 7 after-fold.
        t.shot('foldsel-1-folded')
        user32.PostMessageW(t.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, at(0, 2))
        for row in (3, 4, 5, 6, 7):
            user32.PostMessageW(t.hwnd, WM_MOUSEMOVE, MK_LBUTTON, at(5, row))
            time.sleep(0.1)
        user32.PostMessageW(t.hwnd, WM_MOUSEMOVE, MK_LBUTTON, at(10, 7))
        user32.PostMessageW(t.hwnd, WM_LBUTTONUP, 0, at(10, 7))
        time.sleep(0.6)
        t.shot('foldsel-2-selected')
        set_clipboard('')
        t.press(VK_C, [VK_CONTROL, VK_SHIFT], 0.6)
        copied = get_clipboard() or ''
        print('       copied: %s' % ascii(copied), flush=True)
        t.check(copied.startswith('before-fold') and copied.rstrip().endswith('after-fold'),
                'the copy runs from the line above the fold to the one below')
        t.check('hidden-1' in copied and 'hidden-10' in copied,
                'and holds the folded output, as a copy of those lines would')
        t.shot('foldsel-3-copied')
        failures = t.failures
finally:
    set_clipboard(clipboard_before)
    print('clipboard %s' % ('put back' if get_clipboard() == clipboard_before else 'NOT put back'), flush=True)
raise SystemExit(1 if failures else 0)
