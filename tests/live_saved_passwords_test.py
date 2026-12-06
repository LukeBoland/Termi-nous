# Live test of saved passwords for VNC hosts and FTP sites ("passwordFrom": a Secret Vault or Windows Credential
# Manager entry), in the running program (see live_harness.py):
#
#   - VNC, against a small RFB 3.8 server here with VNC authentication: a host whose entry holds the server's password
#     signs in without the password box; one whose entry holds a wrong password is refused once, then the box asks, and
#     the password typed there signs in;
#   - FTP, against pyftpdlib with TLS required (tests\ftp_test_server.py): Connect with the site's entry signs in
#     without asking (only the test's certificate is asked about); with a wrong password in the entry, the status says
#     it was refused and the password is asked for, which then signs in.
#
# The passwords are made up for the test, in generic Credential Manager entries named "tn-live-..." that are deleted
# afterwards, as is anything Termi-nous remembered for the test's servers. settings.json and workspace.json are put back
# by the harness.
#
#   python tests\live_saved_passwords_test.py
import ctypes
import os
import random
import shutil
import socket
import struct
import sys
import threading
import time
import warnings
from ctypes import wintypes

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'out', 'pydeps'))

from ftp_client_test import make_certificate, start_server  # noqa: E402
from live_harness import CTRL, SHIFT, VK_RETURN, Live, pane, user32  # noqa: E402

VK_P = 0x50
WM_SETTEXT, WM_GETTEXT, WM_CLOSE, BM_CLICK, BM_SETCHECK = 0x000C, 0x000D, 0x0010, 0x00F5, 0x00F1
IDOK, IDYES = 1, 6
ID_CONNECT, ID_DISCONNECT, ID_LIST, ID_STATUS, ID_ANSWER = 101, 102, 120, 140, 300
ID_VNC_PASSWORD, ID_VNC_REMEMBER = 145, 146
LVM_GETITEMCOUNT = 0x1004

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.FindWindowW.restype = wintypes.HWND

OUT = os.path.join(os.environ['TEMP'], 'tn-saved-passwords-live')
TAG = '%06x' % random.randrange(1 << 24)
VNC_PASSWORD = 'vnc%s' % TAG[:5]  # VNC uses 8 characters
FTP_PASSWORD = 'tn-ftp-pass'      # the test server's (ftp_test_server.py)
CRED_GOOD, CRED_BAD, CRED_FTP = 'tn-live-vnc-good-' + TAG, 'tn-live-vnc-bad-' + TAG, 'tn-live-ftp-' + TAG


# --- Credential Manager ----------------------------------------------------------------------------------------------
class CREDENTIAL(ctypes.Structure):
    _fields_ = [('Flags', wintypes.DWORD), ('Type', wintypes.DWORD), ('TargetName', wintypes.LPWSTR),
                ('Comment', wintypes.LPWSTR), ('LastWritten', wintypes.FILETIME), ('CredentialBlobSize', wintypes.DWORD),
                ('CredentialBlob', ctypes.POINTER(ctypes.c_ubyte)), ('Persist', wintypes.DWORD),
                ('AttributeCount', wintypes.DWORD), ('Attributes', ctypes.c_void_p), ('TargetAlias', wintypes.LPWSTR),
                ('UserName', wintypes.LPWSTR)]


advapi32 = ctypes.WinDLL('advapi32', use_last_error=True)
advapi32.CredWriteW.argtypes = [ctypes.POINTER(CREDENTIAL), wintypes.DWORD]
advapi32.CredDeleteW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD]


def cred_write(target, secret):
    blob = secret.encode()
    buf = (ctypes.c_ubyte * len(blob)).from_buffer_copy(blob)
    c = CREDENTIAL(Type=1, TargetName=target, CredentialBlobSize=len(blob), CredentialBlob=buf, Persist=2,
                   UserName='tn-live')
    if not advapi32.CredWriteW(ctypes.byref(c), 0):
        raise SystemExit('CredWrite failed (%d)' % ctypes.get_last_error())


def cred_delete(target):
    advapi32.CredDeleteW(target, 1, 0)


# --- A VNC server with VNC authentication -----------------------------------------------------------------------------
def vnc_response(challenge, password):
    from cryptography.hazmat.decrepit.ciphers.algorithms import TripleDES
    from cryptography.hazmat.primitives.ciphers import Cipher, modes
    key = bytes(int('{:08b}'.format(b)[::-1], 2) for b in password.encode()[:8].ljust(8, b'\0'))
    with warnings.catch_warnings():
        warnings.simplefilter('ignore')
        enc = Cipher(TripleDES(key * 3), modes.ECB()).encryptor()
    return enc.update(challenge) + enc.finalize()


class VncServer:
    """RFB 3.8, VNC authentication only; records 'ok' or 'refused' for each sign-in, then holds the connection."""

    def __init__(self, password):
        self.password = password
        self.results = []
        self.sock = socket.socket()
        self.sock.bind(('127.0.0.1', 0))
        self.sock.listen(5)
        self.port = self.sock.getsockname()[1]
        self.conns = []
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            self.conns.append(c)
            threading.Thread(target=self.serve, args=(c,), daemon=True).start()

    @staticmethod
    def read(c, n):
        data = b''
        while len(data) < n:
            part = c.recv(n - len(data))
            if not part:
                raise OSError('closed')
            data += part
        return data

    def serve(self, c):
        try:
            c.sendall(b'RFB 003.008\n')
            self.read(c, 12)
            c.sendall(bytes([1, 2]))
            if self.read(c, 1) != b'\x02':
                return
            challenge = os.urandom(16)
            c.sendall(challenge)
            if self.read(c, 16) != vnc_response(challenge, self.password):
                self.results.append('refused')
                reason = b'Authentication failed'
                c.sendall(struct.pack('>II', 1, len(reason)) + reason)
                return
            self.results.append('ok')
            c.sendall(struct.pack('>I', 0))
            self.read(c, 1)  # ClientInit
            name = b'tn-live'
            pixel = struct.pack('>BBBBHHHBBB3x', 32, 24, 0, 1, 255, 255, 255, 16, 8, 0)
            c.sendall(struct.pack('>HH', 64, 48) + pixel + struct.pack('>I', len(name)) + name)
            while c.recv(4096):
                pass  # the client's requests, unanswered: the screen stays blank
        except OSError:
            pass
        finally:
            c.close()

    def close(self):
        self.sock.close()
        for c in self.conns:
            try:
                c.close()
            except OSError:
                pass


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


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(os.path.join(OUT, 'server', 'a folder'))
for name in ('one.txt', 'two.txt'):
    open(os.path.join(OUT, 'server', name), 'w').write(name)
make_certificate(os.path.join(OUT, 'server.pem'))
ftp, ftp_port = start_server(os.path.join(OUT, 'server'), 'tls', os.path.join(OUT, 'server.pem'))
good, bad = VncServer(VNC_PASSWORD), VncServer(VNC_PASSWORD)
cred_write(CRED_GOOD, VNC_PASSWORD)
cred_write(CRED_BAD, 'wrong123')
cred_write(CRED_FTP, FTP_PASSWORD)
user_window = user32.GetForegroundWindow()
failures = 1
try:
    settings = {
        'vncHosts': [
            {'name': 'VNC Saved Good', 'host': '127.0.0.1', 'port': good.port, 'passwordFrom': 'cred:' + CRED_GOOD},
            {'name': 'VNC Saved Bad', 'host': '127.0.0.1', 'port': bad.port, 'passwordFrom': 'cred:' + CRED_BAD},
        ],
        'ftpSites': [{'name': 'Test', 'host': '127.0.0.1', 'port': ftp_port, 'user': 'tester', 'security': 'tls',
                      'passwordFrom': 'cred:' + CRED_FTP}],
    }

    def give_back():
        if user_window and user32.GetForegroundWindow() != user_window:
            user32.SetForegroundWindow(user_window)
            time.sleep(0.3)

    # --- VNC: two tabs, one for each host, opened as the workspace is restored ---
    with Live(tabs=[pane('Command Prompt'), pane('VNC Saved Good'), pane('VNC Saved Bad')], start_wait=6,
              settings=settings) as t:
        t.check(wait_until(lambda: good.results, 10.0) == ['ok'],
                'VNC: the password from the host\'s entry signs in', str(good.results))
        box = wait_until(lambda: user32.FindWindowW('#32770', 'VNC Password'), 10.0)
        t.check(bad.results[:1] == ['refused'] and box,
                'VNC: a wrong saved password is refused, and the password box asks', str(bad.results))
        if box:
            user32.SendMessageW(user32.GetDlgItem(box, ID_VNC_REMEMBER), BM_SETCHECK, 0, 0)  # nothing remembered
            set_text(user32.GetDlgItem(box, ID_VNC_PASSWORD), VNC_PASSWORD)
            user32.PostMessageW(user32.GetDlgItem(box, IDOK), BM_CLICK, 0, 0)
        t.check(wait_until(lambda: bad.results[-1:] == ['ok'], 10.0),
                'VNC: the password typed in the box then signs in', str(bad.results))
        give_back()
        t.shot('saved-passwords-vnc', whole_monitor=True)

        # --- FTP ---
        t.press(VK_P, CTRL + SHIFT, 0.6)
        t.send_text('FTP Sites')
        time.sleep(0.4)
        t.press(VK_RETURN, wait=1.5)
        window = wait_until(lambda: user32.FindWindowW('#32770', 'FTP'))
        if not window:
            raise SystemExit('The FTP window did not open.')

        def item(id_):
            return user32.GetDlgItem(window, id_)

        def rows():
            return user32.SendMessageW(item(ID_LIST), LVM_GETITEMCOUNT, 0, 0)

        def status():
            return text(item(ID_STATUS))

        user32.PostMessageW(item(ID_CONNECT), BM_CLICK, 0, 0)
        cert = wait_until(lambda: user32.FindWindowW('#32770', 'FTP: Certificate Not Trusted'), 8.0)
        asked = user32.FindWindowW('#32770', 'Connect to Test')
        if cert:
            user32.PostMessageW(user32.GetDlgItem(cert, IDYES), BM_CLICK, 0, 0)
        t.check(cert and not asked and wait_until(lambda: rows() == 3, 10.0),
                'FTP: Connect signs in with the site\'s entry, without asking', status())

        user32.PostMessageW(item(ID_DISCONNECT), BM_CLICK, 0, 0)
        wait_until(lambda: 'Not connected' in status(), 4.0)
        cred_write(CRED_FTP, 'not-the-password')
        user32.PostMessageW(item(ID_CONNECT), BM_CLICK, 0, 0)
        box = wait_until(lambda: user32.FindWindowW('#32770', 'Connect to Test'), 10.0)
        said = status()
        t.check(box and 'was refused' in said, 'FTP: a wrong saved password: refused, and asked for', said)
        if box:
            set_text(user32.GetDlgItem(box, ID_ANSWER), FTP_PASSWORD)
            user32.PostMessageW(user32.GetDlgItem(box, IDOK), BM_CLICK, 0, 0)
        t.check(wait_until(lambda: rows() == 3, 10.0), 'FTP: the password typed then signs in', status())
        user32.PostMessageW(item(ID_DISCONNECT), BM_CLICK, 0, 0)
        time.sleep(0.8)
        user32.PostMessageW(window, WM_CLOSE, 0, 0)
        wait_until(lambda: not user32.FindWindowW('#32770', 'FTP'), 4.0)
        give_back()
        failures = t.failures
finally:
    for target in (CRED_GOOD, CRED_BAD, CRED_FTP, 'Termi-nous VNC 127.0.0.1:%d' % good.port,
                   'Termi-nous VNC 127.0.0.1:%d' % bad.port):
        cred_delete(target)
    good.close()
    bad.close()
    ftp.kill()
    ftp.wait()
    shutil.rmtree(OUT, ignore_errors=True)
raise SystemExit(1 if failures else 0)
