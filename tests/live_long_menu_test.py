# Live test of a submenu with more rows than fit on the screen, in the running program (see live_harness.py): 80 made-up
# Telnet hosts, with "Add a host..." after them.
#
#   - the submenu ends above the taskbar;
#   - End and Enter choose the last row; Home and Enter the first;
#   - the mouse wheel over the submenu scrolls to the last row, which a click then chooses, and back up to the first;
#   - clicks on the row that says how many more there are get to the end too.
#
# The first host is a listener of this test's own, and the others are at a closed port. Nothing else is connected to.
#
#   python tests\live_long_menu_test.py
import ctypes
import socket
import time
from ctypes import wintypes

from live_dialogs import wait_until
from live_harness import Live, MONITORINFOEXW, pane, user32

WM_HOTKEY, WM_KEYDOWN, WM_CLOSE, WM_MOUSEWHEEL, WM_LBUTTONDOWN, WM_LBUTTONUP = 0x0312, 0x0100, 0x0010, 0x020A, 0x0201, 0x0202
VK_RETURN, VK_END, VK_HOME = 0x0D, 0x23, 0x24
HOTKEY_SECTION = 100
COUNT = 80

server = socket.create_server(('127.0.0.1', 0))
server.settimeout(0.1)
port = server.getsockname()[1]
hosts = [{'name': 'Row %02d' % (i + 1), 'host': '127.0.0.%d' % (i + 1), 'plugins': {'telnet': {'port': port if i == 0 else 9}}} for i in range(COUNT)]


def connected():
    try:
        server.accept()[0].close()
        return True
    except socket.timeout:
        return False


with Live(tabs=[pane('Command Prompt')], start_wait=6,
          settings={'hostLookup': hosts, 'networkMap': None, 'disabledPlugins': [], 'hiddenSections': [], 'tabSwitchFKeys': True,
                    'sectionOrder': ['Telnet', 'Command Prompt']}) as t:

    def rect():
        r = wintypes.RECT()
        user32.GetWindowRect(t.bar(), ctypes.byref(r))
        return r

    def dips(n):
        return int(n * (user32.GetDpiForWindow(t.bar()) or 96) / 96.0)

    def open_menu():
        t.give_back_foreground()
        user32.PostMessageW(t.hwnd, WM_HOTKEY, HOTKEY_SECTION, 0)
        time.sleep(1.2)
        r = rect()
        return r.bottom - r.top

    def middle():
        """The middle of the submenu from left to right, in the bar: it hangs from the first tab."""
        r = rect()
        region = user32_region(t.bar())
        return (region[0] + region[2]) // 2 if region else (r.right - r.left) // 2

    def key(vk):
        user32.PostMessageW(t.bar(), WM_KEYDOWN, vk, 1)
        time.sleep(0.5)

    def click(from_bottom):
        """A click in the submenu, this many rows and a half above its end."""
        r = rect()
        x, y = middle(), r.bottom - r.top - dips(6 + 28 * from_bottom + 13)
        user32.PostMessageW(t.bar(), WM_LBUTTONDOWN, 1, (y << 16) | x)
        user32.PostMessageW(t.bar(), WM_LBUTTONUP, 0, (y << 16) | x)
        time.sleep(0.4)

    def wheel(notches):
        r = rect()
        x, y = r.left + middle(), r.top + (r.bottom - r.top) // 2
        for _ in range(abs(notches)):
            user32.PostMessageW(t.bar(), WM_MOUSEWHEEL, ctypes.c_uint32(((120 if notches > 0 else -120) & 0xFFFF) << 16).value,
                                ((y & 0xFFFF) << 16) | (x & 0xFFFF))
            time.sleep(0.05)
        time.sleep(0.5)

    def user32_region(hwnd):
        """The box round the submenu: the bar's window region, below the tabs."""
        gdi32 = ctypes.windll.gdi32
        gdi32.CreateRectRgn.restype = ctypes.c_void_p
        region, strip = gdi32.CreateRectRgn(0, 0, 0, 0), gdi32.CreateRectRgn(0, 0, 32000, dips(60))
        user32.GetWindowRgn(hwnd, ctypes.c_void_p(region))
        gdi32.CombineRgn(ctypes.c_void_p(region), ctypes.c_void_p(region), ctypes.c_void_p(strip), 4)  # RGN_DIFF
        box = wintypes.RECT()
        kind = gdi32.GetRgnBox(ctypes.c_void_p(region), ctypes.byref(box))
        for g in (region, strip):
            gdi32.DeleteObject(ctypes.c_void_p(g))
        return (box.left, box.top, box.right, box.bottom) if kind > 1 else None

    def added(what):
        """The last row was chosen: its box is there, and is closed again."""
        box = wait_until(lambda: user32.FindWindowW(None, 'Add Telnet Host'), 5.0)
        t.check(bool(box), what)
        for title in ('Add Telnet Host', 'Telnet Hosts'):  # the second is behind the first
            box = user32.FindWindowW(None, title)
            if box:
                user32.PostMessageW(box, WM_CLOSE, 0, 0)
                t.check(bool(wait_until(lambda: not user32.IsWindow(box), 3.0)), title + ' closes')

    height = open_menu()
    t.shot('long-menu-top', whole_monitor=True)
    info = MONITORINFOEXW()
    info.cbSize = ctypes.sizeof(info)
    user32.GetMonitorInfoW(user32.MonitorFromWindow(t.bar(), 2), ctypes.byref(info))
    t.check(dips(28 * 8) < height and rect().bottom <= info.rcWork.bottom, 'the submenu ends above the taskbar', '%d high' % height)
    t.check(height < dips(28 * COUNT), 'and has more rows than fit there, so this tests something', '%d high' % height)
    key(VK_END)
    t.shot('long-menu-end', whole_monitor=True)
    key(VK_RETURN)
    added('End and Enter choose the last row')

    open_menu()
    wheel(-40)
    t.shot('long-menu-wheel', whole_monitor=True)
    click(1)
    added('the wheel scrolls to the last row, and a click chooses it')

    open_menu()
    for _ in range(12):
        click(0)
    click(1)
    added('clicks on "more" get there too')

    open_menu()
    wheel(-40)
    wheel(40)
    key(VK_HOME)
    t.check(not connected(), 'nothing is opened by scrolling')
    key(VK_RETURN)
    t.check(bool(wait_until(connected, 8.0)), 'back at the top, Home and Enter choose the first row')
    failures = t.failures
server.close()
raise SystemExit(1 if failures else 0)
