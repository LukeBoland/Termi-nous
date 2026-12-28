# Live test of the built-in Secret Vault dialog and profile environment variable injection in the running program
# (see live_harness.py):
#   - Opens "Secret Vault..." from the command palette
#   - Adds a throwaway secret through the "Add Credential" sub-dialog (stored in Windows Credential Manager)
#   - Copies its "vault:<name>" reference to the clipboard (clipboard restored afterwards)
#   - Starts a Command Prompt profile configured with "environment": {"TN_VAULT_LIVE": "vault:<name>"} and verifies
#     the live shell receives the secret value without it ever appearing in settings.json
#   - Refuses to add a second secret of the same name; edits one: a new value, then a new name that keeps the value
#   - Deletes the throwaway secret through the Secret Vault dialog and verifies removal
#
#   python tests\live_secret_vault_test.py
import ctypes
import json
import os
import subprocess
import tempfile
import time
from ctypes import wintypes

from live_dialogs import click_button, message_boxes
from live_harness import DEFAULT_EXE, Live, VK_CONTROL, VK_RETURN, VK_SHIFT, get_clipboard, pane, set_clipboard, user32

VK_P = 0x50
WM_COMMAND, WM_SETTEXT, WM_GETTEXT, WM_GETTEXTLENGTH, WM_CLOSE = 0x0111, 0x000C, 0x000D, 0x000E, 0x0010
BN_CLICKED = 0
IDOK, IDCANCEL = 1, 2
WM_KEYDOWN, VK_DELETE = 0x0100, 0x2E

ID_VAULT_ADD = 501
ID_VAULT_COPY = 502
ID_VAULT_DELETE = 503
ID_VAULT_STATUS = 505
ID_VAULT_EDIT = 506
ID_VAULT_LIST = 500
ID_VAULT_FIND = 507
ID_EDIT_NAME = 521
ID_EDIT_VALUE = 523

TITLE_VAULT = 'Credentials'
TITLE_SAVE = 'Add Credential'
TITLE_EDIT = 'Edit Credential'

advapi32 = ctypes.WinDLL('advapi32')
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


def stored(name):
    """The secret's value in Windows Credential Manager, or None."""
    class Credential(ctypes.Structure):
        _fields_ = [('Flags', wintypes.DWORD), ('Type', wintypes.DWORD), ('TargetName', wintypes.LPWSTR), ('Comment', wintypes.LPWSTR),
                    ('LastWritten', wintypes.FILETIME), ('BlobSize', wintypes.DWORD), ('Blob', ctypes.c_void_p)]
    found = ctypes.POINTER(Credential)()
    if not advapi32.CredReadW(ctypes.c_wchar_p('Termi-nous Secret: ' + name), 1, 0, ctypes.byref(found)):
        return None
    try:
        return ctypes.string_at(found.contents.Blob, found.contents.BlobSize).decode()
    finally:
        advapi32.CredFree(found)


def edit(t, dlg, expected, name, value):
    """Edits the secret selected, if it is `expected`: never one of the user's own."""
    click(dlg, ID_VAULT_EDIT)
    box = wait_until(lambda: user32.FindWindowW('#32770', TITLE_EDIT), 5.0)
    if not t.check(bool(box), 'Edit... opens'):
        return False
    was = text_of(user32.GetDlgItem(box, ID_EDIT_NAME))
    empty = text_of(user32.GetDlgItem(box, ID_EDIT_VALUE)) == ''
    if not t.check(was == expected and empty, 'with its name, and without its value', '' if was == expected else 'another secret is selected'):
        click(box, IDCANCEL)
        return False
    t.shot('vault-edit')
    set_text(user32.GetDlgItem(box, ID_EDIT_NAME), name)
    set_text(user32.GetDlgItem(box, ID_EDIT_VALUE), value)
    click(box, IDOK)
    closed = wait_until(lambda: not user32.FindWindowW('#32770', TITLE_EDIT), 5.0)
    # The status is said last, after a new name has been put into the settings.
    said = wait_until(lambda: ('Saved vault:' + name) in text_of(user32.GetDlgItem(dlg, ID_VAULT_STATUS)), 20.0)
    return t.check(closed and said, 'and saves')


def main():
    secret_name = '0_tn_live_vault_%d' % os.getpid()  # the first in the list, so it is selected when that opens
    renamed = secret_name + '_New'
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

            t.check(wait_until(lambda: ('Saved vault:' + secret_name) in text_of(status), 4.0),
                    'status confirms secret saved', repr(text_of(status)))

            # 2. Copy Reference copies "vault:<name>" to clipboard.
            click(dlg, ID_VAULT_COPY)
            copied = wait_until(lambda: 'Copied vault:' in text_of(status), 4.0)
            clip = get_clipboard()
            t.check(copied and clip == 'vault:' + secret_name,
                    'Copy Reference copies vault:<name> to clipboard',
                    'status=%r clip=%r' % (text_of(status), clip))

            # A name that is taken is refused, and what it has stays.
            click(dlg, ID_VAULT_ADD)
            again = wait_until(lambda: user32.FindWindowW('#32770', TITLE_SAVE), 5.0)
            if t.check(bool(again), 'Add... opens again'):
                t.check(text_of(user32.GetDlgItem(again, ID_EDIT_NAME)) == '', 'with nothing filled in')
                set_text(user32.GetDlgItem(again, ID_EDIT_NAME), secret_name.upper())
                set_text(user32.GetDlgItem(again, ID_EDIT_VALUE), 'another')
                click(again, IDOK)
                refused = wait_until(lambda: [b for b, said in message_boxes(t.proc.pid) if 'There is already a credential named' in said], 5.0)
                t.check(bool(refused) and stored(secret_name) == secret_val, 'a name that is taken is refused')
                if refused:
                    click_button(refused[0], 'OK')
                    wait_until(lambda: not message_boxes(t.proc.pid), 4.0)
                click(again, IDCANCEL)
                wait_until(lambda: not user32.FindWindowW('#32770', TITLE_SAVE), 4.0)
            edit(t, dlg, secret_name, secret_name, 'changed')
            t.check(stored(secret_name) == 'changed', 'a new value is kept')
            edit(t, dlg, secret_name, renamed, '')
            t.check(stored(renamed) == 'changed' and stored(secret_name) is None, 'a new name keeps the value, and the old name is gone')
            used = lambda: json.load(open(t.settings_path, encoding='utf-8'))['profiles'][0]['environment']['TN_VAULT_LIVE']
            t.check(used() == 'vault:' + renamed and wait_until(lambda: 'also where it is used' in text_of(status), 3.0), 'the profile that uses it has the new name', used())
            edit(t, dlg, renamed, renamed.lower(), '')
            listed = subprocess.run(['cmdkey', '/list'], capture_output=True, text=True, check=False).stdout
            t.check(stored(renamed) == 'changed' and listed.count(secret_name) == 1 and renamed.lower() in listed,
                    'other capitals alone keep the value, in one entry')
            edit(t, dlg, renamed.lower(), secret_name, secret_val)
            t.check(stored(secret_name) == secret_val and stored(renamed) is None, 'a new name and value together')
            t.shot('vault')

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
                status2 = user32.GetDlgItem(dlg2, ID_VAULT_STATUS)
                set_text(user32.GetDlgItem(dlg2, ID_VAULT_FIND), secret_name)
                time.sleep(0.5)
                # The Delete key. The box names the secret: only the test's own is deleted.
                user32.PostMessageW(user32.GetDlgItem(dlg2, ID_VAULT_LIST), WM_KEYDOWN, VK_DELETE, 0)
                confirm = wait_until(lambda: [b for b in message_boxes(t.proc.pid) if 'Delete the credential "' in b[1]], 4.0)
                if t.check(bool(confirm), 'the Delete key asks'):
                    box, said = confirm[0]
                    own = 'Delete the credential "%s"' % secret_name in said
                    t.check(own and 'used by Vault Test CMD' in said, 'about the secret selected, and says what uses it')
                    click_button(box, 'Yes' if own else 'No')
                t.check(wait_until(lambda: ('Deleted "' + secret_name) in text_of(status2), 4.0),
                        'status confirms secret deleted', repr(text_of(status2)))
                user32.PostMessageW(dlg2, WM_CLOSE, 0, 0)
                wait_until(lambda: not user32.FindWindowW('#32770', TITLE_VAULT), 4.0)

        return 1 if t.failures else 0
    finally:
        set_clipboard(saved_clip)
        if os.path.exists(out_file):
            os.remove(out_file)
        # Not cmdkey: it refuses a name with spaces in it. Nothing to delete when every step above passed.
        for name in (secret_name, renamed):
            advapi32.CredDeleteW(ctypes.c_wchar_p('Termi-nous Secret: ' + name), 1, 0)


if __name__ == '__main__':
    raise SystemExit(main())
