# Live test of the mouse over the command palette (see live_harness.py): with the real mouse moved over one of its
# rows, the pointer is a hand and the row is highlighted (a lighter shade than the selected first row); over the
# box's search line the pointer is the arrow, and outside the box the terminal's I-beam. The mouse is put back where
# it was. It moves the real mouse, and only to points where Termi-nous is the window under it.
#
#   python tests\live_palette_hover_test.py
import ctypes
import sys
import time
from ctypes import wintypes

from live_harness import Live, VK_CONTROL, VK_SHIFT, user32

VK_ESCAPE = 0x1B

VK_P = 0x50
IDC_ARROW, IDC_IBEAM, IDC_HAND = 32512, 32513, 32649
user32.LoadCursorW.restype = wintypes.HANDLE
user32.LoadCursorW.argtypes = [wintypes.HINSTANCE, ctypes.c_void_p]
user32.WindowFromPoint.restype = wintypes.HWND
user32.WindowFromPoint.argtypes = [wintypes.POINT]
user32.GetAncestor.restype = wintypes.HWND
user32.GetAncestor.argtypes = [wintypes.HWND, wintypes.UINT]


class CURSORINFO(ctypes.Structure):
    _fields_ = [('cbSize', wintypes.DWORD), ('flags', wintypes.DWORD), ('hCursor', wintypes.HANDLE),
                ('ptScreenPos', wintypes.POINT)]


def pointer():
    ci = CURSORINFO()
    ci.cbSize = ctypes.sizeof(ci)
    user32.GetCursorInfo(ctypes.byref(ci))
    return ci.hCursor


def system(cursor_id):
    return user32.LoadCursorW(None, ctypes.c_void_p(cursor_id))


def main():
    saved = wintypes.POINT()
    user32.GetCursorPos(ctypes.byref(saved))
    try:
        with Live() as t:
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 1.0)
            r = wintypes.RECT()
            user32.GetClientRect(t.hwnd, ctypes.byref(r))
            origin = wintypes.POINT(0, 0)
            user32.ClientToScreen(t.hwnd, ctypes.byref(origin))
            scale = user32.GetDpiForWindow(t.hwnd) / 96.0
            width = r.right / scale
            box_w = min(620.0, width - 40.0)
            box_x = (width - box_w) / 2
            row_y = lambda i: 48.0 + 42.0 + i * 28.0 + 13.0  # the middle of row i, as Renderer::OverlayHit lays it out

            def at(x, y):
                return int(origin.x + x * scale), int(origin.y + y * scale)

            def move(x, y):
                sx, sy = at(x, y)
                # The real mouse moves: only to a point where Termi-nous itself is the window there.
                under = user32.WindowFromPoint(wintypes.POINT(sx, sy))
                if user32.GetAncestor(under, 2) != t.hwnd:  # GA_ROOT
                    raise RuntimeError('Another window is over Termi-nous there: not moving the mouse.')
                user32.SetCursorPos(sx, sy)
                time.sleep(0.15)
                user32.SetCursorPos(sx + 1, sy)  # a move inside the window, for WM_MOUSEMOVE and WM_SETCURSOR
                time.sleep(0.6)

            def shade(i):
                """The colour at the left of row i, where no text is drawn, as (b, g, r)."""
                x, y = at(box_x + 9.0, row_y(i))
                w, h, data = t.screenshot()
                px, py = x - origin.x, y - origin.y
                o = (py * w + px) * 4
                return tuple(data[o:o + 3])

            plain = shade(3)
            selected = shade(0)
            move(box_x + box_w / 2, row_y(3))
            t.check(pointer() == system(IDC_HAND), 'the pointer is a hand over a palette row')
            hovered = shade(3)
            t.check(hovered != plain, 'the row under the mouse is highlighted', 'still %r' % (hovered,))
            t.check(hovered != selected, 'more lightly than the selected row', 'both %r' % (hovered,))
            t.shot('palette_hover')
            move(box_x + box_w / 2, 48.0 + 20.0)
            t.check(pointer() == system(IDC_ARROW), 'the arrow over the search line')
            t.check(shade(3) == plain, 'the row is no longer highlighted once the mouse leaves it')
            move(box_x + box_w / 2, row_y(12) + 60.0)
            t.check(pointer() == system(IDC_IBEAM), "the terminal's I-beam outside the box")
            t.press(VK_ESCAPE, wait=0.5)
    finally:
        user32.SetCursorPos(saved.x, saved.y)
    print('palette hover: %d failed' % t.failures)
    return 1 if t.failures else 0


if __name__ == '__main__':
    sys.exit(main())
