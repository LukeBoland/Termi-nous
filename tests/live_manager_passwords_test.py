# Live test of a host's saved password naming a password manager's entry (plugin API 7: the host's ReadSavedPassword,
# answered by the Password Managers plugin's ReadSecret), in the running program (see live_harness.py):
#
#   - a KeePass database made for the test with keepassxc-cli, opened by a key file alone (so no master password is
#     asked for), listed under passwordManagers.keepassDatabases;
#   - a VNC host whose passwordFrom is keepass:<database>|Lab/VNC signs in to a small VNC server here without the
#     password box;
#   - one naming an entry that isn't in the database gets the password box instead.
#
# The password is made up for the test. The database, its key file and anything Termi-nous remembered for the test's
# servers are deleted afterwards; settings.json and workspace.json are put back by the harness.
#
#   python tests\live_manager_passwords_test.py
import ctypes
import os
import random
import shutil
import stat
import subprocess
import sys
import time
from ctypes import wintypes

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'out', 'pydeps'))

from live_harness import Live, pane, user32  # noqa: E402
from vnc_test_server import VncServer  # noqa: E402

BM_CLICK, IDCANCEL = 0x00F5, 2
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.FindWindowW.restype = wintypes.HWND
advapi32 = ctypes.WinDLL('advapi32', use_last_error=True)
advapi32.CredDeleteW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD]

KP = os.path.join(os.environ['ProgramFiles'], 'KeePassXC', 'keepassxc-cli.exe')
OUT = os.path.join(os.environ['TEMP'], 'tn-manager-passwords-live')
DB, KEY = os.path.join(OUT, 'tn live.kdbx'), os.path.join(OUT, 'tn live.keyx')
PASSWORD = 'vnc%05x' % random.randrange(1 << 20)  # VNC uses 8 characters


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


if not os.path.exists(KP):
    raise SystemExit('KeePassXC (keepassxc-cli) is needed for this test.')
if os.path.exists(OUT):
    remove_out()
os.makedirs(OUT)
keepass('db-create', '--set-key-file', KEY, DB)
keepass('mkdir', '-q', '--no-password', '-k', KEY, DB, 'Lab')
keepass('add', '-q', '--no-password', '-k', KEY, '-u', 'admin', '-p', DB, 'Lab/VNC', stdin=PASSWORD + '\n')

good, missing = VncServer(PASSWORD), VncServer(PASSWORD)
user_window = user32.GetForegroundWindow()
failures = 1
try:
    settings = {
        'passwordManagers': {'keepassDatabases': [{'database': DB, 'keyFile': KEY, 'noPassword': True}]},
        'vncHosts': [
            {'name': 'VNC KeePass Good', 'host': '127.0.0.1', 'port': good.port,
             'passwordFrom': 'keepass:%s|Lab/VNC' % DB},
            {'name': 'VNC KeePass Missing', 'host': '127.0.0.1', 'port': missing.port,
             'passwordFrom': 'keepass:%s|Lab/Nothing' % DB},
        ],
    }
    with Live(tabs=[pane('Command Prompt'), pane('VNC KeePass Good'), pane('VNC KeePass Missing')], start_wait=8,
              settings=settings) as t:
        t.check(wait_until(lambda: good.results, 15.0) == ['ok'],
                'the password from the KeePass entry signs in', str(good.results))
        box = wait_until(lambda: user32.FindWindowW('#32770', 'VNC Password'), 15.0)
        t.check(bool(box) and missing.results == [],
                'an entry that isn\'t there: nothing sent, and the password box asks', str(missing.results))
        t.check(not user32.FindWindowW('#32770', 'Unlock tn live.kdbx'),
                'a database opened by its key file alone asks for no master password')
        t.shot('manager-passwords-vnc', whole_monitor=True)
        if box:
            user32.PostMessageW(user32.GetDlgItem(box, IDCANCEL), BM_CLICK, 0, 0)
            wait_until(lambda: not user32.FindWindowW('#32770', 'VNC Password'), 4.0)
        if user_window and user32.GetForegroundWindow() != user_window:
            user32.SetForegroundWindow(user_window)
        failures = t.failures
finally:
    for port in (good.port, missing.port):
        advapi32.CredDeleteW('Termi-nous VNC 127.0.0.1:%d' % port, 1, 0)
    good.close()
    missing.close()
    remove_out()
raise SystemExit(1 if failures else 0)
