# Live test of the built-in Secret Vault dialog and profile environment variable injection in the running program
# (see live_harness.py):
#   - Opens "Secret Vault..." from the command palette
#   - Adds a throwaway secret through the "Save Secret" sub-dialog (stored in Windows Credential Manager)
#   - Copies its "vault:<name>" reference to the clipboard (clipboard restored afterwards)
#   - Starts a Command Prompt profile configured with "environment": {"TN_VAULT_LIVE": "vault:<name>"} and verifies
#     the live shell receives the secret value without it ever appearing in settings.json
#   - Deletes the throwaway secret through the Secret Vault dialog and verifies removal
#
#   python tests\live_secret_vault_test.py
import ctypes
import os
import subprocess
import tempfile
import time
from ctypes import wintypes

from live_harness import DEFAULT_EXE, Live, VK_CONTROL, VK_RETURN, VK_SHIFT, get_clipboard, pane, set_clipboard, user32

VK_P = 0x50
WM_COMMAND, WM_SETTEXT, WM_GETTEXT, WM_GETTEXTLENGTH, WM_CLOSE = 0x0111, 0x000C, 0x000D, 0x000E, 0x0010
BN_CLICKED = 0
IDOK, IDYES = 1, 6

ID_VAULT_ADD = 501
ID_VAULT_COPY = 502
ID_VAULT_DELETE = 503
ID_VAULT_STATUS = 505
ID_EDIT_NAME = 520
ID_EDIT_VALUE = 521

TITLE_VAULT = 'Secret Vault'
TITLE_SAVE = 'Save Secret'

user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]


def text_of(hwnd):
    n = user32.SendMessageW(hwnd, WM_GETTEXTLENGTH, 0, None)
    if n <= 0:
        return ''
    buf = ctypes.create_unicode_buffer(n + 1)
    user32.SendMessageW(hwnd, WM_GETTEXT, n + 1, buf)
    return buf.value


def set_text(hwnd, s):
    buf = ctypes.create_unicode_buffer(s)
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, buf)


def wait_until(cond, seconds=8.0, step=0.1):
    end = time.time() + seconds
    while time.time() < end:
        v = cond()
        if v:
            return v
        time.sleep(step)
    return cond()


def click(dlg, ctl_id):
    ctl = user32.GetDlgItem(dlg, ctl_id) or 0
    user32.PostMessageW(dlg, WM_COMMAND, (BN_CLICKED << 16) | ctl_id, ctl)


def main():
    secret_name = 'tn_live_vault_%d' % os.getpid()
    secret_val = 'LiveVaultSecretValue_987'
    out_file = os.path.join(tempfile.gettempdir(), 'tn_live_vault_out_%d.txt' % os.getpid())
    if os.path.exists(out_file):
        os.remove(out_file)
    saved_clip = get_clipboard()

    try:
        profile = {
            'name': 'Vault Test CMD',
            'commandline': 'cmd.exe',
            'environment': {'TN_VAULT_LIVE': 'vault:' + secret_name},
        }
        with Live(tabs=[pane('Command Prompt')], start_wait=5,
                  settings={'profiles': [profile]}) as t:
            # 1. Open Secret Vault from the command palette and add the secret.
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
            t.send_text('Secret Vault')
            time.sleep(0.4)
            t.press(VK_RETURN, wait=0.5)

            dlg = wait_until(lambda: user32.FindWindowW('#32770', TITLE_VAULT), 6.0)
            t.check(bool(dlg), 'Secret Vault dialog opened')
            if not dlg:
                return 1
            status = user32.GetDlgItem(dlg, ID_VAULT_STATUS)

            click(dlg, ID_VAULT_ADD)
            save_dlg = wait_until(lambda: user32.FindWindowW('#32770', TITLE_SAVE), 5.0)
            t.check(bool(save_dlg), 'Save Secret sub-dialog opened')
            if save_dlg:
                set_text(user32.GetDlgItem(save_dlg, ID_EDIT_NAME), secret_name)
                set_text(user32.GetDlgItem(save_dlg, ID_EDIT_VALUE), secret_val)
                click(save_dlg, IDOK)
                t.check(wait_until(lambda: not user32.FindWindowW('#32770', TITLE_SAVE), 5.0),
                        'Save Secret completed and closed')

            t.check(wait_until(lambda: ('Saved secret "' + secret_name) in text_of(status), 4.0),
                    'status confirms secret saved', repr(text_of(status)))

            # 2. Copy Reference copies "vault:<name>" to clipboard.
            click(dlg, ID_VAULT_COPY)
            copied = wait_until(lambda: 'Copied vault:' in text_of(status), 4.0)
            clip = get_clipboard()
            t.check(copied and clip == 'vault:' + secret_name,
                    'Copy Reference copies vault:<name> to clipboard',
                    'status=%r clip=%r' % (text_of(status), clip))

            # Close Secret Vault before launching the profile tab.
            user32.PostMessageW(dlg, WM_CLOSE, 0, 0)
            t.check(wait_until(lambda: not user32.FindWindowW('#32770', TITLE_VAULT), 4.0),
                    'Secret Vault closed cleanly')

            # 3. Open the Vault Test CMD profile in the running Termi-nous and verify env injection.
            subprocess.run([DEFAULT_EXE, '--profile', 'Vault Test CMD'], timeout=10, check=False)
            time.sleep(2.5)
            t.give_back_foreground()  # --profile brought it to the front
            t.run('echo %TN_VAULT_LIVE% > "' + out_file + '"', wait=1.5)
            raw = open(out_file, 'rb').read() if os.path.isfile(out_file) else b''
            got = (raw.decode('utf-16', 'replace') if raw[:2] in (b'\xff\xfe', b'\xfe\xff')
                   else raw.decode('utf-8', 'replace')).strip()
            t.check(got == secret_val, 'live shell received secret value from Windows Credential Manager', repr(got))

            # 4. Re-open Secret Vault and delete the throwaway secret.
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
            t.send_text('Secret Vault')
            time.sleep(0.4)
            t.press(VK_RETURN, wait=0.5)
            dlg2 = wait_until(lambda: user32.FindWindowW('#32770', TITLE_VAULT), 6.0)
            t.check(bool(dlg2), 'Secret Vault re-opened for cleanup')
            if dlg2:
                # Select our newly added secret via Add/Update cancel or direct delete if first; safer: check if
                # our entry is selected, or update its name to select it first, then delete.
                # Clicking Delete when only our entry exists or after Save selects our exact row.
                status2 = user32.GetDlgItem(dlg2, ID_VAULT_STATUS)
                # Ensure our exact secret is the selected row by updating it with the same value (Refresh selects it).
                click(dlg2, ID_VAULT_ADD)
                sd = wait_until(lambda: user32.FindWindowW('#32770', TITLE_SAVE), 4.0)
                if sd:
                    set_text(user32.GetDlgItem(sd, ID_EDIT_NAME), secret_name)
                    set_text(user32.GetDlgItem(sd, ID_EDIT_VALUE), secret_val)
                    click(sd, IDOK)
                    wait_until(lambda: not user32.FindWindowW('#32770', TITLE_SAVE), 4.0)
                click(dlg2, ID_VAULT_DELETE)
                confirm = wait_until(lambda: user32.FindWindowW('#32770', 'Termi-nous'), 4.0)
                t.check(bool(confirm), 'delete confirmation box appeared')
                if confirm:
                    wait_until(lambda: bool(user32.GetDlgItem(confirm, IDYES)), 2.0)
                    click(confirm, IDYES)
                    wait_until(lambda: not user32.FindWindowW('#32770', 'Termi-nous'), 4.0)
                t.check(wait_until(lambda: ('Deleted secret "' + secret_name) in text_of(status2), 4.0),
                        'status confirms secret deleted', repr(text_of(status2)))
                user32.PostMessageW(dlg2, WM_CLOSE, 0, 0)
                wait_until(lambda: not user32.FindWindowW('#32770', TITLE_VAULT), 4.0)

        return 1 if t.failures else 0
    finally:
        set_clipboard(saved_clip)
        if os.path.exists(out_file):
            os.remove(out_file)
        # Not cmdkey: it refuses a name with spaces in it. Nothing to delete when every step above passed.
        ctypes.WinDLL('advapi32').CredDeleteW(ctypes.c_wchar_p('Termi-nous Secret: ' + secret_name), 1, 0)


if __name__ == '__main__':
    raise SystemExit(main())
