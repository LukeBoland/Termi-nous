# Live test of SSH password logins (not keys), in the running program (see live_harness.py), against a small SSH
# server here (paramiko, in out\pydeps) that takes only a made-up password, with a stand-in shell and SFTP over a
# folder in %TEMP%:
#
#   - an SSH tab of a saved host: ssh asks for the password in the terminal, the password typed there signs in, and
#     what is typed next reaches the shell;
#   - the remote files sidebar (Ctrl+Shift+L) for it: ssh asks through the askpass box, which offers to fill from the
#     host's saved password, a KeePass entry (a database made with keepassxc-cli, opened by a key file alone, read by
#     the SSH plugin's broker); choosing it signs in and the sidebar lists the login's folder.
#
# The server's key is added to ~/.ssh/known_hosts for the test, which is put back afterwards. The database, its key
# file, the folder and the server go too; settings.json and workspace.json are put back by the harness.
#
#   python tests\live_ssh_password_test.py
import ctypes
import os
import random
import shutil
import socket
import stat
import subprocess
import sys
import threading
import time
from ctypes import wintypes

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'out', 'pydeps'))

import paramiko  # noqa: E402

from live_harness import CTRL, SHIFT, Live, pane, user32  # noqa: E402

VK_L = 0x4C
BM_CLICK, ID_FILL = 0x00F5, 142
WM_GETTEXT = 0x000D
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.FindWindowW.restype = wintypes.HWND
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM

KP = os.path.join(os.environ['ProgramFiles'], 'KeePassXC', 'keepassxc-cli.exe')
OUT = os.path.join(os.environ['TEMP'], 'tn-ssh-password-live')
DB, KEY = os.path.join(OUT, 'tn ssh.kdbx'), os.path.join(OUT, 'tn ssh.keyx')
FILES = os.path.join(OUT, 'remote')
KNOWN = os.path.join(os.path.expanduser('~'), '.ssh', 'known_hosts')
PASSWORD = 'tn-%08x' % random.randrange(1 << 32)
HOST = 'Password test host'
REF = 'keepass:%s|Lab/SSH' % DB


class Events:
    def __init__(self):
        self.logins, self.typed, self.listed = [], '', []


EV = Events()


class Sftp(paramiko.SFTPServerInterface):
    def _real(self, path):
        return os.path.join(FILES, *[p for p in path.replace('\\', '/').split('/') if p and p != '.'])

    def canonicalize(self, path):
        return '/' + '/'.join(p for p in path.replace('\\', '/').split('/') if p and p != '.')

    def list_folder(self, path):
        EV.listed.append(path)
        real = self._real(path)
        out = []
        for name in os.listdir(real):
            a = paramiko.SFTPAttributes.from_stat(os.stat(os.path.join(real, name)))
            a.filename = name
            out.append(a)
        return out

    def stat(self, path):
        try:
            return paramiko.SFTPAttributes.from_stat(os.stat(self._real(path)))
        except OSError:
            return paramiko.SFTP_NO_SUCH_FILE

    lstat = stat


class Server(paramiko.ServerInterface):
    def get_allowed_auths(self, username):
        return 'password'

    def check_auth_password(self, username, password):
        ok = username == 'tester' and password == PASSWORD
        EV.logins.append('ok' if ok else 'wrong')
        return paramiko.AUTH_SUCCESSFUL if ok else paramiko.AUTH_FAILED

    def check_channel_request(self, kind, chanid):
        return paramiko.OPEN_SUCCEEDED if kind == 'session' else paramiko.OPEN_FAILED_ADMINISTRATIVELY_PROHIBITED

    def check_channel_pty_request(self, *args):
        return True

    def check_channel_env_request(self, *args):
        return True

    def check_channel_window_change_request(self, *args):
        return True

    def check_channel_shell_request(self, channel):
        threading.Thread(target=shell, args=(channel,), daemon=True).start()
        return True


def shell(channel):
    """A stand-in shell: a prompt, and what is typed echoed back."""
    try:
        channel.sendall(b'tn-live shell\r\n$ ')
        while True:
            data = channel.recv(1024)
            if not data:
                return
            EV.typed += data.decode(errors='replace')
            channel.sendall(data.replace(b'\r', b'\r\n$ '))
    except (OSError, EOFError):
        pass


class SshServer:
    def __init__(self):
        self.key = paramiko.RSAKey.generate(2048)
        self.sock = socket.socket()
        self.sock.bind(('127.0.0.1', 0))
        self.sock.listen(5)
        self.port = self.sock.getsockname()[1]
        self.transports = []
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            t = paramiko.Transport(c)
            t.add_server_key(self.key)
            t.set_subsystem_handler('sftp', paramiko.SFTPServer, Sftp)
            self.transports.append(t)
            try:
                t.start_server(server=Server())
            except Exception:  # a client that went away
                pass

    def close(self):
        self.sock.close()
        for t in self.transports:
            t.close()


def keepass(*args, stdin=''):
    r = subprocess.run([KP, *args], input=stdin, capture_output=True, text=True, timeout=60)
    if r.returncode:
        raise SystemExit('keepassxc-cli %s failed: %s' % (args[0], r.stderr.strip()))


def remove_out():
    """keepassxc-cli makes the key file read-only."""
    shutil.rmtree(OUT, onerror=lambda f, path, _: (os.chmod(path, stat.S_IWRITE), f(path)))


def wait_until(condition, seconds=8.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def text(hwnd):
    buf = ctypes.create_unicode_buffer(512)
    user32.SendMessageW(hwnd, WM_GETTEXT, 512, ctypes.cast(buf, ctypes.c_void_p).value)
    return buf.value


if not os.path.exists(KP):
    raise SystemExit('KeePassXC (keepassxc-cli) is needed for this test.')
if os.path.exists(OUT):
    remove_out()
os.makedirs(os.path.join(FILES, 'a folder'))
open(os.path.join(FILES, 'notes.txt'), 'w').write('tn-live')
keepass('db-create', '--set-key-file', KEY, DB)
keepass('mkdir', '-q', '--no-password', '-k', KEY, DB, 'Lab')
keepass('add', '-q', '--no-password', '-k', KEY, '-u', 'tester', '-p', DB, 'Lab/SSH', stdin=PASSWORD + '\n')
server = SshServer()
known = open(KNOWN, 'rb').read() if os.path.exists(KNOWN) else None
os.makedirs(os.path.dirname(KNOWN), exist_ok=True)
with open(KNOWN, 'ab') as f:
    f.write(('\n[127.0.0.1]:%d %s %s\n' % (server.port, server.key.get_name(), server.key.get_base64())).encode())
user_window = user32.GetForegroundWindow()
failures = 1
try:
    host = {'name': HOST, 'host': '127.0.0.1', 'port': server.port, 'user': 'tester', 'passwordFrom': REF}
    settings = lambda s: {
        'passwordManagers': {'keepassDatabases': [{'database': DB, 'keyFile': KEY, 'noPassword': True}]},
        'hosts': list(s.get('hosts', [])) + [host],
        'tunnels': [],
    }
    with Live(tabs=[pane('SSH: ' + HOST)], start_wait=8, settings=settings) as t:
        # --- The tab: the password typed at ssh's own prompt ---
        wait_until(lambda: server.transports, 15.0)
        time.sleep(2.0)  # ssh asks once the server has said how to sign in
        t.send_text(PASSWORD + '\r')
        t.check(wait_until(lambda: 'ok' in EV.logins, 15.0) and 'wrong' not in EV.logins,
                'SSH tab: the password typed at ssh\'s prompt signs in', str(EV.logins))
        time.sleep(1.0)
        t.send_text('echo tn-live\r')
        t.check(wait_until(lambda: 'echo tn-live' in EV.typed, 8.0), 'and what is typed next reaches the shell',
                repr(EV.typed[-40:]))
        t.shot('ssh-password-tab', whole_monitor=True)

        # --- The files sidebar: its own ssh, asking through the askpass box ---
        t.press(VK_L, CTRL + SHIFT, 0.5)
        title = 'Termi-nous: Files on ' + HOST
        box = wait_until(lambda: user32.FindWindowW('#32770', title) or
                         next((user32.FindWindowW('#32770', 'Termi-nous: Files on ' + n) for n in ('SSH: ' + HOST,)), 0),
                         20.0)
        fill = user32.GetDlgItem(box, ID_FILL) if box else None
        offered = bool(fill) and user32.IsWindowVisible(fill) and REF in text(fill)
        t.check(offered, 'files sidebar: the askpass box offers the host\'s KeePass entry',
                (text(box) + ' / ' + text(fill)) if box else 'no box')
        if offered:
            user32.PostMessageW(fill, BM_CLICK, 0, 0)
        t.check(wait_until(lambda: EV.logins.count('ok') >= 2, 20.0) and 'wrong' not in EV.logins,
                'filling from it signs the sidebar in', str(EV.logins))
        t.check(wait_until(lambda: EV.listed, 15.0), 'and the sidebar lists the login\'s folder', str(EV.listed))
        time.sleep(1.0)
        t.shot('ssh-password-sidebar', whole_monitor=True)
        t.press(VK_L, CTRL + SHIFT, 0.5)
        if user_window and user32.GetForegroundWindow() != user_window:
            user32.SetForegroundWindow(user_window)
        failures = t.failures
finally:
    server.close()
    if known is None:
        os.remove(KNOWN)
    else:
        with open(KNOWN, 'wb') as f:
            f.write(known)
    remove_out()
raise SystemExit(1 if failures else 0)
