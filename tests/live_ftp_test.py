# Live test of the FTP plugin's window, in the running program (see live_harness.py), against pyftpdlib with TLS
# required (tests\ftp_test_server.py, with a certificate made for the test, which Windows doesn't trust):
#
#   - a site from the settings; Connect asking for the password; the certificate not trusted, trusted for the site
#     (its fingerprint saved in settings.json), and the folder listed;
#   - a folder opened by its path and Up again; New Folder; Rename (the list's own editing); Delete, after asking;
#   - Download into a folder chosen in Windows' folder box, the file whole; again, asking before replacing it;
#   - Upload of a file chosen in Windows' open box; Disconnect.
#
# Windows' boxes are typed into with the real keyboard (see fill_file_box), so the test doesn't start while the PC
# is in use. Everything is made in %TEMP%\tn-ftp-live and deleted afterwards.
#
#   python tests\live_ftp_test.py
import ctypes
import json
import os
import random
import shutil
import time
from ctypes import wintypes

from ftp_client_test import make_certificate, start_server
from live_harness import CTRL, KEYEVENTF_KEYUP, SHIFT, VK_RETURN, Live, _key, _send, fill_file_box, pane, save_png, user32

VK_P, VK_HOME, VK_DOWN = 0x50, 0x24, 0x28
WM_SETTEXT, WM_GETTEXT, WM_CLOSE, WM_KEYDOWN, WM_CHAR, BM_CLICK = 0x000C, 0x000D, 0x0010, 0x0100, 0x0102, 0x00F5
LVM_GETITEMCOUNT, LVM_GETEDITCONTROL = 0x1004, 0x1018
IDOK, IDYES = 1, 6
ID_CONNECT, ID_DISCONNECT, ID_PATH, ID_GO, ID_UP = 101, 102, 110, 111, 112
ID_LIST, ID_DOWNLOAD, ID_UPLOAD, ID_NEWFOLDER, ID_RENAME, ID_DELETE, ID_STATUS, ID_ANSWER = 120, 130, 131, 132, 133, 134, 140, 300
OUT = os.path.join(os.environ['TEMP'], 'tn-ftp-live')
ROOT, DOWN, UP = os.path.join(OUT, 'server'), os.path.join(OUT, 'downloads'), os.path.join(OUT, 'up file.txt')
BIG = random.Random(7).randbytes(3 * 1024 * 1024 + 5)

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]


class LASTINPUTINFO(ctypes.Structure):
    _fields_ = [('cbSize', ctypes.c_uint), ('dwTime', ctypes.c_uint)]


def assert_idle():
    info = LASTINPUTINFO(ctypes.sizeof(LASTINPUTINFO), 0)
    user32.GetLastInputInfo(ctypes.byref(info))
    if (ctypes.windll.kernel32.GetTickCount() - info.dwTime) / 1000 < 2.0:
        raise SystemExit('The PC is being used: not starting (Windows\' file boxes are typed into for real).')


def set_text(hwnd, value):
    buf = ctypes.create_unicode_buffer(value)
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, ctypes.cast(buf, ctypes.c_void_p).value)


def text(hwnd):
    buf = ctypes.create_unicode_buffer(1024)
    user32.SendMessageW(hwnd, WM_GETTEXT, 1024, ctypes.cast(buf, ctypes.c_void_p).value)
    return buf.value


def wait_until(condition, seconds=8.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def pick_folder(title, path):
    """Windows' folder box: the path typed as fill_file_box does, which goes into that folder, then Enter again to
    choose it, the box checked to be in front before each key. True once it has closed."""
    box = wait_until(lambda: user32.FindWindowW('#32770', title), 8.0)
    if not box:
        return False
    time.sleep(0.8)
    if user32.GetForegroundWindow() != box:
        user32.SetForegroundWindow(box)
        time.sleep(0.5)

    def key(inputs):
        if user32.GetForegroundWindow() != box:
            user32.PostMessageW(box, 0x0111, 2, 0)
            raise SystemExit('The folder box is not in front: stopping before typing.')
        _send(inputs)
        time.sleep(0.01)

    enter = [_key(VK_RETURN), _key(VK_RETURN, 0, KEYEVENTF_KEYUP)]
    key([_key(0x11), _key(0x41), _key(0x41, 0, KEYEVENTF_KEYUP), _key(0x11, 0, KEYEVENTF_KEYUP)])  # Ctrl+A
    for ch in path:
        key([_key(0, ord(ch), 0x0004), _key(0, ord(ch), 0x0004 | KEYEVENTF_KEYUP)])  # KEYEVENTF_UNICODE
    time.sleep(0.3)
    key(enter)
    if wait_until(lambda: not user32.FindWindowW('#32770', title), 1.5):
        return True
    key(enter)  # in the folder now: choose it
    if wait_until(lambda: not user32.FindWindowW('#32770', title), 5.0):
        return True
    user32.PostMessageW(box, 0x0111, 2, 0)
    return False


def print_window(hwnd):
    """A window as it draws itself (PrintWindow), whatever is over it: (width, height, BGRA bytes top-down)."""
    import struct
    gdi32 = ctypes.windll.gdi32
    for f in (gdi32.CreateCompatibleDC, gdi32.CreateCompatibleBitmap, gdi32.SelectObject):
        f.restype = ctypes.c_void_p
    r = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    w, h = r.right - r.left, r.bottom - r.top
    screen = ctypes.windll.user32.GetDC(None)
    mem = gdi32.CreateCompatibleDC(ctypes.c_void_p(screen))
    bmp = gdi32.CreateCompatibleBitmap(ctypes.c_void_p(screen), w, h)
    old = gdi32.SelectObject(ctypes.c_void_p(mem), ctypes.c_void_p(bmp))
    ctypes.windll.user32.PrintWindow(ctypes.c_void_p(hwnd), ctypes.c_void_p(mem), 2)  # PW_RENDERFULLCONTENT
    gdi32.SelectObject(ctypes.c_void_p(mem), ctypes.c_void_p(old))
    info = ctypes.create_string_buffer(struct.pack('<IiiHHIIiiII', 40, w, -h, 1, 32, 0, 0, 0, 0, 0, 0), 56)
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(ctypes.c_void_p(mem), ctypes.c_void_p(bmp), 0, h, buf, info, 0)
    gdi32.DeleteObject(ctypes.c_void_p(bmp))
    gdi32.DeleteDC(ctypes.c_void_p(mem))
    ctypes.windll.user32.ReleaseDC(None, ctypes.c_void_p(screen))
    return w, h, buf.raw


def make_files():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(os.path.join(ROOT, 'folder with space'))
    os.makedirs(DOWN)
    with open(os.path.join(ROOT, 'big.bin'), 'wb') as f:
        f.write(BIG)
    with open(os.path.join(ROOT, 'hello.txt'), 'wb') as f:
        f.write(b'hello\r\n')
    with open(os.path.join(ROOT, 'folder with space', 'inner.txt'), 'wb') as f:
        f.write(b'inner')
    with open(UP, 'wb') as f:
        f.write(b'uploaded by the test\r\n')
    make_certificate(os.path.join(OUT, 'server.pem'))


assert_idle()
make_files()
server, port = start_server(ROOT, 'tls', os.path.join(OUT, 'server.pem'))
user_window = user32.GetForegroundWindow()
failures = 1
try:
    settings = {'ftpSites': [{'name': 'Test', 'host': '127.0.0.1', 'port': port, 'user': 'tester', 'security': 'tls'}]}
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=settings, keyboard=True) as t:
        def item(id_):
            return user32.GetDlgItem(window, id_)

        def click(id_, wait=0.3):
            user32.PostMessageW(item(id_), BM_CLICK, 0, 0)
            time.sleep(wait)

        def rows():
            return user32.SendMessageW(item(ID_LIST), LVM_GETITEMCOUNT, 0, 0)

        def status():
            return text(item(ID_STATUS))

        def answer(title, value):
            box = wait_until(lambda: user32.FindWindowW('#32770', title), 5.0)
            if not box:
                return False
            set_text(user32.GetDlgItem(box, ID_ANSWER), value)
            user32.PostMessageW(user32.GetDlgItem(box, IDOK), BM_CLICK, 0, 0)
            return wait_until(lambda: not user32.FindWindowW('#32770', title), 4.0)

        def press_button(title, button):
            box = wait_until(lambda: user32.FindWindowW('#32770', title), 6.0)
            if box:
                user32.PostMessageW(user32.GetDlgItem(box, button), BM_CLICK, 0, 0)
                wait_until(lambda: not user32.FindWindowW('#32770', title), 4.0)
            return bool(box)

        def select(row):
            """The row-th row alone selected, by the list's own keys."""
            user32.PostMessageW(item(ID_LIST), WM_KEYDOWN, VK_HOME, 0)
            for _ in range(row):
                user32.PostMessageW(item(ID_LIST), WM_KEYDOWN, VK_DOWN, 0)
            time.sleep(0.4)

        t.press(VK_P, CTRL + SHIFT, 0.6)
        t.send_text('FTP Sites')
        time.sleep(0.4)
        t.press(VK_RETURN, wait=1.5)
        window = wait_until(lambda: user32.FindWindowW('#32770', 'FTP'))
        if not window:
            raise SystemExit('The FTP window did not open.')

        click(ID_CONNECT)
        t.check(answer('Connect to Test', 'tn-ftp-pass'), 'Connect asks for the password')
        t.check(press_button('FTP: Certificate Not Trusted', IDYES), 'the test\'s certificate isn\'t trusted: asked')
        t.check(wait_until(lambda: rows() == 3, 10.0), 'trusted: connected and listed', status())
        t.check('3 items in /' in status(), 'the status says so', status())
        saved = json.load(open(t.settings_path, encoding='utf-8')).get('ftpSites', [{}])[0].get('certificate', '')
        t.check(len(saved) == 95, 'the fingerprint saved with the site', saved)
        t.shot('ftp-1-connected')

        set_text(item(ID_PATH), '/folder with space')
        click(ID_GO)
        t.check(wait_until(lambda: rows() == 1 and 'folder with space' in status()), 'a folder opened by its path', status())
        click(ID_UP)
        t.check(wait_until(lambda: rows() == 3), 'Up again', status())

        click(ID_NEWFOLDER)
        t.check(answer('New Folder', 'made by test') and wait_until(lambda: rows() == 4) and
                os.path.isdir(os.path.join(ROOT, 'made by test')), 'New Folder', status())

        select(3)  # folder with space, made by test, big.bin, hello.txt
        click(ID_RENAME, 0.6)
        edit = user32.SendMessageW(item(ID_LIST), LVM_GETEDITCONTROL, 0, 0)
        if edit:
            set_text(edit, 'renamed.txt')
            user32.PostMessageW(edit, WM_KEYDOWN, VK_RETURN, 0)
            user32.PostMessageW(edit, WM_CHAR, 13, 0)
        t.check(edit and wait_until(lambda: os.path.exists(os.path.join(ROOT, 'renamed.txt'))) and
                not os.path.exists(os.path.join(ROOT, 'hello.txt')), 'Rename, in the list', status())
        wait_until(lambda: rows() == 4)

        select(1)
        click(ID_DELETE)
        t.check(press_button('FTP: Delete', IDOK) and wait_until(lambda: not os.path.exists(os.path.join(ROOT, 'made by test'))),
                'Delete, after asking', status())
        wait_until(lambda: rows() == 3)

        click(ID_NEWFOLDER)  # one that is already there: the server's answer shown, after the list is read again
        answer('New Folder', 'folder with space')
        t.check(wait_until(lambda: '550' in status()), 'a failed change says why', status())

        select(1)  # folder with space, big.bin, renamed.txt
        click(ID_DOWNLOAD)
        t.check(pick_folder('Download to', DOWN), 'Download asks where')
        got = os.path.join(DOWN, 'big.bin')
        t.check(wait_until(lambda: 'downloaded' in status(), 20.0) and open(got, 'rb').read() == BIG,
                'Download: the file whole', status())
        click(ID_DOWNLOAD)
        pick_folder('Download to', DOWN)
        t.check(press_button('FTP: Download', IDOK), 'again: asks before replacing it')
        t.check(wait_until(lambda: 'downloaded' in status(), 20.0) and open(got, 'rb').read() == BIG,
                'and replaces it', status())

        click(ID_UPLOAD)
        t.check(fill_file_box('Upload', UP, check_idle=False), 'Upload asks which')
        sent = os.path.join(ROOT, 'up file.txt')
        t.check(wait_until(lambda: os.path.exists(sent) and open(sent, 'rb').read() == b'uploaded by the test\r\n', 15.0),
                'Upload: the file on the server', status())
        t.check(wait_until(lambda: rows() == 4), 'and listed', status())
        t.check('1 file uploaded' in status(), 'saying so', status())
        # The window itself, to look at, drawn by itself (the terminal's panel is kept on top of it).
        save_png(os.path.join(os.environ['TEMP'], 'tn-live', 'ftp-window.png'), *print_window(window))

        click(ID_DISCONNECT, 0.8)
        t.check(rows() == 0 and 'Not connected' in status(), 'Disconnect', status())
        user32.PostMessageW(window, WM_CLOSE, 0, 0)
        t.check(wait_until(lambda: not user32.FindWindowW('#32770', 'FTP'), 4.0), 'the window closes')
        failures = t.failures
finally:
    server.kill()
    server.wait()
    if user_window:
        user32.SetForegroundWindow(user_window)
    shutil.rmtree(OUT, ignore_errors=True)
raise SystemExit(1 if failures else 0)
