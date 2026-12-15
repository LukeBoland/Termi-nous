# Live test of the SSH Keys & Known Hosts dialog in the running program (see live_harness.py), using a temporary
# sshDirectory in settings.json so the user's real ~/.ssh is never touched:
#   - Opens "SSH Keys and Known Hosts..." from the command palette
#   - Verifies initial known_hosts entries are listed
#   - Generates a new Ed25519 key through the Generate SSH Key sub-dialog
#   - Copies its public key to the clipboard and verifies it matches id_ed25519.pub (clipboard restored afterwards)
#   - Removes one known_hosts entry (confirming the prompt) and verifies comments and the other entry remain
#   - Deletes the generated key (confirming the prompt) and verifies private + .pub files are removed
#
#   python tests\live_ssh_keys_test.py
import ctypes
import os
import shutil
import tempfile
import subprocess
import time
from ctypes import wintypes

from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, get_clipboard, pane, set_clipboard, user32

VK_P = 0x50
WM_COMMAND, WM_SETTEXT, WM_GETTEXT, WM_GETTEXTLENGTH, WM_CLOSE = 0x0111, 0x000C, 0x000D, 0x000E, 0x0010
BN_CLICKED = 0
IDOK, IDCANCEL, IDYES = 1, 2, 6

ID_KEY_GEN = 401
ID_KEY_COPY = 403
ID_KEY_DELETE = 404
ID_HOST_REMOVE = 421
ID_STATUS = 423
ID_GEN_NAME, ID_GEN_COMMENT, ID_GEN_PASS, ID_GEN_CONFIRM = 451, 452, 453, 454
LOCKED_PASS = 'live-pass 1'  # made up for the test

TITLE_KEYS = 'SSH Keys & Known Hosts'
TITLE_GEN = 'Generate SSH Key'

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
    ctl = user32.GetDlgItem(dlg, ctl_id)
    user32.PostMessageW(dlg, WM_COMMAND, (BN_CLICKED << 16) | ctl_id, ctl)


def main():
    ssh_dir = tempfile.mkdtemp(prefix='tn_live_ssh_keys_')
    kh_path = os.path.join(ssh_dir, 'known_hosts')
    with open(kh_path, 'w', encoding='utf-8') as f:
        f.write('# Keep this comment\n')
        f.write('alpha.example ssh-ed25519 YWJj\n')
        f.write('beta.example ssh-ed25519 YWJj\n')
    saved_clip = get_clipboard()

    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5,
                  settings={'sshDirectory': ssh_dir}) as t:
            # Open command palette and run "SSH Keys and Known Hosts..."
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
            t.send_text('SSH Keys and Known Hosts')
            time.sleep(0.4)
            t.press(VK_RETURN, wait=0.5)

            dlg = wait_until(lambda: user32.FindWindowW('#32770', TITLE_KEYS), 6.0)
            t.check(bool(dlg), 'SSH Keys & Known Hosts dialog opened')
            if not dlg:
                return 1

            status = user32.GetDlgItem(dlg, ID_STATUS)
            st0 = text_of(status)
            t.check('0 keys, 2 known hosts' in st0, 'initial list shows 0 keys and 2 known hosts', repr(st0))

            # 1. Generate a new Ed25519 key through the sub-dialog.
            click(dlg, ID_KEY_GEN)
            gen = wait_until(lambda: user32.FindWindowW('#32770', TITLE_GEN), 5.0)
            t.check(bool(gen), 'Generate SSH Key sub-dialog opened')
            if gen:
                set_text(user32.GetDlgItem(gen, ID_GEN_COMMENT), 'live@termi-nous')
                click(gen, IDOK)
                gen_closed = wait_until(lambda: not user32.FindWindowW('#32770', TITLE_GEN), 10.0)
                t.check(gen_closed, 'Generate SSH Key completed and closed')

            priv_path = os.path.join(ssh_dir, 'id_ed25519')
            pub_path = priv_path + '.pub'
            t.check(os.path.isfile(priv_path) and os.path.isfile(pub_path),
                    'id_ed25519 and id_ed25519.pub created in sshDirectory')
            t.check('Generated id_ed25519' in text_of(status),
                    'status reports generated key', repr(text_of(status)))

            # 2. Copy Public Key matches id_ed25519.pub.
            expected_pub = open(pub_path, encoding='utf-8').read().strip() if os.path.isfile(pub_path) else ''
            click(dlg, ID_KEY_COPY)
            copied = wait_until(lambda: 'Copied public key' in text_of(status), 4.0)
            clip = get_clipboard().strip()
            t.check(copied and clip == expected_pub and 'live@termi-nous' in clip,
                    'Copy Public Key copies exact .pub contents to clipboard',
                    'status=%r clip=%r' % (text_of(status), clip[:80]))

            # 3. Remove first known_hosts entry and confirm the prompt.
            click(dlg, ID_HOST_REMOVE)
            confirm = wait_until(lambda: user32.FindWindowW('#32770', 'Termi-nous'), 4.0)
            t.check(bool(confirm), 'known_hosts removal confirmation box appeared')
            if confirm:
                click(confirm, IDYES)
                wait_until(lambda: not user32.FindWindowW('#32770', 'Termi-nous'), 4.0)
            removed = wait_until(lambda: 'Removed known_hosts entry' in text_of(status), 4.0)
            kh_after = open(kh_path, encoding='utf-8').read()
            t.check(removed and '# Keep this comment' in kh_after and 'alpha.example' not in kh_after and 'beta.example' in kh_after,
                    'removed alpha.example while preserving comments and beta.example', repr(kh_after))

            # 4. Delete the generated key and confirm the prompt.
            click(dlg, ID_KEY_DELETE)
            confirm2 = wait_until(lambda: user32.FindWindowW('#32770', 'Termi-nous'), 4.0)
            t.check(bool(confirm2), 'key deletion confirmation box appeared')
            if confirm2:
                click(confirm2, IDYES)
                wait_until(lambda: not user32.FindWindowW('#32770', 'Termi-nous'), 4.0)
            deleted = wait_until(lambda: 'Deleted id_ed25519' in text_of(status), 4.0)
            t.check(deleted and not os.path.exists(priv_path) and not os.path.exists(pub_path),
                    'Delete removed both private and .pub key files')

            # 5. A key with a passphrase: ssh-keygen gets it through Termi-nous's askpass and the plugin's broker,
            # not on its command line; the key opens with it and not without.
            click(dlg, ID_KEY_GEN)
            gen = wait_until(lambda: user32.FindWindowW('#32770', TITLE_GEN), 5.0)
            if gen:
                set_text(user32.GetDlgItem(gen, ID_GEN_NAME), 'id_locked')
                set_text(user32.GetDlgItem(gen, ID_GEN_COMMENT), 'locked@termi-nous')
                set_text(user32.GetDlgItem(gen, ID_GEN_PASS), LOCKED_PASS)
                set_text(user32.GetDlgItem(gen, ID_GEN_CONFIRM), LOCKED_PASS)
                click(gen, IDOK)
                t.check(wait_until(lambda: not user32.FindWindowW('#32770', TITLE_GEN), 60.0),
                        'a key with a passphrase is generated')
            locked = os.path.join(ssh_dir, 'id_locked')
            opens = lambda p: subprocess.run(['ssh-keygen', '-y', '-P', p, '-f', locked], capture_output=True,
                                             creationflags=0x08000000).returncode == 0
            t.check(os.path.isfile(locked) and opens(LOCKED_PASS) and not opens(''),
                    'it opens with its passphrase and not without')

            # 6. Close dialog cleanly.
            user32.PostMessageW(dlg, WM_CLOSE, 0, 0)
            t.check(wait_until(lambda: not user32.FindWindowW('#32770', TITLE_KEYS), 4.0),
                    'SSH Keys & Known Hosts dialog closed cleanly')

        return 1 if t.failures else 0
    finally:
        set_clipboard(saved_clip)
        shutil.rmtree(ssh_dir, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(main())
