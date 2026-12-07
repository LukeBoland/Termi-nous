# Live test of an SSH host's saved password naming a password manager's entry, in the running program (see
# live_harness.py). ssh asks for passwords through Termi-nous run again (askpass), which has no plugins; the SSH
# plugin's broker in the running Termi-nous reads the entry for it (TERMINOUS_ASKPASS_BROKER, kAskPassRequest):
#
#   - a tunnel that starts with Termi-nous goes to a small SSH server here (paramiko, in out\pydeps) that takes only a
#     made-up password; the host's passwordFrom is keepass:<database>|Lab/SSH, a KeePass database made for the test
#     with keepassxc-cli and opened by a key file alone;
#   - the askpass box offers "Fill from keepass:...", and choosing it signs in with the entry's password: the server
#     sees it, and the tunnel opens;
#   - an askpass run with the broker's window but a made-up token gets nothing: it says so, and the server sees no
#     other sign-in.
#
# Only messages are posted to the boxes (BM_CLICK); nothing is typed. ~/.ssh/known_hosts gets the test server's key
# when its question is answered, and is put back afterwards. The database, its key file and the server go too;
# settings.json and workspace.json are put back by the harness.
#
#   python tests\live_ssh_manager_password_test.py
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

from live_harness import Live, pane, user32  # noqa: E402

BM_CLICK, IDOK, IDCANCEL, ID_FILL = 0x00F5, 1, 2, 142
WM_GETTEXT = 0x000D
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.FindWindowW.restype = wintypes.HWND
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM

KP = os.path.join(os.environ['ProgramFiles'], 'KeePassXC', 'keepassxc-cli.exe')
EXE = os.path.join(HERE, '..', 'x64', 'Release', 'Termi-nous.exe')
OUT = os.path.join(os.environ['TEMP'], 'tn-ssh-manager-live')
DB, KEY = os.path.join(OUT, 'tn ssh.kdbx'), os.path.join(OUT, 'tn ssh.keyx')
KNOWN = os.path.join(os.path.expanduser('~'), '.ssh', 'known_hosts')
PASSWORD = 'tn-%08x' % random.randrange(1 << 32)
TUNNEL = 'Manager password test'
TITLE = 'Termi-nous: Tunnel ' + TUNNEL


class Server(paramiko.ServerInterface):
    def __init__(self, tries):
        self.tries = tries

    def get_allowed_auths(self, username):
        return 'password'

    def check_auth_password(self, username, password):
        ok = username == 'tester' and password == PASSWORD
        self.tries.append('ok' if ok else 'wrong')
        return paramiko.AUTH_SUCCESSFUL if ok else paramiko.AUTH_FAILED

    def check_global_request(self, kind, msg):
        return True

    def check_channel_request(self, kind, chanid):
        return paramiko.OPEN_SUCCEEDED


class SshServer:
    def __init__(self):
        self.key = paramiko.RSAKey.generate(2048)
        self.tries = []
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
            self.transports.append(t)
            try:
                t.start_server(server=Server(self.tries))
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


def prompt_text(box):
    """What an askpass box asks: the text of its Static controls."""
    found = []
    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def each(child, _):
        cls = ctypes.create_unicode_buffer(32)
        user32.GetClassNameW(child, cls, 32)
        if cls.value == 'Static':
            found.append(text(child))
        return True
    user32.EnumChildWindows(box, proc(each), 0)
    return '\n'.join(f for f in found if f)


def fill_button(box):
    button = user32.GetDlgItem(box, ID_FILL)
    return button if button and user32.IsWindowVisible(button) else None


if not os.path.exists(KP):
    raise SystemExit('KeePassXC (keepassxc-cli) is needed for this test.')
if os.path.exists(OUT):
    remove_out()
os.makedirs(OUT)
keepass('db-create', '--set-key-file', KEY, DB)
keepass('mkdir', '-q', '--no-password', '-k', KEY, DB, 'Lab')
keepass('add', '-q', '--no-password', '-k', KEY, '-u', 'tester', '-p', DB, 'Lab/SSH', stdin=PASSWORD + '\n')
known = open(KNOWN, 'rb').read() if os.path.exists(KNOWN) else None
server = SshServer()
listen = random.randrange(20000, 40000)
ref = 'keepass:%s|Lab/SSH' % DB
failures = 1
try:
    settings = lambda s: {
        'passwordManagers': {'keepassDatabases': [{'database': DB, 'keyFile': KEY, 'noPassword': True}]},
        'hosts': list(s.get('hosts', [])) + [{'name': 'Manager test host', 'host': '127.0.0.1', 'port': server.port,
                                              'user': 'tester', 'passwordFrom': ref}],
        'tunnels': [{'name': TUNNEL, 'host': 'Manager test host', 'type': 'local', 'listenPort': listen,
                     'targetHost': 'localhost', 'targetPort': 9, 'autoStart': True}],
    }
    with Live(tabs=[pane('Command Prompt')], start_wait=6, settings=settings) as t:
        # Questions before the password: the server's new host key (yes), and the passphrase of any key of the
        # user's in ~/.ssh that ssh tries first, unless the SSH agent has it (cancelled: ssh moves on to the
        # password). The box for the password is the one offering to fill from the saved entry.
        box, asked = None, []
        for _ in range(6):
            box = wait_until(lambda: user32.FindWindowW('#32770', TITLE), 20.0)
            if not box or fill_button(box):
                break
            question = prompt_text(box)
            asked.append(question.splitlines()[-1] if question else '?')
            answer = IDOK if '(yes/no' in question else IDCANCEL
            user32.PostMessageW(user32.GetDlgItem(box, answer), BM_CLICK, 0, 0)
            wait_until(lambda: not user32.IsWindow(box), 5.0)
        if asked:
            print('answered first: ' + ' | '.join(asked), flush=True)
        fill = fill_button(box) if box else None
        t.check(bool(fill) and ref in text(fill), 'the password box offers the KeePass entry',
                text(fill) if fill else ('a box without it: ' + prompt_text(box)) if box else 'no box')
        if fill:
            user32.PostMessageW(fill, BM_CLICK, 0, 0)
        t.check(wait_until(lambda: 'ok' in server.tries, 20.0) == True and 'wrong' not in server.tries,
                'filling from it signs in with the entry\'s password, through the running Termi-nous', str(server.tries))
        t.check(not user32.FindWindowW('#32770', TITLE), 'and the box is gone')
        t.shot('ssh-manager-password', whole_monitor=True)

        # A request with the broker's window but a token of its own gets nothing.
        broker = user32.FindWindowW('TermiNousAskPassBroker', None)
        t.check(bool(broker), 'the SSH plugin has its broker window')
        env = dict(os.environ, TERMINOUS_ASKPASS='1', TERMINOUS_ASKPASS_TITLE='Forged token',
                   TERMINOUS_ASKPASS_CREDENTIAL=ref, TERMINOUS_ASKPASS_BROKER='%d:%032x' % (broker or 0, 7))
        p = subprocess.Popen([EXE, "tester@127.0.0.1's password:"], env=env, stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL)
        forged = wait_until(lambda: user32.FindWindowW('#32770', 'Termi-nous: Forged token'), 10.0)
        if forged and fill_button(forged):
            user32.PostMessageW(fill_button(forged), BM_CLICK, 0, 0)
        warning = wait_until(lambda: user32.FindWindowW('#32770', 'Termi-nous'), 10.0)
        t.check(bool(warning), 'a made-up token: the box says the password couldn\'t be got')
        if warning:
            user32.PostMessageW(user32.GetDlgItem(warning, 2) or user32.GetDlgItem(warning, IDOK), BM_CLICK, 0, 0)
        if forged:
            wait_until(lambda: not user32.FindWindowW('#32770', 'Termi-nous'), 4.0)
            user32.PostMessageW(user32.GetDlgItem(forged, IDCANCEL), BM_CLICK, 0, 0)
        try:
            out, _ = p.communicate(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
            out, _ = p.communicate()
        t.check(PASSWORD.encode() not in out and server.tries.count('ok') == 1, 'and ssh is given nothing',
                str(server.tries))
        failures = t.failures
finally:
    server.close()
    if known is None:
        if os.path.exists(KNOWN):
            os.remove(KNOWN)
    else:
        with open(KNOWN, 'wb') as f:
            f.write(known)
    remove_out()
raise SystemExit(1 if failures else 0)
