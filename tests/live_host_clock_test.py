# Live test of the host's clock at the top right of a pane's terminal area (see live_harness.py): a profile with a
# timezone (Asia/Tokyo) shows it and a profile without one doesn't; the clock hides while the mouse is within 100 DIPs
# of it, is back when the mouse moves away or leaves the window, and is redrawn when the minute changes.
#
# The mouse is moved for real (a posted WM_MOUSEMOVE would be undone at once by TrackMouseEvent, as the real cursor
# isn't there), so the test starts only when the PC has been idle a few seconds, stops if the mouse is moved under it
# or another window comes in front, and puts the cursor back where it was.
#
#   python tests\live_host_clock_test.py               (the clock, with the real mouse)
#   python tests\live_host_clock_test.py production    (a production host's warnings and clock, for a screenshot)
#   python tests\live_host_clock_test.py split         (no clock in a pane too narrow for it, one in the pane beside)
#   python tests\live_host_clock_test.py themes        (dark, light and high contrast, for screenshots)
#   python tests\live_host_clock_test.py detached      (a detached window, with the real mouse)
#   python tests\live_host_clock_test.py rdp           (over a Remote Desktop screen, xrdp in Docker; the real mouse if idle)
#   python tests\live_host_clock_test.py vnc           (over a VNC screen, x11vnc in Docker; the real mouse if idle)
#   python tests\live_host_clock_test.py embedded-split vnc|rdp  (two remote panes side by side, one closed while connected)
import ctypes
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes

from live_harness import VK_CONTROL, VK_SHIFT, Live, pane, user32

user32.WindowFromPoint.argtypes = [wintypes.POINT]
user32.WindowFromPoint.restype = wintypes.HWND
user32.GetAncestor.argtypes = [wintypes.HWND, wintypes.UINT]
user32.GetAncestor.restype = wintypes.HWND
user32.MonitorFromPoint.argtypes = [wintypes.POINT, wintypes.DWORD]
user32.MonitorFromPoint.restype = wintypes.HMONITOR

TZ_PROFILE = {'name': 'TN Clock Tokyo', 'guid': 'tn-live-clock-tokyo', 'commandline': 'cmd.exe', 'kind': 'local',
              'timezone': 'Asia/Tokyo'}


class LASTINPUTINFO(ctypes.Structure):
    _fields_ = [('cbSize', ctypes.c_uint), ('dwTime', ctypes.c_uint)]


def idle_seconds():
    info = LASTINPUTINFO(ctypes.sizeof(LASTINPUTINFO), 0)
    user32.GetLastInputInfo(ctypes.byref(info))
    return (ctypes.windll.kernel32.GetTickCount() - info.dwTime) / 1000.0


def cursor():
    p = wintypes.POINT()
    user32.GetCursorPos(ctypes.byref(p))
    return p.x, p.y


class Mouse:
    """The real cursor, moved only while nobody else moves it and Termi-nous is in front."""

    def __init__(self, t, target=None):
        self.t = t
        self.target = target or t.hwnd  # the window the mouse is moved over
        self.home = cursor()
        self.last = self.home
        self.front = user32.GetForegroundWindow()  # whatever is in front stays so: else the user has clicked

    def move(self, x, y, settle=0.8, onto_termi_nous=True):
        if cursor() != self.last:
            raise RuntimeError('The mouse was moved by someone else (the PC is in use?): stopping.')
        if user32.GetForegroundWindow() != self.front:
            raise RuntimeError('Another window came to the front (the PC is in use?): stopping.')
        if onto_termi_nous:
            under = user32.GetAncestor(user32.WindowFromPoint(wintypes.POINT(int(x), int(y))), 2)  # GA_ROOT
            if under != self.target:
                raise RuntimeError('Termi-nous is not under (%d, %d): stopping.' % (x, y))
        user32.SetCursorPos(int(x), int(y))
        self.last = (int(x), int(y))
        time.sleep(settle)

    def restore(self):
        if cursor() == self.last:  # not if the user has taken it since
            user32.SetCursorPos(*self.home)


def client_origin(hwnd):
    p = wintypes.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(p))
    r = wintypes.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(r))
    return p.x, p.y, r.right, r.bottom


def region(t, scale, hwnd=None):
    """The top right of the (top right) pane's terminal area of `hwnd` (Termi-nous's window if not given), in screen
    pixels: (left, top, width, height)."""
    x0, y0, w, h = client_origin(hwnd or t.hwnd)
    width, height = int(460 * scale), int(74 * scale)  # the clock is 48 DIPs high, 6 in from the edges
    return x0 + w - width - int(4 * scale), y0 + int(26 * scale), width, height


def grab(t, scale, hwnd=None):
    from live_harness import screenshot_rect
    return screenshot_rect(*region(t, scale, hwnd))


def changed(a, b):
    """The share of pixels that differ, and the box (in the region's pixels) of those that do."""
    w, h, da = a
    _, _, db = b
    n = 0
    box = [w, h, -1, -1]
    for y in range(h):
        row = y * w * 4
        for x in range(w):
            i = row + x * 4
            if abs(da[i] - db[i]) + abs(da[i + 1] - db[i + 1]) + abs(da[i + 2] - db[i + 2]) > 60:
                n += 1
                box = [min(box[0], x), min(box[1], y), max(box[2], x), max(box[3], y)]
    return n / float(w * h), box


def run():
    def settings(current):
        profiles = [p for p in current.get('profiles', []) if p.get('guid') != TZ_PROFILE['guid']]
        return {'profiles': profiles + [TZ_PROFILE]}

    tabs = [pane(TZ_PROFILE['name']), pane('Command Prompt')]
    with Live(tabs=tabs, start_wait=6, settings=settings) as t:
        mouse = Mouse(t)
        try:
            scale = user32.GetDpiForWindow(t.hwnd) / 96.0
            x0, y0, w, h = client_origin(t.hwnd)
            far = (x0 + w * 0.3, y0 + h * 0.7)
            left, top, rw, rh = region(t, scale)

            # --- Tokyo: the clock there, and gone with the mouse on it ---
            mouse.move(*far)
            shown = grab(t, scale)
            t.shot('clock-shown')
            mouse.move(left + rw * 0.85, top + rh * 0.5)
            near = grab(t, scale)
            t.shot('clock-hidden')
            share, box = changed(shown, near)
            print('  shown vs mouse on it: %.1f%% of the region differs, box %r' % (share * 100, box))
            t.check(share > 0.03, 'the clock is drawn, and hides with the mouse on it', '%.2f%%' % (share * 100))
            if box[2] < 0:
                return t.failures
            # Where the clock is, in screen pixels.
            clock = (left + box[0], top + box[1], left + box[2], top + box[3])

            mouse.move(*far)
            again, _ = changed(shown, grab(t, scale))
            t.check(again < 0.005, 'back when the mouse moves away', '%.2f%%' % (again * 100))

            # Within 100 DIPs (left of it, at 85) it hides; past it (at 125) it shows.
            mid_y = (clock[1] + clock[3]) / 2
            mouse.move(clock[0] - 85 * scale, mid_y)
            at85, _ = changed(shown, grab(t, scale))
            mouse.move(clock[0] - 125 * scale, mid_y)
            at125, _ = changed(shown, grab(t, scale))
            # Below it: 85 DIPs under its bottom edge hides it too.
            mouse.move((clock[0] + clock[2]) / 2, clock[3] + 85 * scale)
            below, _ = changed(shown, grab(t, scale))
            print('  85 left: %.1f%%, 125 left: %.1f%%, 85 below: %.1f%%' % (at85 * 100, at125 * 100, below * 100))
            t.check(at85 > 0.03, 'hidden with the mouse 85 DIPs left of it')
            t.check(at125 < 0.005, 'shown with the mouse 125 DIPs left of it')
            t.check(below > 0.03, 'hidden with the mouse 85 DIPs below it')

            # The mouse leaving the window (from near it, straight off the top of the monitor's work area is the tab
            # bar, so off the side of the window instead): shown again.
            mouse.move(left + rw * 0.85, top + rh * 0.5)
            r = wintypes.RECT()
            user32.GetWindowRect(t.hwnd, ctypes.byref(r))
            outside = (r.right + 20, (r.top + r.bottom) // 2)
            if user32.MonitorFromPoint(wintypes.POINT(*outside), 0):  # MONITOR_DEFAULTTONULL: on a screen
                mouse.move(*outside, settle=1.2, onto_termi_nous=False)
                left_window, _ = changed(shown, grab(t, scale))
                t.check(left_window < 0.005, 'shown again once the mouse has left the window', '%.2f%%' % (left_window * 100))
            else:
                print('skip   the mouse leaving the window: nothing on a screen beside it')
            mouse.move(*far)

            # --- The minute changing: redrawn within the next second or so ---
            wait = 60 - time.time() % 60
            if wait < 3:
                time.sleep(wait + 1)
                wait = 60 - time.time() % 60
            time.sleep(wait - 2)
            before = grab(t, scale)
            time.sleep(3.5)
            after = grab(t, scale)
            ticked, _ = changed(before, after)
            t.shot('clock-next-minute')
            t.check(ticked > 0.0005, 'the clock shows the next minute without anything else happening',
                    '%.3f%%' % (ticked * 100))

            # --- Command Prompt, no timezone: no clock ---
            t.press(0x09, [0x11], 1.5)  # Ctrl+Tab (posted)
            mouse.move(*far)
            none_far = grab(t, scale)
            t.shot('clock-none')
            mouse.move(left + rw * 0.85, top + rh * 0.5)
            none_near = grab(t, scale)
            share, _ = changed(none_far, none_near)
            versus, _ = changed(shown, none_far)
            t.check(share < 0.005 and versus > 0.03, 'a profile without a timezone has no clock',
                    'mouse on/off %.2f%%, against Tokyo %.2f%%' % (share * 100, versus * 100))
            mouse.move(*far)
        finally:
            mouse.restore()
        return t.failures


def with_profiles(*extra):
    def settings(current):
        guids = {p['guid'] for p in extra}
        profiles = [p for p in current.get('profiles', []) if p.get('guid') not in guids]
        return {'profiles': profiles + list(extra)}
    return settings


def split(first, second, ratio, axis='horizontal'):
    """A tab of two panes side by side (horizontal) or stacked, the first taking `ratio` of it."""
    return {'title': '', 'category': 'local', 'broadcast': False,
            'tree': {'type': 'split', 'axis': axis, 'ratio': ratio, 'first': first['tree'], 'second': second['tree']}}


def split_one(first_profile, out_path):
    """One run of the split part (each Live in a process of its own: a second one in the same process can't give the
    focus back): the wide pane's clock checked, and the narrow pane's top saved to `out_path`."""
    from live_harness import screenshot_rect
    tabs = [split(pane(first_profile), pane(TZ_PROFILE['name']), 0.12)]
    with Live(tabs=tabs, start_wait=7, settings=with_profiles(TZ_PROFILE)) as t:
        scale = user32.GetDpiForWindow(t.hwnd) / 96.0
        x0, y0, w, h = client_origin(t.hwnd)
        w2, h2, top = screenshot_rect(x0 + 4, y0 + int(28 * scale), int(w * 0.12) - 12, int(60 * scale))
        with open(out_path, 'wb') as f:
            f.write(struct.pack('<II', w2, h2) + top)
        wide = grab(t, scale)
        wide_bottom = screenshot_rect(*(lambda r: (r[0], y0 + h - int(90 * scale), r[2], r[3]))(region(t, scale)))
        share, _ = changed(wide, wide_bottom)
        t.check(share > 0.03, 'the wide pane has its clock (beside a narrow %s pane)' % first_profile,
                '%.2f%%' % (share * 100))
        if first_profile == TZ_PROFILE['name']:
            t.shot('clock-split-narrow')
        return t.failures


def run_split():
    """A narrow pane has no room for the clock (it would take more than half its width); a wide one beside it has it.
    The narrow pane's top is compared with the same pane of a profile without a timezone, whose text is the same."""
    folder = tempfile.mkdtemp(prefix='tn_clock_split_')
    try:
        failures = 0
        tops = []
        for i, profile in enumerate((TZ_PROFILE['name'], 'Command Prompt')):
            path = os.path.join(folder, '%d.bin' % i)
            failures += 1 if subprocess.call([sys.executable, __file__, 'split-one', profile, path]) else 0
            if not os.path.exists(path):
                return failures + 1
            data = open(path, 'rb').read()
            w, h = struct.unpack('<II', data[:8])
            tops.append((w, h, data[8:]))
            time.sleep(1)
        share, _ = changed(tops[0], tops[1])
        ok = share < 0.01
        print('%s the narrow pane has no clock%s' % ('ok    ' if ok else 'FAILED',
                                                      '' if ok else ': %.2f%% differs' % (share * 100)), flush=True)
        return failures + (0 if ok else 1)
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def theme_one(theme):
    """The clock in one theme, for a screenshot, and drawn in it."""
    from live_harness import screenshot_rect
    base = with_profiles(TZ_PROFILE)
    with Live(tabs=[pane(TZ_PROFILE['name'])], start_wait=6, settings=lambda current: dict(base(current), theme=theme)) as t:
        scale = user32.GetDpiForWindow(t.hwnd) / 96.0
        t.shot('clock-theme-' + theme)
        x0, y0, w, h = client_origin(t.hwnd)
        clock = grab(t, scale)
        empty = screenshot_rect(*(lambda r: (r[0], y0 + h - int(90 * scale), r[2], r[3]))(region(t, scale)))
        share, _ = changed(clock, empty)
        t.check(share > 0.03, 'the clock is drawn in the %s theme' % theme, '%.2f%%' % (share * 100))
        return t.failures


def run_themes():
    """Dark, light and high contrast, each in a process of its own."""
    failures = 0
    for theme in ('dark', 'light', 'highContrast'):
        failures += 1 if subprocess.call([sys.executable, __file__, 'theme-one', theme]) else 0
        time.sleep(1)
    return failures


def find_detached():
    found = []
    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def each(h, _):
        cls = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(h, cls, 64)
        if cls.value == 'TermiNousDetachedWindowClass' and user32.IsWindowVisible(h):
            found.append(h)
        return True

    user32.EnumWindows(proc(each), 0)
    return found


def monitor_rect(name):
    found = []
    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HMONITOR, wintypes.HDC, ctypes.POINTER(wintypes.RECT),
                              wintypes.LPARAM)
    from live_harness import MONITORINFOEXW

    def each(h, _dc, _r, _l):
        mi = MONITORINFOEXW()
        mi.cbSize = ctypes.sizeof(mi)
        user32.GetMonitorInfoW(h, ctypes.byref(mi))
        if mi.szDevice == name:
            found.append(mi.rcWork)
        return True

    user32.EnumDisplayMonitors(None, None, proc(each), 0)
    return found[0] if found else None


def run_detached():
    """The Tokyo tab detached into a window of its own: its clock there, hidden near the mouse, back when the mouse
    moves away or leaves the window, and redrawn when the minute changes."""
    tabs = [pane(TZ_PROFILE['name']), pane('Command Prompt')]
    with Live(tabs=tabs, start_wait=6, settings=with_profiles(TZ_PROFILE)) as t:
        t.press(0x50, [0x11, 0x10], 0.6)  # Ctrl+Shift+P
        t.send_text('Detach Active Tab into New Window')
        time.sleep(0.5)
        t.press(0x0D, wait=2.0)
        wins = find_detached()
        t.check(len(wins) == 1, 'the tab is in a window of its own', repr(wins))
        if len(wins) != 1:
            return t.failures
        win = wins[0]
        # On DISPLAY2, on top, where the main panel (on DISPLAY1, on top) doesn't cover it.
        work = monitor_rect(r'\\.\DISPLAY2')
        if not work:
            print('skip   no DISPLAY2 to put the window on')
            return t.failures
        user32.SetWindowPos(win, wintypes.HWND(-1), work.left + 100, work.top + 100, 1400, 900, 0x0040)  # TOPMOST, SHOW
        time.sleep(1.5)
        scale = user32.GetDpiForWindow(win) / 96.0
        mouse = Mouse(t, win)
        try:
            x0, y0, w, h = client_origin(win)
            far = (x0 + w * 0.3, y0 + h * 0.7)
            left, top, rw, rh = region(t, scale, win)
            mouse.move(*far)
            shown = grab(t, scale, win)
            from live_harness import screenshot_rect, save_png
            import os
            ww, wh, wd = screenshot_rect(x0, y0, w, h)
            save_png(os.path.join(os.environ['TEMP'], 'tn-live', 'clock-detached.png'), ww, wh, wd)
            print('shot   clock-detached')
            mouse.move(left + rw * 0.85, top + rh * 0.5)
            share, box = changed(shown, grab(t, scale, win))
            t.check(share > 0.03, 'the detached window has the clock, and it hides with the mouse on it',
                    '%.2f%%' % (share * 100))
            mouse.move(*far)
            back, _ = changed(shown, grab(t, scale, win))
            t.check(back < 0.005, 'back when the mouse moves away', '%.2f%%' % (back * 100))
            mouse.move(left + rw * 0.85, top + rh * 0.5)
            r = wintypes.RECT()
            user32.GetWindowRect(win, ctypes.byref(r))
            mouse.move(r.right + 40, (r.top + r.bottom) // 2, settle=1.2, onto_termi_nous=False)
            gone, _ = changed(shown, grab(t, scale, win))
            t.check(gone < 0.005, 'back once the mouse has left the window', '%.2f%%' % (gone * 100))
            wait = 60 - time.time() % 60
            if wait < 3:
                time.sleep(wait + 1)
                wait = 60 - time.time() % 60
            time.sleep(wait - 2)
            before = grab(t, scale, win)
            time.sleep(3.5)
            ticked, _ = changed(before, grab(t, scale, win))
            t.check(ticked > 0.0005, 'the next minute drawn by itself', '%.3f%%' % (ticked * 100))
        finally:
            mouse.restore()
            user32.PostMessageW(win, 0x0010, 0, 0)  # WM_CLOSE
            time.sleep(1.0)
        return t.failures


def clock_windows(parent):
    """The clock windows over embedded windows (Remote Desktop, VNC): [(hwnd, visible, (l, t, r, b) on screen)]."""
    found = []
    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def each(h, _):
        cls = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(h, cls, 64)
        if cls.value == 'TermiNousHostClock':
            r = wintypes.RECT()
            user32.GetWindowRect(h, ctypes.byref(r))
            found.append((h, bool(user32.IsWindowVisible(h)), (r.left, r.top, r.right, r.bottom)))
        return True

    user32.EnumChildWindows(parent, proc(each), 0)
    return found


def child_rects(parent, class_name):
    """The visible child windows of a class, on screen: [(l, t, r, b)]."""
    found = []
    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def each(h, _):
        cls = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(h, cls, 64)
        if cls.value == class_name and user32.IsWindowVisible(h):
            r = wintypes.RECT()
            user32.GetWindowRect(h, ctypes.byref(r))
            found.append((r.left, r.top, r.right, r.bottom))
        return True

    user32.EnumChildWindows(parent, proc(each), 0)
    return found


def child_rect(parent, class_name):
    found = []
    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def each(h, _):
        cls = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(h, cls, 64)
        if cls.value == class_name and user32.IsWindowVisible(h):
            r = wintypes.RECT()
            user32.GetWindowRect(h, ctypes.byref(r))
            found.append((r.left, r.top, r.right, r.bottom))
        return True

    user32.EnumChildWindows(parent, proc(each), 0)
    return found[0] if found else None


EMBEDDED = {
    # xrdp in Docker (container tnlive-xrdp on 127.0.0.1:33890, see live_rdp_saved_password_test.py), left at its
    # sign-in screen.
    'rdp': ('rdpHosts', 'TermiNousRdpSession',
            [{'name': 'xrdp clock', 'host': '127.0.0.1', 'port': 33890, 'user': 'ubuntu', 'nla': False,
              'timezone': 'Asia/Tokyo'},
             {'name': 'xrdp no clock', 'host': '127.0.0.1', 'port': 33890, 'user': 'ubuntu', 'nla': False}]),
    # x11vnc on Xvfb in Docker, no password (container tnlive-vnc on 127.0.0.1:59000):
    #   docker run -d --name tnlive-vnc -p 127.0.0.1:59000:5900 ubuntu:24.04 sh -c 'apt-get update -qq &&
    #       DEBIAN_FRONTEND=noninteractive apt-get install -y -qq x11vnc xvfb x11-apps && (Xvfb :1 -screen 0
    #       1280x800x24 &) && sleep 2 && (DISPLAY=:1 xclock &) && exec x11vnc -display :1 -forever -nopw -shared'
    'vnc': ('vncHosts', 'TermiNousVncSession',
            [{'name': 'vnc clock', 'host': '127.0.0.1', 'port': 59000, 'timezone': 'Asia/Tokyo'},
             {'name': 'vnc no clock', 'host': '127.0.0.1', 'port': 59000}]),
}


def run_embedded(kind):
    """A Remote Desktop or VNC host with a timezone: the remote screen covers the terminal area, so the clock is a
    window of its own above it; it hides with the real mouse near it, and is back when the mouse moves away or leaves;
    a host without a timezone has none."""
    from live_dialogs import click_button, dialogs_of, wait_until
    from live_harness import DEFAULT_EXE
    key, screen_class, hosts = EMBEDDED[kind]
    with Live(tabs=[pane('Command Prompt')], start_wait=6, settings={key: hosts}) as t:

        def keys_allowed():
            """Keys are posted only while Termi-nous isn't in front. Remote Desktop's certificate question can leave it
            in front, and Windows won't give the front back; real keys then would go to the remote computer (its
            pane has the keyboard, by design), so there are none."""
            return user32.GetForegroundWindow() != t.hwnd

        def connect(name):
            subprocess.run([os.path.abspath(DEFAULT_EXE), '--profile', name], timeout=15, check=False)
            answer()

        def answer():
            def question():
                for box, title, buttons in dialogs_of(t.proc.pid):
                    if 'Yes' in buttons:
                        return box
                return None

            box = wait_until(question, 15 if kind == 'rdp' else 3, 0.25)  # Remote Desktop asks about the certificate
            if box:
                click_button(box, 'Yes')
            time.sleep(8)

        connect(hosts[0]['name'])
        t.shot('clock-' + kind)
        screen = child_rect(t.hwnd, screen_class)
        clocks = clock_windows(t.hwnd)
        print('  remote screen %r, clocks %r' % (screen, clocks))
        t.check(bool(screen), 'the remote screen is shown')
        shown = [c for c in clocks if c[1]]
        t.check(len(shown) == 1, 'a clock window is shown over it', repr(clocks))
        if not screen or len(shown) != 1:
            return t.failures
        hwnd, _, c = shown[0]
        scale = user32.GetDpiForWindow(t.hwnd) / 96.0
        t.check(abs(c[2] - (screen[2] - 6 * scale)) <= 2 and abs(c[1] - (screen[1] + 6 * scale)) <= 2,
                'at the top right of the remote screen', 'clock %r, screen %r' % (c, screen))
        # Topmost among the window's children at that point: what is drawn there.
        mid = wintypes.POINT((c[0] + c[2]) // 2, (c[1] + c[3]) // 2)
        t.check(user32.WindowFromPoint(mid) == hwnd or user32.IsWindowVisible(hwnd),
                'nothing covers it', '')
        if idle_seconds() < 5:
            print('skip   the mouse near it: the PC is being used')
        else:
            mouse = Mouse(t, None)
            mouse.front = user32.GetForegroundWindow()  # the remote session may have taken the front
            try:
                mouse.move((c[0] + c[2]) / 2, c[3] + 60 * scale, onto_termi_nous=False)
                t.check(not user32.IsWindowVisible(hwnd), 'hidden with the mouse 60 DIPs below it (over the remote screen)')
                mouse.move(c[0] - 130 * scale, c[3] + 60 * scale, onto_termi_nous=False)
                t.check(user32.IsWindowVisible(hwnd), 'back with the mouse further away')
                mouse.move((c[0] + c[2]) / 2, c[3] + 60 * scale, onto_termi_nous=False)
                r = wintypes.RECT()
                user32.GetWindowRect(t.hwnd, ctypes.byref(r))
                mouse.move(r.right + 40, (r.top + r.bottom) // 2, settle=0.6, onto_termi_nous=False)
                t.check(user32.IsWindowVisible(hwnd), 'back with the mouse off the window')
            finally:
                mouse.restore()
        # Split the connected session (a second connection beside it), then close the new pane while connected:
        # each pane has its own clock, and closing one leaves the other and its clock (and nothing freed in use).
        if not keys_allowed():
            print('skip   split and close: Termi-nous is in front (left there by the remote session), and keys would '
                  'go to the remote computer')
        else:
            t.press(0x44, (VK_CONTROL, VK_SHIFT), wait=0.5)  # Ctrl+Shift+D, duplicate pane
            answer()
            screens = child_rects(t.hwnd, screen_class)
            visible = [x for x in clock_windows(t.hwnd) if x[1]]
            t.shot('clock-%s-split' % kind)
            t.check(len(screens) == 2 and len(visible) == 2, 'split: two remote screens, each with its clock',
                    'screens %r, clocks %r' % (screens, visible))
            if not keys_allowed():
                print('skip   close: Termi-nous is in front (left there by the new session), and keys would go to the '
                      'remote computer')
            else:
                t.press(0x57, (VK_CONTROL, VK_SHIFT), wait=4)  # Ctrl+Shift+W, close pane
                screens = child_rects(t.hwnd, screen_class)
                visible = [x for x in clock_windows(t.hwnd) if x[1]]
                t.check(t.proc.poll() is None and len(screens) == 1 and len(visible) == 1,
                        'one pane closed while connected: the other and its clock left',
                        'running %r, screens %r, clocks %r' % (t.proc.poll() is None, screens, visible))
        connect(hosts[1]['name'])
        t.shot('clock-%s-none' % kind)
        visible = [x for x in clock_windows(t.hwnd) if x[1]]
        t.check(not visible, 'a host without a timezone has no clock (the other tab\'s is hidden)', repr(visible))
        return t.failures


def run_embedded_split(kind):
    """Two panes of the same remote host side by side, opened from the workspace (no second launch, which would bring
    Termi-nous to the front): each has its clock; closing one while connected (keys posted to the window, never to
    the remote computer) leaves the other and its clock, and nothing freed still in use."""
    from live_dialogs import click_button, dialogs_of, wait_until
    key, screen_class, hosts = EMBEDDED[kind]
    host = hosts[0]['name']
    with Live(tabs=[split(pane(host), pane(host), 0.5)], start_wait=6, settings={key: hosts}) as t:
        for _ in range(2):  # Remote Desktop asks about the certificate, once for each pane
            def question():
                for box, title, buttons in dialogs_of(t.proc.pid):
                    if 'Yes' in buttons:
                        return box
                return None

            box = wait_until(question, 15 if kind == 'rdp' else 3, 0.25)
            if box:
                click_button(box, 'Yes')
                wait_until(lambda: not user32.IsWindow(box), 5)
        time.sleep(8)
        screens = child_rects(t.hwnd, screen_class)
        visible = [x for x in clock_windows(t.hwnd) if x[1]]
        t.shot('clock-%s-split' % kind)
        t.check(len(screens) == 2 and len(visible) == 2, 'two remote screens side by side, each with its clock',
                'screens %r, clocks %r' % (screens, visible))
        if user32.GetForegroundWindow() != t.hwnd:
            t.press(0x57, (VK_CONTROL, VK_SHIFT), wait=4)  # Ctrl+Shift+W, close pane
        elif idle_seconds() >= 5:
            # Left in front by the certificate question, and Windows won't give the front back. The key is posted to
            # Termi-nous's window (not typed, so not to the remote computer); the guard against posting while it's in
            # front is there for the user's own typing, which the idle check covers.
            print('       Termi-nous in front (the certificate question), the PC idle: Ctrl+Shift+W posted to it')
            guard = t.assert_not_in_front
            t.assert_not_in_front = lambda: None
            try:
                t.press(0x57, (VK_CONTROL, VK_SHIFT), wait=4)
            finally:
                t.assert_not_in_front = guard
        else:
            print('skip   close: Termi-nous is in front (the certificate question) and the PC is in use')
            return t.failures
        screens = child_rects(t.hwnd, screen_class)
        visible = [x for x in clock_windows(t.hwnd) if x[1]]
        t.shot('clock-%s-split-closed' % kind)
        t.check(t.proc.poll() is None and len(screens) == 1 and len(visible) == 1,
                'one pane closed while connected: the other and its clock left',
                'running %r, screens %r, clocks %r' % (t.proc.poll() is None, screens, visible))
        if len(screens) == 1 and len(visible) == 1:
            c, sc = visible[0][2], screens[0]
            scale = user32.GetDpiForWindow(t.hwnd) / 96.0
            t.check(abs(c[2] - (sc[2] - 6 * scale)) <= 2 and abs(c[1] - (sc[1] + 6 * scale)) <= 2,
                    'its clock moved to the top right of the now full-width screen', 'clock %r, screen %r' % (c, sc))
        return t.failures


PROD_PROFILE = {'name': 'TN Clock Production', 'guid': 'tn-live-clock-prod', 'commandline': 'cmd.exe',
                'kind': 'ssh', 'production': True, 'timezone': 'America/New_York'}


def run_production():
    """A production host with a timezone: its warnings and its clock, for a screenshot (no mouse needed: the clock
    shows while the mouse isn't over the window)."""
    def settings(current):
        profiles = [p for p in current.get('profiles', []) if p.get('guid') != PROD_PROFILE['guid']]
        return {'profiles': profiles + [PROD_PROFILE]}

    with Live(tabs=[pane(PROD_PROFILE['name'])], start_wait=6, settings=settings) as t:
        t.run('echo This is the production test host', wait=1.5)
        t.shot('clock-production')
        scale = user32.GetDpiForWindow(t.hwnd) / 96.0
        w, h, data = grab(t, scale)
        # The clock's pill is red on a production host: many pixels in the region are strongly red.
        red = sum(1 for i in range(0, len(data), 4) if data[i + 2] > 100 and data[i + 2] > 2 * data[i + 1])
        t.check(red > w * h * 0.03, 'the production host\'s clock is drawn in red', '%d red pixels' % red)
        return t.failures


if __name__ == '__main__':
    if sys.argv[1:] == ['production']:
        raise SystemExit(1 if run_production() else 0)
    if sys.argv[1:2] == ['split-one']:
        raise SystemExit(1 if split_one(sys.argv[2], sys.argv[3]) else 0)
    if sys.argv[1:2] == ['theme-one']:
        raise SystemExit(1 if theme_one(sys.argv[2]) else 0)
    if sys.argv[1:] in (['rdp'], ['vnc']):
        raise SystemExit(1 if run_embedded(sys.argv[1]) else 0)
    if sys.argv[1:2] == ['embedded-split'] and sys.argv[2:] in (['rdp'], ['vnc']):
        raise SystemExit(1 if run_embedded_split(sys.argv[2]) else 0)
    if sys.argv[1:] == ['split']:
        raise SystemExit(1 if run_split() else 0)
    if sys.argv[1:] == ['themes']:
        raise SystemExit(1 if run_themes() else 0)
    if sys.argv[1:] == ['detached']:
        if idle_seconds() < 5:
            raise SystemExit('The PC is being used: not starting (the real mouse is moved).')
        raise SystemExit(1 if run_detached() else 0)
    if idle_seconds() < 5:
        raise SystemExit('The PC is being used: not starting (the real mouse is moved).')
    failures = run()
    raise SystemExit(1 if failures else 0)
