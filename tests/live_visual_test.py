# Live visual test: an AI agent's input box stays on screen in the running program through the text sizes and
# scrolling. In Python rather than PowerShell (live_visual_test.ps1), as Windows Defender's script scanning (AMSI)
# blocks a PowerShell script that sends keys, captures the screen and calls Win32 as malicious.
#
# Starts Termi-nous, runs the stand-in agent (fake_agent.ps1) in its first pane, and after each Ctrl +, Ctrl -,
# Ctrl 0 and scroll, takes a screenshot of the window and looks for the box: its magenta line between cyan borders,
# with the bottom border above the bottom of the window. Screenshots of failures are kept in %TEMP% (as .bmp).
#
# What it needs and does:
#   - No Termi-nous running (only one runs at a time). Run it from a terminal outside Termi-nous.
#   - The panel is put on one monitor (--monitor, \\.\DISPLAY1 by default) and kept there, open and on top, so the
#     PC can be used on the others meanwhile: settings.json gets tabBarMonitor "terminal" and tabBarAutoHide off, and
#     workspace.json one tab on that monitor. Both are put back afterwards, byte for byte.
#   - Keys are posted to Termi-nous's window, not typed, so they can't go anywhere else and it needn't be in front.
#     Ctrl and Shift are set in the key state Termi-nous reads (GetKeyState), shared with it through
#     AttachThreadInput, and released after each key. If Termi-nous comes to the front (clicked), it stops, as the
#     real keyboard would then be mixed in.
#   - --keyboard types with the real keyboard instead (SendInput), checking before each key that Termi-nous is in
#     front and stopping if not.
#
#   python tests\live_visual_test.py [--exe path\to\Termi-nous.exe] [--max-zoom 12] [--monitor \\.\DISPLAY1] [--keyboard]
import argparse
import ctypes
import json
import os
import struct
import subprocess
import sys
import time
from ctypes import wintypes

user32 = ctypes.WinDLL('user32', use_last_error=True)
gdi32 = ctypes.WinDLL('gdi32', use_last_error=True)
user32.SetProcessDPIAware()  # screen coordinates in real pixels

HERE = os.path.dirname(os.path.abspath(__file__))
parser = argparse.ArgumentParser()
parser.add_argument('--exe', default=os.path.join(HERE, '..', 'out', 'build', 'windows-x64-release', 'Termi-nous.exe'))
parser.add_argument('--max-zoom', type=int, default=12)
parser.add_argument('--monitor', default=r'\\.\DISPLAY1')
parser.add_argument('--keyboard', action='store_true')
args = parser.parse_args()
exe = os.path.abspath(args.exe)
agent = os.path.join(HERE, 'fake_agent.ps1')

# --- Win32 -----------------------------------------------------------------------------------------------------------
user32.FindWindowW.restype = wintypes.HWND
user32.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
user32.GetForegroundWindow.restype = wintypes.HWND
user32.SetForegroundWindow.argtypes = [wintypes.HWND]
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.GetDC.restype = wintypes.HDC
user32.GetDC.argtypes = [wintypes.HWND]
user32.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]
gdi32.CreateCompatibleDC.restype = wintypes.HDC
gdi32.CreateCompatibleDC.argtypes = [wintypes.HDC]
gdi32.CreateCompatibleBitmap.restype = wintypes.HBITMAP
gdi32.CreateCompatibleBitmap.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int]
gdi32.SelectObject.restype = wintypes.HGDIOBJ
gdi32.SelectObject.argtypes = [wintypes.HDC, wintypes.HGDIOBJ]
gdi32.BitBlt.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                         wintypes.HDC, ctypes.c_int, ctypes.c_int, wintypes.DWORD]
gdi32.GetDIBits.argtypes = [wintypes.HDC, wintypes.HBITMAP, wintypes.UINT, wintypes.UINT, ctypes.c_void_p,
                            ctypes.c_void_p, wintypes.UINT]
gdi32.DeleteObject.argtypes = [wintypes.HGDIOBJ]
gdi32.DeleteDC.argtypes = [wintypes.HDC]

ULONG_PTR = ctypes.c_size_t


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [('wVk', wintypes.WORD), ('wScan', wintypes.WORD), ('dwFlags', wintypes.DWORD),
                ('time', wintypes.DWORD), ('dwExtraInfo', ULONG_PTR)]


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [('dx', wintypes.LONG), ('dy', wintypes.LONG), ('mouseData', wintypes.DWORD),
                ('dwFlags', wintypes.DWORD), ('time', wintypes.DWORD), ('dwExtraInfo', ULONG_PTR)]


class INPUTUNION(ctypes.Union):
    _fields_ = [('ki', KEYBDINPUT), ('mi', MOUSEINPUT)]


class INPUT(ctypes.Structure):
    _fields_ = [('type', wintypes.DWORD), ('u', INPUTUNION)]


user32.SendInput.argtypes = [wintypes.UINT, ctypes.POINTER(INPUT), ctypes.c_int]

KEYEVENTF_EXTENDEDKEY, KEYEVENTF_KEYUP, KEYEVENTF_UNICODE = 0x1, 0x2, 0x4
VK_BACK, VK_RETURN, VK_SHIFT, VK_CONTROL, VK_ESCAPE, VK_PRIOR = 0x08, 0x0D, 0x10, 0x11, 0x1B, 0x21
VK_OEM_PLUS, VK_OEM_MINUS, VK_0 = 0xBB, 0xBD, 0x30
EXTENDED = {VK_PRIOR}


def _key(vk=0, scan=0, flags=0):
    i = INPUT()
    i.type = 1  # INPUT_KEYBOARD
    i.u.ki = KEYBDINPUT(vk, scan, flags | (KEYEVENTF_EXTENDEDKEY if vk in EXTENDED else 0), 0, 0)
    return i


def _send(inputs):
    arr = (INPUT * len(inputs))(*inputs)
    if user32.SendInput(len(inputs), arr, ctypes.sizeof(INPUT)) != len(inputs):
        raise RuntimeError('SendInput failed (%d)' % ctypes.get_last_error())


user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.AttachThreadInput.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.BOOL]
user32.GetKeyboardState.argtypes = [ctypes.c_void_p]
user32.SetKeyboardState.argtypes = [ctypes.c_void_p]
user32.MapVirtualKeyW.restype = wintypes.UINT
user32.MapVirtualKeyW.argtypes = [wintypes.UINT, wintypes.UINT]
kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
WM_KEYDOWN, WM_KEYUP, WM_CHAR, WM_CLOSE = 0x0100, 0x0101, 0x0102, 0x0010

hwnd = None
attached_to = 0  # Termi-nous's GUI thread, while this thread shares its input state (posted keys)


def assert_in_front():
    if user32.GetForegroundWindow() != hwnd:
        raise RuntimeError('Another window came to the front (the PC is in use?): stopping before typing into it.')


def assert_not_in_front():
    if user32.GetForegroundWindow() == hwnd:
        raise RuntimeError('Termi-nous came to the front (clicked?): stopping, as real keys would be mixed in.')


def _set_mods(mods, down):
    """Ctrl/Shift as Termi-nous's GetKeyState sees them (the key state shared through AttachThreadInput)."""
    state = (ctypes.c_ubyte * 256)()
    user32.GetKeyboardState(state)
    for m in mods:
        state[m] = 0x80 if down else 0
        side = {VK_CONTROL: (0xA2, 0xA3), VK_SHIFT: (0xA0, 0xA1)}[m]
        for s in side:
            state[s] = 0x80 if down and s == side[0] else 0
    if not user32.SetKeyboardState(state):
        raise RuntimeError('SetKeyboardState failed (%d)' % ctypes.get_last_error())


def _key_lparam(vk, up):
    scan = user32.MapVirtualKeyW(vk, 0)  # MAPVK_VK_TO_VSC
    lp = 1 | (scan << 16) | ((1 << 24) if vk in EXTENDED else 0)
    return lp | (0xC0000000 if up else 0)


def send_text(text):
    for ch in text:
        if args.keyboard:
            assert_in_front()
            _send([_key(0, ord(ch), KEYEVENTF_UNICODE), _key(0, ord(ch), KEYEVENTF_UNICODE | KEYEVENTF_KEYUP)])
        else:
            assert_not_in_front()
            user32.PostMessageW(hwnd, WM_CHAR, ord(ch), 1)
        time.sleep(0.005)


def press(vk, mods=(), wait=0.6):
    """One key with modifiers held (e.g. press(VK_OEM_PLUS, [VK_CONTROL]))."""
    if args.keyboard:
        assert_in_front()
        seq = [_key(m) for m in mods] + [_key(vk), _key(vk, 0, KEYEVENTF_KEYUP)]
        seq += [_key(m, 0, KEYEVENTF_KEYUP) for m in reversed(mods)]
        _send(seq)
    else:
        assert_not_in_front()
        _set_mods(mods, True)
        try:
            # Through Termi-nous's message loop, as typed keys are (TranslateMessage makes the WM_CHAR, if any).
            user32.PostMessageW(hwnd, WM_KEYDOWN, vk, _key_lparam(vk, False))
            user32.PostMessageW(hwnd, WM_KEYUP, vk, _key_lparam(vk, True))
            time.sleep(0.15)  # read while the modifiers are still down
        finally:
            _set_mods(mods, False)
    time.sleep(wait)


# --- Screenshots -----------------------------------------------------------------------------------------------------
def screenshot():
    """The window's client area as (width, height, BGRA bytes top-down). It must be in front and not covered."""
    r = wintypes.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(r))
    p = wintypes.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(p))
    w, h = max(1, r.right), max(1, r.bottom)
    screen = user32.GetDC(None)
    mem = gdi32.CreateCompatibleDC(screen)
    bmp = gdi32.CreateCompatibleBitmap(screen, w, h)
    old = gdi32.SelectObject(mem, bmp)
    gdi32.BitBlt(mem, 0, 0, w, h, screen, p.x, p.y, 0x00CC0020)  # SRCCOPY
    gdi32.SelectObject(mem, old)
    header = struct.pack('<IiiHHIIiiII', 40, w, -h, 1, 32, 0, 0, 0, 0, 0, 0)  # BITMAPINFOHEADER, top-down
    info = ctypes.create_string_buffer(header, 40 + 16)
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mem, bmp, 0, h, buf, info, 0)  # DIB_RGB_COLORS
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(None, screen)
    return w, h, buf.raw


def save_bmp(path, w, h, data):
    size = 54 + len(data)
    with open(path, 'wb') as f:
        f.write(b'BM' + struct.pack('<IHHI', size, 0, 0, 54))
        f.write(struct.pack('<IiiHHIIiiII', 40, w, -h, 1, 32, 0, len(data), 2835, 2835, 0, 0))
        f.write(data)


def colour_rows(w, h, data, r, g, b):
    """Rows where at least a quarter of the sampled pixels (every 4th) are near a colour. Tolerant, for opacity and
    backdrops that tint the window."""
    rows = []
    samples = max(1, w // 4)
    stride = w * 4
    for y in range(h):
        base = y * stride
        hits = 0
        for x in range(0, w, 4):
            i = base + x * 4
            if abs(data[i + 2] - r) < 70 and abs(data[i + 1] - g) < 70 and abs(data[i] - b) < 70:
                hits += 1
        if hits * 4 >= samples:
            rows.append(y)
    return rows


checks = 0
failures = 0


def test_box_shown(what):
    """The box is on screen: a magenta band (the line typed on), cyan just above and just below it, all inside the
    window, the bottom border ending at least a pixel above the window's bottom."""
    global checks, failures
    checks += 1
    time.sleep(0.4)  # the agent redraws after the resize reaches it
    w, h, data = screenshot()
    magenta = colour_rows(w, h, data, 255, 0, 255)
    cyan = colour_rows(w, h, data, 0, 255, 255)
    problem = None
    band = 0
    if not magenta:
        problem = 'the line typed on (magenta) is not on screen'
    else:
        # The bottom-most band: the box last drawn. Fragments of earlier boxes, re-wrapped when the width changed, can
        # be left higher up in the conversation (as in other terminals); they aren't the box.
        bottom = magenta[-1]
        top = bottom
        while top - 1 in magenta:
            top -= 1
        band = bottom - top + 1
        above = [y for y in cyan if top - 3 * band <= y < top]
        below = [y for y in cyan if bottom < y <= bottom + 3 * band]
        if not above:
            problem = "the box's top border (cyan) is not on screen"
        elif not below:
            problem = "the box's bottom border (cyan) is not on screen"
        elif below[-1] >= h - 1:
            problem = "the box's bottom border runs off the bottom of the window"
        elif magenta[0] < top or (cyan and cyan[0] < above[0]):
            # Copies of earlier boxes above it, which the pseudoconsole re-wraps into bars across the screen.
            problem = 'pieces of earlier boxes are left above the box'
    if problem:
        failures += 1
        path = os.path.join(os.environ['TEMP'], 'tn-live-visual-fail-%d.bmp' % checks)
        save_bmp(path, w, h, data)
        print('FAILED %s: %s (screenshot %s)' % (what, problem, path), flush=True)
    else:
        print('ok     %s (line %d px high)' % (what, band), flush=True)
    return band if not problem else None


# --- The test --------------------------------------------------------------------------------------------------------
if subprocess.run(['tasklist', '/FI', 'IMAGENAME eq Termi-nous.exe', '/NH'], capture_output=True,
                  text=True).stdout.find('Termi-nous.exe') >= 0:
    sys.exit('Termi-nous is running. Close it first (only one runs at a time) and run this from another terminal.')

data_dir = os.path.join(os.environ['APPDATA'], 'Termi-nous')
settings_path = os.path.join(data_dir, 'settings.json')
workspace = os.path.join(data_dir, 'workspace.json')
saved = {}  # path -> its bytes before the run, or None if it wasn't there
proc = None
CTRL, SHIFT = [VK_CONTROL], [VK_SHIFT]

user32.MonitorFromWindow.restype = wintypes.HMONITOR
user32.MonitorFromWindow.argtypes = [wintypes.HWND, wintypes.DWORD]


class MONITORINFOEXW(ctypes.Structure):
    _fields_ = [('cbSize', wintypes.DWORD), ('rcMonitor', wintypes.RECT), ('rcWork', wintypes.RECT),
                ('dwFlags', wintypes.DWORD), ('szDevice', wintypes.WCHAR * 32)]


user32.GetMonitorInfoW.argtypes = [wintypes.HMONITOR, ctypes.POINTER(MONITORINFOEXW)]


def monitor_of(window):
    mi = MONITORINFOEXW()
    mi.cbSize = ctypes.sizeof(mi)
    user32.GetMonitorInfoW(user32.MonitorFromWindow(window, 2), ctypes.byref(mi))  # MONITOR_DEFAULTTONEAREST
    return mi.szDevice


def press_many(vk, mods, times):
    """Several of a key at once, as Ctrl and a fast wheel make."""
    if args.keyboard:
        for _ in range(times):
            press(vk, mods, 0.0)
        return
    assert_not_in_front()
    _set_mods(mods, True)
    try:
        for _ in range(times):
            user32.PostMessageW(hwnd, WM_KEYDOWN, vk, _key_lparam(vk, False))
            user32.PostMessageW(hwnd, WM_KEYUP, vk, _key_lparam(vk, True))
        time.sleep(0.3)
    finally:
        _set_mods(mods, False)


try:
    for path in (settings_path, workspace):
        saved[path] = open(path, 'rb').read() if os.path.exists(path) else None
    # The panel pinned to the monitor, open and on top whether or not it has the focus.
    settings = json.loads(saved[settings_path] or b'{}')
    settings['tabBarMonitor'] = 'terminal'
    settings['tabBarAutoHide'] = False
    settings['restoreSession'] = True
    with open(settings_path, 'w', encoding='utf-8') as f:
        json.dump(settings, f, indent=2)
    profile = settings.get('defaultProfile') or 'Windows PowerShell'
    with open(workspace, 'w', encoding='utf-8') as f:
        json.dump({'activeTab': 0, 'monitor': args.monitor,
                   'tabs': [{'title': '', 'category': 'local', 'broadcast': False,
                             'tree': {'type': 'pane', 'profile': profile, 'cwd': HERE}}]}, f, indent=2)

    previous = user32.GetForegroundWindow()
    proc = subprocess.Popen([exe], cwd=os.path.dirname(exe))
    for _ in range(100):
        time.sleep(0.1)
        hwnd = user32.FindWindowW('TermiNousWindowClass', None)
        if hwnd:
            break
    if not hwnd:
        raise RuntimeError("Termi-nous's window did not appear.")
    time.sleep(3)  # the panel slides in and the shell starts
    if monitor_of(hwnd) != args.monitor:
        raise RuntimeError('the panel is on %s, not %s' % (monitor_of(hwnd), args.monitor))
    if args.keyboard:
        user32.SetForegroundWindow(hwnd)
        time.sleep(0.5)
        assert_in_front()
    else:
        if user32.GetForegroundWindow() == hwnd and previous:
            user32.SetForegroundWindow(previous)  # back to where the user was; the panel stays open
            time.sleep(0.5)
        thread = user32.GetWindowThreadProcessId(hwnd, None)
        if not user32.AttachThreadInput(kernel32.GetCurrentThreadId(), thread, True):
            raise RuntimeError('AttachThreadInput failed (%d)' % ctypes.get_last_error())
        attached_to = thread
    print('panel on %s, %s' % (args.monitor, 'real keyboard' if args.keyboard else 'keys posted to it'), flush=True)

    send_text('powershell -NoProfile -ExecutionPolicy Bypass -File "%s"' % agent)
    press(VK_RETURN, wait=3)
    test_box_shown('agent started')
    send_text('hello')

    # The text size has to change, too: the box's line (a row of text) taller after each Ctrl +, shorter after each
    # Ctrl -. Otherwise the keys didn't work as Ctrl ones (and were typed into the agent instead).
    def check_size(what, height, previous, bigger):
        global checks, failures
        checks += 1
        if height is not None and previous is not None and not (height > previous if bigger else height < previous):
            failures += 1
            print('FAILED %s: the text size did not change (line %d px high, %d before)' % (what, height, previous),
                  flush=True)

    normal = previous = test_box_shown('typed')
    for z in range(1, args.max_zoom + 1):
        press(VK_OEM_PLUS, CTRL, 0.3)
        height = test_box_shown('Ctrl + (%d)' % z)
        check_size('Ctrl + (%d)' % z, height, previous, True)
        previous = height
    for z in range(args.max_zoom - 1, -7, -1):
        press(VK_OEM_MINUS, CTRL, 0.3)
        height = test_box_shown('Ctrl - (to %d)' % z)
        check_size('Ctrl - (to %d)' % z, height, previous, False)
        previous = height
    press(VK_0, CTRL)
    height = test_box_shown('Ctrl 0')
    checks += 1
    if height is not None and normal is not None and height != normal:
        failures += 1
        print('FAILED Ctrl 0: line %d px high, not %d as at first' % (height, normal), flush=True)

    press_many(VK_OEM_PLUS, CTRL, 6)
    test_box_shown('six Ctrl + at once')
    press(VK_0, CTRL)

    # Scrolled up a few pages, then typing: back at the bottom with the box.
    press_many(VK_PRIOR, SHIFT, 3)
    press(VK_OEM_PLUS, CTRL, 0.1)
    press(VK_OEM_PLUS, CTRL, 0.3)
    send_text('x')
    test_box_shown('scrolled up, zoomed, then typed')
    press(VK_BACK, wait=0.1)
    press(VK_0, CTRL)
    test_box_shown('text size back to normal')

    press(VK_ESCAPE, wait=0.5)  # the agent quits
except Exception as e:
    failures += 1
    print('ERROR: %s' % e, flush=True)
finally:
    if attached_to:
        try:
            _set_mods([VK_CONTROL, VK_SHIFT], False)
        finally:
            user32.AttachThreadInput(kernel32.GetCurrentThreadId(), attached_to, False)
    if hwnd:
        user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
    if proc:
        try:
            proc.wait(5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(5)
    for path, data in saved.items():  # as they were, byte for byte (Termi-nous saves both as it closes)
        if data is None:
            if os.path.exists(path):
                os.remove(path)
        else:
            with open(path, 'wb') as f:
                f.write(data)

print('%d checks, %d failed' % (checks, failures))
sys.exit(1 if failures else 0)
