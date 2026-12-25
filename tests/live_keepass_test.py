# Live test of KeePassXC in the Password Managers plugin, in the running program (see live_harness.py), with two
# made-up databases made by keepassxc-cli for the test (nothing real is typed), named in the settings:
#
#   - both locked at first, the window saying so; *Unlock...* given a wrong password (refused, still locked), then the
#     right ones, the second database also needing its key file; a third with a key file and no password ("noPassword",
#     as one with a YubiKey alone would be) opened by Unlock... without asking;
#   - the entries listed, the recycle bin's left out;
#   - Password and Enter from an entry in a group whose name has a space, its password having a space and quotes,
#     answering `set /p`; Type user name;
#   - *Lock the Password Managers Again* locking both again.
#
# Needs KeePassXC installed (its keepassxc-cli). Typing a password brings Termi-nous to the front, so afterwards the
# window that was in front is given it back.
#
#   python tests\live_keepass_test.py
import ctypes
import os
import shutil
import stat
import subprocess
import time
from ctypes import wintypes

from live_harness import VK_CONTROL, VK_RETURN, VK_SHIFT, Live, pane, user32

VK_P, VK_U = 0x50, 0x55
WM_SETTEXT, WM_GETTEXT, WM_CLOSE, BM_CLICK = 0x000C, 0x000D, 0x0010, 0x00F5
LVM_GETITEMCOUNT, LVM_GETNEXTITEM, LVNI_SELECTED = 0x1004, 0x100C, 0x0002
IDOK, ID_QUERY, ID_LIST, ID_STATUS, ID_ENTER, ID_USER, ID_UNLOCK, ID_PASSWORD = 1, 100, 101, 102, 103, 104, 105, 106
TITLE = 'Type a Password'
CLI = os.path.join(os.environ.get('ProgramFiles', r'C:\Program Files'), 'KeePassXC', 'keepassxc-cli.exe')
OUT = os.path.join(os.environ['TEMP'], 'tn-live', 'keepass')
DB, KEYED, KEY = os.path.join(OUT, 'test.kdbx'), os.path.join(OUT, 'keyed.kdbx'), os.path.join(OUT, 'keyed.key')
KEY_ONLY, ONLY_KEY = os.path.join(OUT, 'keyonly.kdbx'), os.path.join(OUT, 'keyonly.key')
PASS, KEYED_PASS = 'tn-test-pass', 'tn-keyed-pass'
MAIL_PW, MAIL_USER = 'mail pw "quoted"', 'me@example.com'

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]


def cli(args, lines):
    r = subprocess.run([CLI] + args, input='\n'.join(lines) + '\n', capture_output=True, text=True)
    if r.returncode != 0:
        raise SystemExit('keepassxc-cli %s failed: %s' % (args[0], r.stderr.strip()))


def remove_out():
    """keepassxc-cli makes key files read-only, which rmtree can't delete as they are."""
    def writable(func, path, _):
        os.chmod(path, stat.S_IWRITE)
        func(path)
    if os.path.exists(OUT):
        shutil.rmtree(OUT, onerror=writable)


def make_databases():
    remove_out()
    os.makedirs(OUT)
    cli(['db-create', '-q', '-p', '-t', '100', DB], [PASS, PASS])
    cli(['mkdir', '-q', DB, 'Work Stuff'], [PASS])
    cli(['add', '-q', '-u', 'admin', '-p', DB, 'Router'], [PASS, 'router-pw-123'])
    cli(['add', '-q', '-u', MAIL_USER, '-p', DB, 'Work Stuff/Mail server'], [PASS, MAIL_PW])
    cli(['add', '-q', '-u', 'x', '-p', DB, 'Binned entry'], [PASS, 'gone'])
    cli(['rm', '-q', DB, 'Binned entry'], [PASS])  # into the recycle bin
    cli(['db-create', '-q', '-p', '-t', '100', '--set-key-file', KEY, KEYED], [KEYED_PASS, KEYED_PASS])
    cli(['add', '-q', '-k', KEY, '-u', 'keyed-user', '-p', KEYED, 'Keyed entry'], [KEYED_PASS, 'keyed-pw'])
    cli(['db-create', '-q', '-t', '100', '--set-key-file', ONLY_KEY, KEY_ONLY], [])
    cli(['add', '-q', '-k', ONLY_KEY, '--no-password', '-u', 'only-user', '-p', KEY_ONLY, 'Key only entry'], ['only-pw'])


def set_text(hwnd, value):
    buf = ctypes.create_unicode_buffer(value)
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, ctypes.cast(buf, ctypes.c_void_p).value)


def text(hwnd):
    buf = ctypes.create_unicode_buffer(1024)
    user32.SendMessageW(hwnd, WM_GETTEXT, 1024, ctypes.cast(buf, ctypes.c_void_p).value)
    return buf.value


def wait_until(condition, seconds=6.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def read(name):
    path = os.path.join(OUT, name)
    return open(path, 'rb').read().decode('utf-8', 'replace').strip() if os.path.exists(path) else ''


if not os.path.exists(CLI):
    raise SystemExit('KeePassXC is not installed (no %s).' % CLI)
make_databases()
user_window = user32.GetForegroundWindow()
settings = {'passwordManagers': {'keepassDatabases': [DB, {'database': KEYED, 'keyFile': KEY},
                                                    {'database': KEY_ONLY, 'keyFile': ONLY_KEY, 'noPassword': True}]}}
with Live(tabs=[pane('Command Prompt', OUT)], start_wait=6, settings=settings) as t:
    def give_back():
        time.sleep(0.4)
        if user_window and user32.GetForegroundWindow() != user_window:
            user32.SetForegroundWindow(user_window)
            time.sleep(0.4)

    def status(window):
        return text(user32.GetDlgItem(window, ID_STATUS))

    def listed(window):
        """The status once the listing is done (it says how many entries)."""
        return wait_until(lambda: 'entries' in status(window) or 'Nothing found' in status(window), 20.0) and status(window)

    def count(window, query):
        set_text(user32.GetDlgItem(window, ID_QUERY), query)
        time.sleep(0.5)
        return user32.SendMessageW(user32.GetDlgItem(window, ID_LIST), LVM_GETITEMCOUNT, 0, 0)

    def open_window():
        t.press(VK_U, [VK_CONTROL, VK_SHIFT], 0.3)
        window = wait_until(lambda: user32.FindWindowW('#32770', TITLE))
        if not window:
            raise SystemExit('The password window did not open.')
        listed(window)
        return window

    def unlock(window, name, password):
        user32.PostMessageW(user32.GetDlgItem(window, ID_UNLOCK), BM_CLICK, 0, 0)
        box = wait_until(lambda: user32.FindWindowW('#32770', 'Unlock ' + name), 4.0)
        if not box:
            return False
        set_text(user32.GetDlgItem(box, ID_PASSWORD), password)
        user32.PostMessageW(user32.GetDlgItem(box, IDOK), BM_CLICK, 0, 0)
        wait_until(lambda: not user32.FindWindowW('#32770', 'Unlock ' + name), 4.0)
        time.sleep(0.5)
        listed(window)
        return True

    window = open_window()
    s = status(window)
    t.check('test.kdbx is locked' in s and 'keyed.kdbx is locked' in s, 'both databases locked at first', s)
    t.check(user32.IsWindowVisible(user32.GetDlgItem(window, ID_UNLOCK)), 'and Unlock... shown')

    t.check(unlock(window, 'test.kdbx', 'not-the-password'), 'Unlock... asks for test.kdbx\'s password')
    s = status(window)
    t.check('didn\'t open' in s and 'test.kdbx is locked' in s, 'a wrong password: refused, still locked', s)

    t.check(unlock(window, 'test.kdbx', PASS), 'the right password')
    s = status(window)
    t.check('test.kdbx is locked' not in s and 'keyed.kdbx is locked' in s, 'test.kdbx open, keyed.kdbx still locked', s)
    t.check(count(window, 'Mail server') == 1 and count(window, 'Router admin') == 1, 'its entries listed, with user names')
    t.check(count(window, 'Binned entry') == 0, 'the recycle bin\'s left out')

    t.check(unlock(window, 'keyed.kdbx', KEYED_PASS), 'keyed.kdbx\'s password')
    s = status(window)
    t.check('keyed.kdbx is locked' not in s and 'keyonly.kdbx is locked' in s, 'keyed.kdbx open too, with its key file', s)
    t.check(count(window, 'Keyed entry keyed-user') == 1, 'its entry listed')

    user32.PostMessageW(user32.GetDlgItem(window, ID_UNLOCK), BM_CLICK, 0, 0)
    asked = wait_until(lambda: user32.FindWindowW('#32770', 'Unlock keyonly.kdbx'), 2.0)
    t.check(not asked, "keyonly.kdbx, with no password: Unlock... asks for none")
    if asked:
        user32.PostMessageW(asked, WM_CLOSE, 0, 0)
    time.sleep(0.5)
    listed(window)
    s = status(window)
    t.check('is locked' not in s and count(window, 'Key only entry only-user') == 1, 'and opens it, its entry listed', s)
    t.shot('keepass-1-listed')
    user32.PostMessageW(window, WM_CLOSE, 0, 0)
    wait_until(lambda: not user32.FindWindowW('#32770', TITLE), 3.0)
    give_back()

    def use(query, button):
        window = open_window()
        n = count(window, query)
        wait_until(lambda: user32.SendMessageW(user32.GetDlgItem(window, ID_LIST), LVM_GETNEXTITEM, -1, LVNI_SELECTED) == 0, 3.0)
        user32.PostMessageW(user32.GetDlgItem(window, button), BM_CLICK, 0, 0)
        closed = wait_until(lambda: not user32.FindWindowW('#32770', TITLE), 8.0)
        if not closed:
            print('       status: %s' % status(window), flush=True)
            user32.PostMessageW(window, WM_CLOSE, 0, 0)
        give_back()
        return n == 1 and closed

    t.run('set /p X=', wait=0.8)
    t.check(use('Mail server', ID_ENTER), 'Password and Enter from Work Stuff/Mail server: the window closes')
    time.sleep(0.8)
    t.run('>"%s" echo %%X%%' % os.path.join(OUT, 'pw.txt'), wait=1.2)
    t.check(read('pw.txt') == MAIL_PW, 'and the prompt got the password, whole', ascii(read('pw.txt')))

    t.send_text('>"%s" echo ' % os.path.join(OUT, 'user.txt'))
    time.sleep(1.0)  # taken before Ctrl+Shift go down: a space with Ctrl held is dropped
    t.check(use('Mail server', ID_USER), 'Type user name: the window closes')
    t.press(VK_RETURN, wait=1.2)
    t.check(read('user.txt') == MAIL_USER, 'and the user name was typed', read('user.txt') or 'nothing written')

    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.6)
    t.send_text('Lock the Password Managers Again')
    time.sleep(0.4)
    t.press(VK_RETURN, wait=1.0)
    give_back()
    window = open_window()
    s = status(window)
    t.check('test.kdbx is locked' in s and 'keyed.kdbx is locked' in s and 'keyonly.kdbx is locked' in s,
            'Lock the Password Managers Again: all locked', s)
    t.check(count(window, 'Mail server') == 0, 'and their entries gone')
    t.shot('keepass-2-locked')
    user32.PostMessageW(window, WM_CLOSE, 0, 0)
    wait_until(lambda: not user32.FindWindowW('#32770', TITLE), 3.0)
    give_back()
    failures = t.failures
remove_out()
raise SystemExit(1 if failures else 0)
