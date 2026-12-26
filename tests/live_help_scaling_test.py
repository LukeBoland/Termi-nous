# Live test of the Help buttons on errors on a monitor scaled to 150% (see live_help_test.py, whose tests it runs):
# the banner's button, those of boxes and windows, the help window at its section, and the Output Inspector's text, with
# pictures to look at.
#
# It changes the scaling of the monitor the panel is on (DISPLAY1), as Settings > Display does, and puts it back
# afterwards, whatever happens. Other windows on that monitor change size meanwhile. Nothing is changed with --restore,
# which only puts it at the percentage given, should a run have been killed.
#
#   python tests\live_help_scaling_test.py [boxes|rdp|windows|...]... | --restore 100
import ctypes
import struct
import sys
import time
from ctypes import wintypes

# Real pixels on every monitor, whatever its scaling: before live_harness, which asks for less.
ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

import live_help_test as tests
from live_dialogs import Remote, shot_window, wait_until
from live_inspector_text_test import child, choose, panel_of
from live_harness import Live, pane, user32

user32.WindowFromPoint.argtypes = [wintypes.POINT]
user32.WindowFromPoint.restype = wintypes.HWND
MONITOR = r'\\.\DISPLAY1'
STEPS = [100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500]


def display():
    """The packed (adapter, source) of MONITOR."""
    paths, modes = ctypes.c_uint32(), ctypes.c_uint32()
    user32.GetDisplayConfigBufferSizes(2, ctypes.byref(paths), ctypes.byref(modes))
    p, m = ctypes.create_string_buffer(72 * paths.value), ctypes.create_string_buffer(64 * modes.value)
    if user32.QueryDisplayConfig(2, ctypes.byref(paths), p, ctypes.byref(modes), m, None):
        raise SystemExit('the monitors could not be listed')
    for i in range(paths.value):
        where = p.raw[72 * i:72 * i + 12]
        name = ctypes.create_string_buffer(struct.pack('<iI', 1, 84) + where, 84)
        if user32.DisplayConfigGetDeviceInfo(name) == 0 and name.raw[20:].decode('utf-16le').split('\0')[0] == MONITOR:
            return where
    raise SystemExit(MONITOR + ' was not found')


def scaling():
    """(its percentage, how many steps the one Windows recommends is above 100%)."""
    info = ctypes.create_string_buffer(struct.pack('<iI', -3, 32) + display(), 32)
    if user32.DisplayConfigGetDeviceInfo(info):
        raise SystemExit('the scaling could not be read')
    least, now, _ = struct.unpack_from('<iii', info.raw, 20)  # steps from the recommended one
    return STEPS[now - least], -least


def scale_to(percent):
    _, recommended = scaling()
    change = ctypes.create_string_buffer(struct.pack('<iI', -4, 24) + display() + struct.pack('<i', STEPS.index(percent) - recommended), 24)
    if user32.DisplayConfigSetDeviceInfo(change):
        raise SystemExit('the scaling could not be changed')
    time.sleep(3.0)  # the windows on it are told
    print('%s is at %d%%' % (MONITOR, scaling()[0]), flush=True)


def text_scaled(t, rich, what):
    with Remote(t.proc.pid, 8) as mem:
        user32.SendMessageW(rich, 0x04E0, mem.addr, mem.addr + 4)  # EM_GETZOOM
        num, den = (ord(mem.read_text(offset, 1) or '\0') for offset in (0, 4))
    t.check(den and num * user32.GetDpiForSystem() == den * 144, what, '%d/%d' % (num, den))


def inspector():
    with Live(tabs=[pane('Windows PowerShell')], start_wait=6, settings={'shellIntegration': True}) as t:
        t.run("'# Heading'; ''; 'Some **bold** text.'", wait=2.0)
        panel = t.press_until(0x49, [0x11, 0x10], lambda: panel_of(t.hwnd))  # Ctrl+Shift+I
        t.check(bool(panel), 'the Output Inspector opens')
        if panel:
            choose(panel, 101, 5)  # as Markdown
            shot_window('help150_inspector', panel)
            text_scaled(t, child(panel, cls='RICHEDIT50W'), "the Inspector's text is at 150%")
    return t.failures


def panel_and_help():
    """The help window opened on the scaled monitor itself, from the banner."""
    settings = {'telnetHosts': [{'name': 'tn-live', 'host': '127.0.0.1', 'port': tests.closed_port()}]}
    with Live(tabs=[pane('Telnet: tn-live')], settings=settings, start_wait=0.5) as t:
        t.check(user32.GetDpiForWindow(t.hwnd) == 144, 'the panel is at 150%', str(user32.GetDpiForWindow(t.hwnd)))
        at = wait_until(lambda: tests.banner_button(t, tests.BLUE), 10.0, 0.2)
        t.shot('help150_banner')
        t.check(bool(at), 'the banner has its Help button')
        real = tests.pc_idle()
        if at and not real:
            # The PC is in use: a posted click, which leaves the front as it is, so the help may open on another monitor.
            print('the PC is being used: no real click, and the help window is moved over', flush=True)
            for message, keys in ((0x0200, 0), (0x0201, 1), (0x0202, 0)):
                user32.PostMessageW(t.hwnd, message, keys, at[1] << 16 | at[0])
            h = wait_until(tests.help_window, 6.0)
            r = wintypes.RECT()
            user32.GetWindowRect(t.hwnd, ctypes.byref(r))
            user32.SetWindowPos(h, None, r.left + 100, r.top + 100, 0, 0, 0x15)  # not its size, order, or who is in front
            time.sleep(1.0)
        elif at:
            # A real click, which puts the panel in front: the help opens on the monitor in use.
            before, p = wintypes.POINT(), wintypes.POINT(*at)
            user32.GetCursorPos(ctypes.byref(before))
            user32.ClientToScreen(t.hwnd, ctypes.byref(p))
            t.check(user32.GetAncestor(user32.WindowFromPoint(p), 2) == t.hwnd, 'nothing covers the button')
            user32.SetCursorPos(p.x, p.y)
            time.sleep(0.3)
            t.shot('help150_hover')
            user32.mouse_event(0x0002, 0, 0, 0, 0)  # left down, up
            user32.mouse_event(0x0004, 0, 0, 0, 0)
            time.sleep(0.3)
            user32.SetCursorPos(before.x, before.y)
        if at:
            h = wait_until(tests.help_window, 6.0)
            t.check(bool(h) and user32.GetDpiForWindow(h) == 144, 'the help window is at 150%',
                    str(h and user32.GetDpiForWindow(h)))
            text_scaled(t, tests.children(h)[0], 'and its text too')
            tests.helped(t, 'the banner', 'Telnet', tests.TROUBLE, 'help150_window')
        t.give_back_foreground()
    return t.failures


def main():
    if sys.argv[1:2] == ['--restore']:
        scale_to(int(sys.argv[2]))
        return 0
    before = scaling()[0]
    failures = 0
    try:
        scale_to(150)
        failures += panel_and_help() + inspector()
        for name in sys.argv[1:] or ('boxes', 'rdp', 'windows'):
            print('--- ' + name, flush=True)
            failures += getattr(tests, 'test_' + name)()
    finally:
        scale_to(before)
    print('help at 150%%: %d failed' % failures)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
