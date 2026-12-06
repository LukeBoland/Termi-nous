# Live test of Everything Search's "Upload to SFTP" (plugin API 5: InvokePluginAction to the SSH plugin), in the
# running program (see live_harness.py), against the test sshd in WSL's Ubuntu (wsl_test_servers.sh), with Everything
# running:
#
#   - in a Command Prompt tab the button is off (there is no SSH session to send to);
#   - in an SSH tab, a file found by Everything goes to the folder the remote files sidebar shows for it (the shell
#     cds to a new folder in /tmp and says so with OSC 7), the sidebar being shown for it;
#   - a folder found by Everything goes too, after the sidebar's question (answered Yes), with what is in it.
#
# A throwaway key, the server's host key added to ~/.ssh/known_hosts for the test (put back afterwards), files in
# %TEMP%\tn-live with a made-up name, and the folder in WSL's /tmp, all removed afterwards, as are the servers.
#
#   python tests\live_everything_upload_test.py
import ctypes
import os
import random
import shutil
import subprocess
import time
from ctypes import wintypes

from live_harness import VK_CONTROL, VK_SHIFT, VK_TAB, Live, pane, user32

VK_J = 0x4A
WM_SETTEXT, WM_GETTEXT, WM_CLOSE, BM_CLICK = 0x000C, 0x000D, 0x0010, 0x00F5
ID_QUERY, ID_STATUS, ID_UPLOAD, IDYES = 100, 102, 109, 6
TITLE = 'Find Files with Everything'

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.FindWindowW.restype = wintypes.HWND
user32.IsWindowEnabled.argtypes = [wintypes.HWND]
EnumProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

T = os.path.join(os.environ['TEMP'], 'tn-live')
TOKEN = 'tnup%06x' % random.randrange(1 << 24)
LOCAL = os.path.join(T, 'upload', TOKEN)
FILE = os.path.join(LOCAL, TOKEN + '-file.txt')
FOLDER = os.path.join(LOCAL, TOKEN + '-folder')
REMOTE = '/tmp/' + TOKEN
KEY = os.path.join(T, 'upload-key')
KNOWN = os.path.join(os.environ['USERPROFILE'], '.ssh', 'known_hosts')


def wsl_path(path):
    path = os.path.abspath(path).replace('\\', '/')
    return '/mnt/' + path[0].lower() + path[2:]


SERVERS = wsl_path(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'wsl_test_servers.sh'))


def wsl(*command):
    r = subprocess.run(['wsl.exe', '-d', 'Ubuntu', '-e'] + list(command), capture_output=True, text=True, timeout=60)
    return r.returncode, r.stdout


def wait_until(condition, seconds=6.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def set_text(hwnd, value):
    buf = ctypes.create_unicode_buffer(value)
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, ctypes.cast(buf, ctypes.c_void_p).value)


def text(hwnd):
    buf = ctypes.create_unicode_buffer(1024)
    user32.SendMessageW(hwnd, WM_GETTEXT, 1024, ctypes.cast(buf, ctypes.c_void_p).value)
    return buf.value


def question_box(pid):
    """A Termi-nous message box of the test's own copy, if one is up."""
    found = []

    def each(h, _):
        cls, title = ctypes.create_unicode_buffer(64), ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(h, cls, 64)
        user32.GetWindowTextW(h, title, 64)
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(h, ctypes.byref(owner))
        if cls.value == '#32770' and title.value == 'Termi-nous' and owner.value == pid and user32.IsWindowVisible(h):
            found.append(h)
        return True

    user32.EnumWindows(EnumProc(each), 0)
    return found[0] if found else None


def remote_exists(path, kind='-f'):
    return wsl('test', kind, path)[0] == 0


os.makedirs(os.path.join(FOLDER, 'inner'))
open(FILE, 'w').write('uploaded from Everything\n')
open(os.path.join(FOLDER, 'a.txt'), 'w').write('a\n')
open(os.path.join(FOLDER, 'inner', 'b.txt'), 'w').write('b\n')
for p in (KEY, KEY + '.pub'):
    if os.path.exists(p):
        os.remove(p)
subprocess.run(['ssh-keygen.exe', '-q', '-t', 'ed25519', '-N', '', '-f', KEY], check=True)
known_before = open(KNOWN, 'rb').read() if os.path.exists(KNOWN) else None
keep = subprocess.Popen(['wsl.exe', '-d', 'Ubuntu', '--', 'sleep', '900'])
user_window = user32.GetForegroundWindow()
failures = 1
try:
    rc, out = wsl('bash', SERVERS, 'start', wsl_path(KEY + '.pub'))
    if rc != 0:
        raise SystemExit('the test servers did not start: ' + out)
    hk = wsl('bash', '-c', 'cat ~/.cache/tn-live-servers/host_key.pub')[1].split()
    os.makedirs(os.path.dirname(KNOWN), exist_ok=True)
    with open(KNOWN, 'ab') as f:
        f.write(('\n[127.0.0.1]:2222 %s %s\n' % (hk[0], hk[1])).encode())
    user = wsl('whoami')[1].strip()
    host = {'name': 'Upload (live test)', 'host': '127.0.0.1', 'port': 2222, 'user': user, 'identityFile': KEY}
    # Command Prompt's section comes before SSH's, so Ctrl+Tab goes from it to the SSH tab.
    with Live(tabs=[pane('Command Prompt'), pane('SSH: ' + host['name'])], start_wait=8, settings={'hosts': [host]}) as t:

        def give_back():
            if user_window and user32.GetForegroundWindow() != user_window:
                user32.SetForegroundWindow(user_window)
                time.sleep(0.4)

        def open_dialog(query):
            t.press(VK_J, [VK_CONTROL, VK_SHIFT], 0.3)
            dialog = wait_until(lambda: user32.FindWindowW('#32770', TITLE))
            if not dialog:
                raise SystemExit('The Everything window did not open.')
            set_text(user32.GetDlgItem(dialog, ID_QUERY), query)
            wait_until(lambda: text(user32.GetDlgItem(dialog, ID_STATUS)).startswith('1 match'), 5.0)
            return dialog

        def close_dialog(dialog):
            user32.PostMessageW(dialog, WM_CLOSE, 0, 0)
            wait_until(lambda: not user32.FindWindowW('#32770', TITLE), 3.0)
            give_back()

        def upload(query):
            """Upload to SFTP, again while the sidebar is still connecting; the dialog's last status, or '' if it closed."""
            dialog = open_dialog(query)
            status = ''
            for _ in range(10):
                user32.PostMessageW(user32.GetDlgItem(dialog, ID_UPLOAD), BM_CLICK, 0, 0)
                if wait_until(lambda: not user32.FindWindowW('#32770', TITLE), 2.0):
                    give_back()
                    return ''
                status = text(user32.GetDlgItem(dialog, ID_STATUS))
                if 'still connecting' not in status:
                    break
                time.sleep(1.5)
            close_dialog(dialog)
            return status

        # --- No SSH session: the button is off ---
        dialog = open_dialog(TOKEN + '-file')
        enabled = user32.IsWindowEnabled(user32.GetDlgItem(dialog, ID_UPLOAD))
        t.check(not enabled, 'in a Command Prompt tab, Upload to SFTP is off')
        close_dialog(dialog)

        # --- The SSH tab, in a new folder, said with OSC 7 ---
        t.press(VK_TAB, [VK_CONTROL], 1.5)
        t.run("mkdir -p %s && cd %s && printf '\\033]7;file://%%s%%s\\033\\\\' \"$(hostname)\" \"$PWD\"" % (REMOTE, REMOTE),
              wait=2.5)

        status = upload(TOKEN + '-file')
        landed = wait_until(lambda: remote_exists(REMOTE + '/' + TOKEN + '-file.txt'), 8.0)
        t.check(status == '' and landed, 'a file found by Everything is uploaded to the SSH tab\'s folder', status)
        if not landed:
            print('  home has it instead: %s' % remote_exists('$HOME/' + TOKEN + '-file.txt'))
        t.shot('everything-upload-file')

        # --- A folder: the sidebar asks first ---
        dialog = open_dialog(TOKEN + '-folder')
        user32.PostMessageW(user32.GetDlgItem(dialog, ID_UPLOAD), BM_CLICK, 0, 0)
        box = wait_until(lambda: question_box(t.proc.pid), 6.0)
        texts = ['']
        if box:
            # The text of the box's message: its longest Static.
            def each(h, _):
                cls = ctypes.create_unicode_buffer(32)
                user32.GetClassNameW(h, cls, 32)
                if cls.value == 'Static' and len(text(h)) > len(texts[0]):
                    texts[0] = text(h)
                return True
            user32.EnumChildWindows(box, EnumProc(each), 0)
        question = texts[0]
        if box:
            user32.PostMessageW(user32.GetDlgItem(box, IDYES), BM_CLICK, 0, 0)
        t.check(box is not None and TOKEN + '-folder' in question and '2 files' in question,
                'a folder: the sidebar asks first, saying what and how much', question.replace('\n', ' | '))
        wait_until(lambda: not user32.FindWindowW('#32770', TITLE), 3.0)
        give_back()
        landed = wait_until(lambda: remote_exists(REMOTE + '/' + TOKEN + '-folder/inner/b.txt'), 10.0)
        t.check(landed and remote_exists(REMOTE + '/' + TOKEN + '-folder/a.txt'),
                'and once answered Yes, the folder is uploaded with what is in it')
        t.shot('everything-upload-folder')
        t.run('cd ~ && exit', wait=1.5)
        failures = t.failures
finally:
    wsl('rm', '-rf', REMOTE)
    wsl('bash', '-c', 'rm -rf "$HOME/%s"*' % TOKEN)
    if known_before is not None:
        open(KNOWN, 'wb').write(known_before)
    elif os.path.exists(KNOWN):
        os.remove(KNOWN)
    wsl('bash', SERVERS, 'stop')
    keep.kill()
    shutil.rmtree(os.path.join(T, 'upload'), ignore_errors=True)
    for p in (KEY, KEY + '.pub'):
        if os.path.exists(p):
            os.remove(p)
print('put back: %s' % (known_before is None or open(KNOWN, 'rb').read() == known_before))
raise SystemExit(1 if failures else 0)
