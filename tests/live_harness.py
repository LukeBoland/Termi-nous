# What the live tests share: Termi-nous started on one monitor and driven there while the PC is used on the others,
# keys posted to its window, screenshots of it, and settings.json and workspace.json put back afterwards.
#
# In Python rather than PowerShell, as Windows Defender's script scanning (AMSI) blocks a PowerShell script that sends
# keys, captures the screen and calls Win32 as malicious.
#
#   - No Termi-nous may be running (only one runs at a time). Run tests from a terminal outside Termi-nous.
#   - The panel is put on one monitor (\\.\DISPLAY1 by default) and kept there, open and on top: settings.json gets
#     tabBarMonitor "terminal" and tabBarAutoHide off, and workspace.json the tabs the test asks for, on that monitor.
#     Both are put back afterwards, byte for byte.
#   - Keys are posted to Termi-nous's window, not typed, so they can't go anywhere else and it needn't be in front.
#     Ctrl and Shift are set in the key state Termi-nous reads (GetKeyState), shared with it through AttachThreadInput,
#     and released after each key. If Termi-nous comes to the front (clicked), the test stops, as the real keyboard
#     would then be mixed in.
#   - keyboard=True types with the real keyboard instead (SendInput), checking before each key that Termi-nous is in
#     front and stopping if not.
import ctypes
import glob
import json
import os
import shutil
import struct
import subprocess
import tempfile
import time
import zlib
from ctypes import wintypes

user32 = ctypes.WinDLL('user32', use_last_error=True)
gdi32 = ctypes.WinDLL('gdi32', use_last_error=True)
kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
user32.SetProcessDPIAware()  # screen coordinates in real pixels

HERE = os.path.dirname(os.path.abspath(__file__))
# TN_LIVE_EXE runs the tests on another build, such as the AddressSanitizer one
# (out\build\windows-x64-asan\Termi-nous.exe), with ASAN_OPTIONS=log_path='C:/some/folder/asan' to keep its
# reports, as the program has no console. The quotes matter: ASAN_OPTIONS separates options with colons. From Git
# Bash, also set MSYS2_ENV_CONV_EXCL=ASAN_OPTIONS, or the path is rewritten.
# Not the user's error log. Emptied when a test starts.
ERROR_LOG = os.environ.setdefault('TN_ERROR_LOG', os.path.join(os.environ['TEMP'], 'tn-live-errors.log'))
if os.path.exists(ERROR_LOG):
    os.remove(ERROR_LOG)
DEFAULT_EXE = os.environ.get('TN_LIVE_EXE') or os.path.join(HERE, '..', 'out', 'build', 'windows-x64-release',
                                                            'Termi-nous.exe')
# How long posted keys' modifiers stay down (seconds): Termi-nous reads them with GetKeyState as it takes the key from
# its queue, so a build that is slow to get there (AddressSanitizer, with sessions flooding) needs them held longer.
MOD_HOLD = float(os.environ.get('TN_LIVE_MOD_HOLD') or 0.15)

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
user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.AttachThreadInput.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.BOOL]
user32.GetKeyboardState.argtypes = [ctypes.c_void_p]
user32.SetKeyboardState.argtypes = [ctypes.c_void_p]
user32.SendMessageTimeoutW.restype = ctypes.c_ssize_t
user32.SendMessageTimeoutW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM, wintypes.UINT,
                                       wintypes.UINT, ctypes.POINTER(ctypes.c_size_t)]
user32.MapVirtualKeyW.restype = wintypes.UINT
user32.MapVirtualKeyW.argtypes = [wintypes.UINT, wintypes.UINT]
user32.MonitorFromWindow.restype = wintypes.HMONITOR
user32.MonitorFromWindow.argtypes = [wintypes.HWND, wintypes.DWORD]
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


class MONITORINFOEXW(ctypes.Structure):
    _fields_ = [('cbSize', wintypes.DWORD), ('rcMonitor', wintypes.RECT), ('rcWork', wintypes.RECT),
                ('dwFlags', wintypes.DWORD), ('szDevice', wintypes.WCHAR * 32)]


user32.SendInput.argtypes = [wintypes.UINT, ctypes.POINTER(INPUT), ctypes.c_int]
user32.GetMonitorInfoW.argtypes = [wintypes.HMONITOR, ctypes.POINTER(MONITORINFOEXW)]

KEYEVENTF_EXTENDEDKEY, KEYEVENTF_KEYUP, KEYEVENTF_UNICODE = 0x1, 0x2, 0x4
VK_BACK, VK_RETURN, VK_SHIFT, VK_CONTROL, VK_MENU, VK_ESCAPE, VK_PRIOR, VK_NEXT = 0x08, 0x0D, 0x10, 0x11, 0x12, 0x1B, 0x21, 0x22
VK_TAB, VK_DOWN, VK_F1 = 0x09, 0x28, 0x70
VK_OEM_PLUS, VK_OEM_MINUS, VK_0 = 0xBB, 0xBD, 0x30
EXTENDED = {VK_PRIOR, VK_NEXT}
CTRL, SHIFT, CTRL_ALT = [VK_CONTROL], [VK_SHIFT], [VK_CONTROL, VK_MENU]
WM_KEYDOWN, WM_KEYUP, WM_CHAR, WM_CLOSE = 0x0100, 0x0101, 0x0102, 0x0010


def _key(vk=0, scan=0, flags=0):
    i = INPUT()
    i.type = 1  # INPUT_KEYBOARD
    i.u.ki = KEYBDINPUT(vk, scan, flags | (KEYEVENTF_EXTENDEDKEY if vk in EXTENDED else 0), 0, 0)
    return i


def _send(inputs):
    arr = (INPUT * len(inputs))(*inputs)
    if user32.SendInput(len(inputs), arr, ctypes.sizeof(INPUT)) != len(inputs):
        raise RuntimeError('SendInput failed (%d)' % ctypes.get_last_error())


def _key_lparam(vk, up):
    scan = user32.MapVirtualKeyW(vk, 0)  # MAPVK_VK_TO_VSC
    lp = 1 | (scan << 16) | ((1 << 24) if vk in EXTENDED else 0)
    return lp | (0xC0000000 if up else 0)


_first_foreground = user32.GetForegroundWindow()  # the terminal the test was started from, as a rule


def _window_title(hwnd):
    if not hwnd or not user32.IsWindow(hwnd):
        return '(no window)'
    buf = ctypes.create_unicode_buffer(256)
    user32.GetWindowTextW(hwnd, buf, 256)
    return buf.value


def termi_nous_running():
    out = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq Termi-nous.exe', '/NH'], capture_output=True, text=True).stdout
    return 'Termi-nous.exe' in out


def to_front(hwnd):
    """Brings a window to the front. Windows refuses once a program just started has had its moment (a slow build is
    past it), but not for a thread whose input is attached to that of the window in front."""
    user32.SetForegroundWindow(hwnd)
    front = user32.GetForegroundWindow()
    if front and front != hwnd:
        me, thread = kernel32.GetCurrentThreadId(), user32.GetWindowThreadProcessId(front, None)
        if user32.AttachThreadInput(me, thread, True):
            user32.SetForegroundWindow(hwnd)
            user32.AttachThreadInput(me, thread, False)
    return user32.GetForegroundWindow() == hwnd


def press_button(box, button_id):
    """Presses a dialog's button by posting its WM_COMMAND, once the dialog is shown. A dialog can be found (by
    FindWindow) as soon as it is made, before it is shown, and a click posted then is lost."""
    for _ in range(50):
        if user32.IsWindowVisible(box):
            break
        time.sleep(0.1)
    time.sleep(0.2)
    user32.PostMessageW(box, 0x0111, button_id, user32.GetDlgItem(box, button_id))  # WM_COMMAND


def pane(profile, cwd=HERE):
    """A tab with one pane of a profile, for Live(tabs=...)."""
    return {'title': '', 'category': 'local', 'broadcast': False, 'tree': {'type': 'pane', 'profile': profile, 'cwd': cwd}}


def save_png(path, w, h, bgra):
    """A screenshot (BGRA rows, top-down) as a PNG, for looking at."""
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        row = bgra[y * w * 4:(y + 1) * w * 4]
        rgb = bytearray(w * 3)
        rgb[0::3] = row[2::4]
        rgb[1::3] = row[1::4]
        rgb[2::3] = row[0::4]
        raw += rgb

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xFFFFFFFF)

    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(bytes(raw), 6)) + chunk(b'IEND', b''))


def hosts_of(settings, plugin):
    """A plugin's hosts, from the records in "hostLookup", as its own list would have them; not those hidden from it."""
    out = []
    for r in settings.get('hostLookup') or []:
        parts = r.get('plugins', {}).get(plugin, [])
        if plugin in r.get('hiddenFrom', []):
            continue
        for part in parts if isinstance(parts, list) else [parts]:
            host = {'name': r['name'], 'host': r.get('host')}
            host.update({k: r[k] for k in ('production', 'timezone') if k in r})
            host.update(part)
            if 'url' in host:
                host['url'] = host['url'].replace('{host}', host.pop('host'))
            out.append(host)
    return out


class Live:
    """Termi-nous running on one monitor, for a test to drive:

        with Live(tabs=[pane('Ubuntu (WSL)')]) as t:
            t.send_text('ls'); t.press(VK_RETURN)
            t.shot('listed')
    """

    def __init__(self, tabs=None, exe=DEFAULT_EXE, monitor=r'\\.\DISPLAY1', keyboard=False, start_wait=3.0,
                 settings=None, keep=(), args=(), ready=True):
        """settings: values put into settings.json for the run (a dict, or a function of the user's settings giving
        one; it may change the defaults below). keep: more files to put back afterwards, as a test may change them (such as
        ~/.ssh/known_hosts). args: Termi-nous's command line. ready=False: don't wait for it to be ready on entering
        (to look at the loading screen); the test calls ready() itself."""
        self.exe = os.path.abspath(exe)
        self.monitor = monitor
        self.keyboard = keyboard
        self.tabs = tabs
        self.start_wait = start_wait
        self.extra_settings = settings
        self.keep = list(keep)
        self.args = list(args)
        self.wait_ready = ready
        self._is_ready = False
        self._previous = None
        self.hwnd = None
        self.proc = None
        self.attached_to = 0
        data_dir = os.path.join(os.environ['APPDATA'], 'Termi-nous')
        self.settings_path = os.path.join(data_dir, 'settings.json')
        self.workspace_path = os.path.join(data_dir, 'workspace.json')
        self.saved = {}  # path -> its bytes before the run, or None if it wasn't there
        self.checks = 0
        self.failures = 0

    # --- Starting and stopping ---------------------------------------------------------------------------------------
    def __enter__(self):
        if termi_nous_running():
            raise SystemExit('Termi-nous is running. Close it first (only one runs at a time) and run this from '
                             'another terminal.')
        try:
            self._start()
        except BaseException:
            self._stop()
            raise
        return self

    def __exit__(self, kind, value, tb):
        if kind is not None and not issubclass(kind, SystemExit):
            self.failures += 1
            print('ERROR: %s' % value, flush=True)
        self._stop()
        print('%d checks, %d failed' % (self.checks, self.failures), flush=True)
        return kind is not None and not issubclass(kind, SystemExit)  # reported; the exit code says it failed

    # Copies of the user's files on disk, from before and after each run: a run that is killed can't put them back (the
    # next one does), and what the user saves in the window of a test, taking it for their own, is still in "after".
    COPIES = os.path.join(tempfile.gettempdir(), 'tn-live-settings')
    UNFINISHED = os.path.join(COPIES, 'unfinished.json')

    @staticmethod
    def _put_back(saved):
        for path, data in saved.items():
            if data is None:
                if os.path.exists(path):
                    os.remove(path)
            else:
                with open(path, 'wb') as f:
                    f.write(data)

    def _copy(self, when, files):
        folder = os.path.join(self.COPIES, '%s-%d-%s' % (self.began, os.getpid(), when))
        os.makedirs(folder, exist_ok=True)
        copies = {}
        for i, (path, data) in enumerate(files.items()):
            copies[path] = None
            if data is not None:
                copies[path] = os.path.join(folder, '%d-%s' % (i, os.path.basename(path)))
                with open(copies[path], 'wb') as f:
                    f.write(data)
        return copies

    def _start(self):
        read = lambda path: open(path, 'rb').read() if os.path.exists(path) else None
        self.began = time.strftime('%Y%m%d-%H%M%S')
        os.makedirs(self.COPIES, exist_ok=True)
        if os.path.exists(self.UNFINISHED):
            print('the last run was cut short: putting the settings back as they were before it', flush=True)
            with open(self.UNFINISHED, encoding='utf-8') as f:
                self._put_back({path: copy and read(copy) for path, copy in json.load(f).items()})
            os.remove(self.UNFINISHED)
        for old in sorted(d for d in os.listdir(self.COPIES) if os.path.isdir(os.path.join(self.COPIES, d)))[:-60]:
            shutil.rmtree(os.path.join(self.COPIES, old), ignore_errors=True)
        saved = {path: read(path) for path in [self.settings_path, self.workspace_path] + self.keep}
        copies = self._copy('before', saved)
        with open(self.UNFINISHED, 'w', encoding='utf-8') as f:
            json.dump(copies, f)
        self.saved = saved
        self.host_copies = set(glob.glob(self._host_copies()))
        settings = json.loads(self.saved[self.settings_path] or b'{}')
        settings['tabBarMonitor'] = 'terminal'
        settings['tabBarAutoHide'] = False
        settings['restoreSession'] = True
        if callable(self.extra_settings):
            extra = self.extra_settings(settings)
        else:
            extra = self.extra_settings or {}
        # A test that gives hosts, in "hostLookup" or the plugins' lists of old, has those alone, without the user's.
        lists = ('hostLookup', 'hosts', 'tunnels', 'telnetHosts', 'ftpSites', 'rdpHosts', 'vncHosts', 'rconServers', 'webConsoles')
        if any(k in extra for k in lists):
            settings.update({k: [] for k in lists})
            settings['networkMap'] = None  # which has what was set for them too
            if isinstance(settings.get('cloud'), dict):
                settings['cloud'] = {k: v for k, v in settings['cloud'].items() if k != 'hosts'}
        settings.update(extra)
        with open(self.settings_path, 'w', encoding='utf-8') as f:
            json.dump(settings, f, indent=2)
        tabs = self.tabs or [pane(settings.get('defaultProfile') or 'Windows PowerShell')]
        with open(self.workspace_path, 'w', encoding='utf-8') as f:
            json.dump({'activeTab': 0, 'monitor': self.monitor, 'tabs': tabs}, f, indent=2)

        # Where the user was, to give the focus back to: the window in front when the test began, when the last run's
        # Termi-nous, closing, left none in front.
        previous = user32.GetForegroundWindow() or _first_foreground
        self.proc = subprocess.Popen([self.exe] + self.args, cwd=os.path.dirname(self.exe))
        for _ in range(100):
            time.sleep(0.1)
            self.hwnd = user32.FindWindowW('TermiNousWindowClass', None)
            if self.hwnd:
                break
        if not self.hwnd:
            raise RuntimeError("Termi-nous's window did not appear.")
        time.sleep(self.start_wait)  # the panel slides in and the shell starts
        self._previous = previous
        if self.wait_ready:
            self.ready()

    def ready(self):
        """Waits for Termi-nous to be ready (its plugins loaded, behind the loading screen, and its message loop
        running), checks the panel's monitor and gives the focus back. On entering, unless ready=False was given: then
        the test calls it, after looking at the loading screen."""
        if self._is_ready:
            return
        self._is_ready = True
        previous = self._previous
        self._wait_answering(self.hwnd, 120)
        # The panel goes to its monitor on its first ticks.
        deadline = time.time() + 5
        while self.monitor_of(self.hwnd) != self.monitor and time.time() < deadline:
            time.sleep(0.1)
        if self.monitor_of(self.hwnd) != self.monitor:
            raise RuntimeError('the panel is on %s, not %s' % (self.monitor_of(self.hwnd), self.monitor))
        if self.keyboard:
            to_front(self.hwnd)
            time.sleep(0.5)
            self.assert_in_front()
        else:
            thread = user32.GetWindowThreadProcessId(self.hwnd, None)
            if not user32.AttachThreadInput(kernel32.GetCurrentThreadId(), thread, True):
                raise RuntimeError('AttachThreadInput failed (%d)' % ctypes.get_last_error())
            self.attached_to = thread
            self.give_back_foreground()
        print('panel on %s, %s' % (self.monitor, 'real keyboard' if self.keyboard else 'keys posted to it'), flush=True)

    def _stop(self):
        if self.attached_to:
            try:
                self._set_mods([VK_CONTROL, VK_SHIFT, VK_MENU], False)
            finally:
                user32.AttachThreadInput(kernel32.GetCurrentThreadId(), self.attached_to, False)
                self.attached_to = 0
        if self.hwnd:
            user32.PostMessageW(self.hwnd, WM_CLOSE, 0, 0)
        if self.proc:
            try:
                self.proc.wait(25)  # it waits up to 20 s for AI servers to stop
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait(5)
        if self.saved:  # as they were, byte for byte (Termi-nous saves both as it closes)
            self._copy('after', {p: open(p, 'rb').read() if os.path.exists(p) else None for p in self.saved})
            self._put_back(self.saved)
            # Copies of a test's settings, from before its hosts were moved to one list.
            for path in set(glob.glob(self._host_copies())) - self.host_copies:
                os.remove(path)
            os.remove(self.UNFINISHED)

    def _host_copies(self):
        return os.path.join(glob.escape(os.path.dirname(self.settings_path)), 'settings.before-one-host-list-*.json')

    @staticmethod
    def monitor_of(window):
        mi = MONITORINFOEXW()
        mi.cbSize = ctypes.sizeof(mi)
        user32.GetMonitorInfoW(user32.MonitorFromWindow(window, 2), ctypes.byref(mi))  # MONITOR_DEFAULTTONEAREST
        return mi.szDevice

    def give_back_foreground(self):
        """If Termi-nous is in front (it started there, or a dialog of its own closed and Windows put its owner back
        in front), the window that was in front before is put back, so keys posted to it aren't mixed with real ones."""
        if self.keyboard or user32.GetForegroundWindow() != self.hwnd:
            return
        previous, thread = self._previous, self.attached_to
        # Back to where the user was; the panel stays open. Only once attached: Windows lets a program that
        # isn't in front move the foreground no other way, and a Termi-nous started straight after another
        # one closed comes up in front. The window in front when this run began may be gone, or be the last
        # run's Termi-nous, so the one in front when the test began is tried as well.
        tried = []
        for target in (previous, _first_foreground):
            if not target or target == self.hwnd or target in tried or not user32.IsWindow(target):
                continue
            tried.append(target)
            for attempt in range(3):
                if attempt == 0:
                    user32.SetForegroundWindow(target)
                else:
                    # Some windows (Windows Terminal, for one) refuse that; attached to their thread as well,
                    # and then by SwitchToThisWindow, they take it.
                    other = user32.GetWindowThreadProcessId(target, None)
                    joined = user32.AttachThreadInput(kernel32.GetCurrentThreadId(), other, True)
                    try:
                        user32.BringWindowToTop(target)
                        user32.SetForegroundWindow(target)
                        if attempt == 2:
                            user32.SwitchToThisWindow(target, True)
                    finally:
                        if joined:
                            user32.AttachThreadInput(kernel32.GetCurrentThreadId(), other, False)
                time.sleep(0.5)
                if user32.GetForegroundWindow() != self.hwnd:
                    break
            if user32.GetForegroundWindow() != self.hwnd:
                break
        if user32.GetForegroundWindow() == self.hwnd:
            names = ['%#x %r' % (w, _window_title(w)) for w in (previous, _first_foreground)]
            raise RuntimeError('Termi-nous is in front, and the focus could not be given back (to %s).'
                               % ', '.join(names))
        # Moving the focus away from Termi-nous's thread leaves the key state no longer shared with it, so
        # posted Ctrl+Shift+P arrived as "p": attached to it afresh.
        user32.AttachThreadInput(kernel32.GetCurrentThreadId(), thread, False)
        if not user32.AttachThreadInput(kernel32.GetCurrentThreadId(), thread, True):
            raise RuntimeError('AttachThreadInput failed again (%d)' % ctypes.get_last_error())

    # --- Keys --------------------------------------------------------------------------------------------------------
    def assert_in_front(self):
        if user32.GetForegroundWindow() != self.hwnd:
            raise RuntimeError('Another window (%s) came to the front (the PC is in use?): stopping before typing into it.'
                               % (ascii(_window_title(user32.GetForegroundWindow()))))

    def assert_not_in_front(self):
        if user32.GetForegroundWindow() == self.hwnd:
            raise RuntimeError('Termi-nous came to the front (clicked?): stopping, as real keys would be mixed in.')

    def _set_mods(self, mods, down):
        """Ctrl/Shift as Termi-nous's GetKeyState sees them (the key state shared through AttachThreadInput)."""
        state = (ctypes.c_ubyte * 256)()
        user32.GetKeyboardState(state)
        for m in mods:
            state[m] = 0x80 if down else 0
            side = {VK_CONTROL: (0xA2, 0xA3), VK_SHIFT: (0xA0, 0xA1), VK_MENU: (0xA4, 0xA5)}[m]
            for s in side:
                state[s] = 0x80 if down and s == side[0] else 0
        if not user32.SetKeyboardState(state):
            raise RuntimeError('SetKeyboardState failed (%d)' % ctypes.get_last_error())

    @staticmethod
    def _wait_answering(hwnd, seconds=30):
        """Until the window's thread answers a WM_NULL: it is taking messages from its queue again."""
        result = ctypes.c_size_t()
        if not user32.SendMessageTimeoutW(hwnd, 0, 0, 0, 0, int(seconds * 1000),
                                          ctypes.byref(result)):
            raise RuntimeError("Termi-nous didn't answer for %d s (%d)" % (seconds, ctypes.get_last_error()))

    def send_text(self, text):
        for ch in text:
            if self.keyboard:
                self.assert_in_front()
                _send([_key(0, ord(ch), KEYEVENTF_UNICODE), _key(0, ord(ch), KEYEVENTF_UNICODE | KEYEVENTF_KEYUP)])
            else:
                self.assert_not_in_front()
                user32.PostMessageW(self.hwnd, WM_CHAR, ord(ch), 1)
            time.sleep(0.005)

    def press(self, vk, mods=(), wait=0.6, to=None):
        """One key with modifiers held (e.g. press(VK_OEM_PLUS, CTRL))."""
        self.press_many(vk, mods, 1, wait, to)

    def press_many(self, vk, mods, times, wait=0.3, to=None):
        """Several of a key at once, as Ctrl and a fast wheel make. to: another of Termi-nous's windows to post
        them to, such as bar() while a section's menu is open."""
        if self.keyboard:
            self.assert_in_front()
            seq = [_key(m) for m in mods]
            for _ in range(times):
                seq += [_key(vk), _key(vk, 0, KEYEVENTF_KEYUP)]
            seq += [_key(m, 0, KEYEVENTF_KEYUP) for m in reversed(mods)]
            _send(seq)
        else:
            self.assert_not_in_front()
            target = to or self.hwnd
            # Termi-nous reads the modifiers with GetKeyState as it takes the key from its queue: if its thread is busy
            # (a first start, with the plugins' DLLs scanned, takes seconds), modifiers let go after a fixed time
            # were up again by then and Ctrl+Shift+P arrived as a plain "p". So: wait until it answers before holding
            # them, and hold them until it has taken the keys.
            if mods:
                self._wait_answering(target)
            self._set_mods(mods, True)
            try:
                # Through Termi-nous's message loop, as typed keys are (TranslateMessage makes the WM_CHAR, if any).
                for _ in range(times):
                    user32.PostMessageW(target, WM_KEYDOWN, vk, _key_lparam(vk, False))
                    user32.PostMessageW(target, WM_KEYUP, vk, _key_lparam(vk, True))
                if mods:
                    # A sent message is answered the next time the thread looks at its queue: twice per key, so the
                    # last key down has been handled by the second answer.
                    for _ in range(2 * times):
                        self._wait_answering(target)
                time.sleep(MOD_HOLD)  # read while the modifiers are still down
            finally:
                self._set_mods(mods, False)
        time.sleep(wait)

    def press_until(self, vk, mods, condition, wait=2.0, seconds=6.0):
        """A chord that opens something, pressed again (twice at most, and said so) if `condition` stays false: the
        modifiers of a posted chord are lost when the real keyboard is used at that moment."""
        for n in range(3):
            if n:
                print('       (chord pressed again)', flush=True)
                self.press(VK_ESCAPE)  # what the lost chord typed
            self.press(vk, mods, wait)
            end = time.time() + seconds
            while time.time() < end:
                value = condition()
                if value:
                    return value
                time.sleep(0.2)
        return None

    def run(self, command, wait=1.5):
        """A command typed at the prompt and Enter pressed."""
        self.send_text(command)
        self.press(VK_RETURN, wait=wait)

    @staticmethod
    def bar():
        """The tab bar's window, which a section's menu is drawn in and takes the keys while open."""
        return user32.FindWindowW('TermiNousTabBar', None)

    # --- Screenshots and checks --------------------------------------------------------------------------------------
    def screenshot(self, whole_monitor=False):
        """The window's client area, or its whole monitor, as (width, height, BGRA bytes top-down). The window must
        not be covered (it is on top)."""
        if whole_monitor:
            mi = MONITORINFOEXW()
            mi.cbSize = ctypes.sizeof(mi)
            user32.GetMonitorInfoW(user32.MonitorFromWindow(self.hwnd, 2), ctypes.byref(mi))
            m = mi.rcMonitor
            p = wintypes.POINT(m.left, m.top)
            w, h = m.right - m.left, m.bottom - m.top
        else:
            r = wintypes.RECT()
            user32.GetClientRect(self.hwnd, ctypes.byref(r))
            p = wintypes.POINT(0, 0)
            user32.ClientToScreen(self.hwnd, ctypes.byref(p))
            w, h = max(1, r.right), max(1, r.bottom)
        return screenshot_rect(p.x, p.y, w, h)

    def shot(self, name, folder=None, whole_monitor=False):
        """A screenshot saved as a PNG in %TEMP%\\tn-live (or folder), to look at; returns its path."""
        folder = folder or os.path.join(os.environ['TEMP'], 'tn-live')
        os.makedirs(folder, exist_ok=True)
        w, h, data = self.screenshot(whole_monitor)
        path = os.path.join(folder, name + '.png')
        save_png(path, w, h, data)
        print('shot   %s (%s)' % (name, path), flush=True)
        return path

    def check(self, ok, what, problem=''):
        self.checks += 1
        if ok:
            print('ok     %s' % what, flush=True)
        else:
            self.failures += 1
            print('FAILED %s%s' % (what, ': ' + problem if problem else ''), flush=True)
        return ok


def screenshot_rect(left, top, w, h):
    """A rectangle of the screen, in real pixels, as (width, height, BGRA bytes top-down)."""
    screen = user32.GetDC(None)
    mem = gdi32.CreateCompatibleDC(screen)
    bmp = gdi32.CreateCompatibleBitmap(screen, w, h)
    old = gdi32.SelectObject(mem, bmp)
    gdi32.BitBlt(mem, 0, 0, w, h, screen, left, top, 0x00CC0020)  # SRCCOPY
    gdi32.SelectObject(mem, old)
    header = struct.pack('<IiiHHIIiiII', 40, w, -h, 1, 32, 0, 0, 0, 0, 0, 0)  # BITMAPINFOHEADER, top-down
    info = ctypes.create_string_buffer(header, 40 + 16)
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mem, bmp, 0, h, buf, info, 0)  # DIB_RGB_COLORS
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(None, screen)
    return w, h, buf.raw


# --- The clipboard ---------------------------------------------------------------------------------------------------
CF_UNICODETEXT = 13
user32.GetDpiForWindow.argtypes = [wintypes.HWND]
user32.GetClipboardData.restype = ctypes.c_void_p
user32.SetClipboardData.argtypes = [wintypes.UINT, ctypes.c_void_p]
kernel32.GlobalLock.argtypes = [ctypes.c_void_p]
kernel32.GlobalLock.restype = ctypes.c_void_p
kernel32.GlobalUnlock.argtypes = [ctypes.c_void_p]
kernel32.GlobalAlloc.restype = ctypes.c_void_p


def get_clipboard():
    """The clipboard's text, or None."""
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
    """The clipboard set to text (emptied for None), as a test puts it back."""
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


class LASTINPUTINFO(ctypes.Structure):
    _fields_ = [('cbSize', ctypes.c_uint), ('dwTime', ctypes.c_uint)]


_EnumChildProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.EnumChildWindows.argtypes = [wintypes.HWND, _EnumChildProc, wintypes.LPARAM]
user32.GetDlgCtrlID.argtypes = [wintypes.HWND]
user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.FindWindowExW.restype = wintypes.HWND
user32.FindWindowExW.argtypes = [wintypes.HWND, wintypes.HWND, wintypes.LPCWSTR, wintypes.LPCWSTR]
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM


def fill_file_box(title, path, seconds=8.0, check_idle=True):
    """Windows' open or save box, found by its title: the path typed into it with the real keyboard and Enter
    pressed, as a person would (the newer boxes keep their own copy of the file name, so text put into their windows
    by messages isn't used). The box is brought to the front first; before each key it is checked to be there still,
    and the test stops if it isn't, or if the PC is being used (check_idle=False for a test that types itself, as
    its own keys count as use). True once the box has closed."""
    start = time.time()
    box = None
    while time.time() - start < seconds and not box:
        box = user32.FindWindowW('#32770', title)
        time.sleep(0.2)
    if not box:
        return False
    time.sleep(0.8)  # made and showing
    info = LASTINPUTINFO(ctypes.sizeof(LASTINPUTINFO), 0)
    user32.GetLastInputInfo(ctypes.byref(info))
    if check_idle and (kernel32.GetTickCount() - info.dwTime) < 2000:
        user32.PostMessageW(box, 0x0111, 2, 0)  # IDCANCEL
        raise SystemExit('The PC is being used: stopping before typing into the file box.')
    if user32.GetForegroundWindow() != box:
        user32.SetForegroundWindow(box)  # allowed: the test's input is attached to Termi-nous's thread
        time.sleep(0.5)

    def key(inputs):
        if user32.GetForegroundWindow() != box:
            user32.PostMessageW(box, 0x0111, 2, 0)
            raise SystemExit('The file box is not in front: stopping before typing.')
        _send(inputs)
        time.sleep(0.01)

    VK_A = 0x41
    key([_key(VK_CONTROL), _key(VK_A), _key(VK_A, 0, KEYEVENTF_KEYUP), _key(VK_CONTROL, 0, KEYEVENTF_KEYUP)])
    for ch in path:
        key([_key(0, ord(ch), KEYEVENTF_UNICODE), _key(0, ord(ch), KEYEVENTF_UNICODE | KEYEVENTF_KEYUP)])
    time.sleep(0.3)
    key([_key(VK_RETURN), _key(VK_RETURN, 0, KEYEVENTF_KEYUP)])
    start = time.time()
    while time.time() - start < seconds:
        if not user32.FindWindowW('#32770', title):
            return True
        time.sleep(0.2)
    user32.PostMessageW(box, 0x0111, 2, 0)  # still open: cancelled, so that it doesn't block what follows
    return False


def file_box_name(title, seconds=8.0):
    """The file name an open or save box offers (its file name box's text), or None if the box isn't found."""
    start = time.time()
    box = None
    while time.time() - start < seconds and not box:
        box = user32.FindWindowW('#32770', title)
        time.sleep(0.2)
    if not box:
        return None
    time.sleep(0.5)
    user32.GetParent.restype = wintypes.HWND
    user32.GetParent.argtypes = [wintypes.HWND]
    found = []

    def class_of(hwnd):
        cls = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(hwnd, cls, 64)
        return cls.value

    def each(hwnd, _):
        if class_of(hwnd) == 'Edit' and user32.GetDlgCtrlID(hwnd) in (1001, 1148) and \
                class_of(user32.GetParent(hwnd)) in ('ComboBox', 'ComboBoxEx32'):
            found.append(hwnd)
        return True

    user32.EnumChildWindows(box, _EnumChildProc(each), 0)
    if not found:
        return None
    buf = ctypes.create_unicode_buffer(1024)
    user32.SendMessageW(found[0], 0x000D, 1024, ctypes.addressof(buf))  # WM_GETTEXT
    return buf.value
