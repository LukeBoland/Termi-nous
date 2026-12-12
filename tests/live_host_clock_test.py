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
import ctypes
import sys
import time
from ctypes import wintypes

from live_harness import Live, pane, user32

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

    def __init__(self, t):
        self.t = t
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
            if under != self.t.hwnd:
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


def region(t, scale):
    """The top right of the pane's terminal area, in screen pixels: (left, top, width, height)."""
    x0, y0, w, h = client_origin(t.hwnd)
    width, height = int(460 * scale), int(74 * scale)  # the clock is 48 DIPs high, 6 in from the edges
    return x0 + w - width - int(4 * scale), y0 + int(26 * scale), width, height


def grab(t, scale):
    from live_harness import screenshot_rect
    return screenshot_rect(*region(t, scale))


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
    if idle_seconds() < 5:
        raise SystemExit('The PC is being used: not starting (the real mouse is moved).')
    failures = run()
    raise SystemExit(1 if failures else 0)
