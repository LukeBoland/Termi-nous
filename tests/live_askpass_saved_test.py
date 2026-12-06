# Live test of the askpass box's saved passwords: Termi-nous run as ssh's askpass program (TERMINOUS_ASKPASS), as
# tunnels and the files sidebar run it, with throwaway entries in Windows Credential Manager (removed afterwards):
#
#   - a host that names a Secret Vault entry: "Fill from vault:..." gives ssh that password;
#   - "Choose saved..." lists a generic Credential Manager entry (cred:...), and choosing it gives ssh its password
#     (saved as UTF-16, as cmdkey and most Windows programs save them);
#   - for a key's passphrase, "Fill from" isn't offered.
#
# Only messages are posted to the box (BM_CLICK, list selection); nothing is typed.
#
#   python tests\live_askpass_saved_test.py
import ctypes
import os
import random
import subprocess
import time
from ctypes import wintypes

user32 = ctypes.WinDLL('user32', use_last_error=True)
advapi32 = ctypes.WinDLL('advapi32', use_last_error=True)
EXE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'x64', 'Release', 'Termi-nous.exe')
BM_CLICK, LB_GETCOUNT, LB_GETTEXT, LB_GETTEXTLEN, LB_SETCURSEL = 0x00F5, 0x018B, 0x0189, 0x018A, 0x0186
ID_FILL, ID_CHOOSE, ID_LIST, IDOK = 142, 143, 144, 1
user32.FindWindowW.restype = wintypes.HWND
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]


class CREDENTIAL(ctypes.Structure):
    _fields_ = [('Flags', wintypes.DWORD), ('Type', wintypes.DWORD), ('TargetName', wintypes.LPWSTR),
                ('Comment', wintypes.LPWSTR), ('LastWritten', wintypes.FILETIME), ('CredentialBlobSize', wintypes.DWORD),
                ('CredentialBlob', ctypes.c_void_p), ('Persist', wintypes.DWORD), ('AttributeCount', wintypes.DWORD),
                ('Attributes', ctypes.c_void_p), ('TargetAlias', wintypes.LPWSTR), ('UserName', wintypes.LPWSTR)]


def cred_write(target, blob):
    buf = ctypes.create_string_buffer(blob, len(blob))
    c = CREDENTIAL(Type=1, TargetName=target, CredentialBlobSize=len(blob),
                   CredentialBlob=ctypes.cast(buf, ctypes.c_void_p), Persist=2, UserName='live test')
    if not advapi32.CredWriteW(ctypes.byref(c), 0):
        raise SystemExit('CredWrite failed: %d' % ctypes.get_last_error())


def cred_delete(target):
    advapi32.CredDeleteW(target, 1, 0)


TOKEN = 'tnlive%06x' % random.randrange(1 << 24)
VAULT_NAME, VAULT_PW = TOKEN + '_vault', 'vault-pw-' + TOKEN
GENERIC, GENERIC_PW = 'TN live test ' + TOKEN, 'generic-pw-' + TOKEN
checks = failures = 0


def check(ok, what, problem=''):
    global checks, failures
    checks += 1
    failures += 0 if ok else 1
    print(('ok     ' if ok else 'FAILED ') + what + ('' if ok or not problem else ': ' + problem))


def wait_for(title, seconds=8.0):
    start = time.time()
    while time.time() - start < seconds:
        h = user32.FindWindowW('#32770', title)
        if h:
            return h
        time.sleep(0.1)
    return None


def run_askpass(prompt, saved, act):
    env = dict(os.environ, TERMINOUS_ASKPASS='1', TERMINOUS_ASKPASS_TITLE='Live test ' + TOKEN,
               TERMINOUS_ASKPASS_CREDENTIAL=saved)
    p = subprocess.Popen([EXE, prompt], env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    box = wait_for('Termi-nous: Live test ' + TOKEN)
    if not box:
        p.kill()
        return None, None
    seen = act(box)
    try:
        out, _ = p.communicate(timeout=8)
    except subprocess.TimeoutExpired:
        p.kill()
        out = b''
    return out.decode('utf-8', 'replace').rstrip('\n'), seen


def visible(box, id_):
    return bool(user32.IsWindowVisible(user32.GetDlgItem(box, id_)))


user_window = user32.GetForegroundWindow()
cred_write('Termi-nous Secret: ' + VAULT_NAME, VAULT_PW.encode())
cred_write(GENERIC, GENERIC_PW.encode('utf-16-le'))
try:
    # --- A linked Secret Vault entry ---
    def fill(box):
        shown = visible(box, ID_FILL)
        user32.PostMessageW(user32.GetDlgItem(box, ID_FILL), BM_CLICK, 0, 0)
        return shown
    out, shown = run_askpass("me@web's password: ", 'vault:' + VAULT_NAME, fill)
    check(shown and out == VAULT_PW, '"Fill from vault:..." gives ssh the Secret Vault entry\'s password',
          'shown %s, got %r' % (shown, out))

    # --- Choosing a generic Credential Manager entry ---
    def choose(box):
        user32.PostMessageW(user32.GetDlgItem(box, ID_CHOOSE), BM_CLICK, 0, 0)
        picker = wait_for('Choose a Saved Password')
        if not picker:
            return 'no list'
        lst = user32.GetDlgItem(picker, ID_LIST)
        n = user32.SendMessageW(lst, LB_GETCOUNT, 0, 0)
        names = []
        for i in range(n):
            buf = ctypes.create_unicode_buffer(user32.SendMessageW(lst, LB_GETTEXTLEN, i, 0) + 1)
            user32.SendMessageW(lst, LB_GETTEXT, i, ctypes.cast(buf, ctypes.c_void_p).value)
            names.append(buf.value)
        want = 'cred:' + GENERIC
        if want in names:
            user32.SendMessageW(lst, LB_SETCURSEL, names.index(want), 0)
            user32.PostMessageW(user32.GetDlgItem(picker, IDOK), BM_CLICK, 0, 0)
        return names
    out, names = run_askpass("me@db's password: ", '', choose)
    listed = isinstance(names, list) and 'cred:' + GENERIC in names and 'vault:' + VAULT_NAME in names
    own = isinstance(names, list) and any(n.startswith('cred:Termi-nous ') for n in names)
    check(listed and not own, 'Choose saved... lists the vault (vault:) and generic (cred:) entries, not Termi-nous\'s own',
          str(names)[:200])
    check(out == GENERIC_PW, 'and choosing a generic entry (saved as UTF-16) gives ssh its password', repr(out))

    # --- A passphrase: no Fill from ---
    def passphrase(box):
        shown = visible(box, ID_FILL)
        user32.PostMessageW(box, 0x0111, 2, 0)  # Cancel
        return shown
    out, shown = run_askpass("Enter passphrase for key 'id_ed25519': ", 'vault:' + VAULT_NAME, passphrase)
    check(shown is False, 'for a key\'s passphrase, "Fill from" isn\'t offered', 'shown %s' % shown)
finally:
    cred_delete('Termi-nous Secret: ' + VAULT_NAME)
    cred_delete(GENERIC)
    if user_window:
        user32.SetForegroundWindow(user_window)
print('%d checks, %d failed' % (checks, failures))
raise SystemExit(1 if failures else 0)
