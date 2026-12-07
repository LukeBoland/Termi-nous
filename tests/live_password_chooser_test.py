# Live test of a host editor's "Password from" box and its "..." chooser (the host's ChooseSavedPassword, plugin API
# 7), in the running program (see live_harness.py), through VNC Hosts... in the command palette:
#
#   - the box lists the Secret Vault's and Credential Manager's entries (a throwaway generic entry, "tn-live-...");
#   - "..." opens the chooser, listing that entry at once; "Look in password managers" adds the Password Managers
#     plugin's entries (a KeePass database made for the test with keepassxc-cli, opened by a key file alone);
#   - choosing the KeePass entry puts its reference in the box;
#   - a box holding something that can't name a saved password is refused when OK is chosen;
#   - and the host is saved to settings.json with the reference chosen.
#
# Only messages are posted to the boxes (BM_CLICK, WM_SETTEXT, list selection); nothing is typed but the palette's
# search. The entry, the database and its key file are deleted afterwards; settings.json and workspace.json are put
# back by the harness.
#
#   python tests\live_password_chooser_test.py
import ctypes
import json
import os
import random
import shutil
import stat
import subprocess
import time
from ctypes import wintypes

from live_harness import CTRL, SHIFT, VK_RETURN, Live, pane, user32

VK_P = 0x50
WM_SETTEXT, WM_GETTEXT, WM_CLOSE, BM_CLICK = 0x000C, 0x000D, 0x0010, 0x00F5
LB_GETCOUNT, LB_GETTEXT, LB_GETTEXTLEN, LB_SETCURSEL = 0x018B, 0x0189, 0x018A, 0x0186
CB_GETCOUNT, CB_GETLBTEXT, CB_GETLBTEXTLEN = 0x0146, 0x0148, 0x0149
IDOK = 1
ID_NAME, ID_HOST, ID_PASSWORD_FROM, ID_CHOOSE, ID_ADD = 140, 141, 148, 149, 301
ID_PICK_LIST, ID_PICK_MANAGERS, ID_PICK_NOTE = 100, 101, 102
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.FindWindowW.restype = wintypes.HWND


class CREDENTIAL(ctypes.Structure):
    _fields_ = [('Flags', wintypes.DWORD), ('Type', wintypes.DWORD), ('TargetName', wintypes.LPWSTR),
                ('Comment', wintypes.LPWSTR), ('LastWritten', wintypes.FILETIME), ('CredentialBlobSize', wintypes.DWORD),
                ('CredentialBlob', ctypes.c_void_p), ('Persist', wintypes.DWORD), ('AttributeCount', wintypes.DWORD),
                ('Attributes', ctypes.c_void_p), ('TargetAlias', wintypes.LPWSTR), ('UserName', wintypes.LPWSTR)]


advapi32 = ctypes.WinDLL('advapi32', use_last_error=True)
advapi32.CredWriteW.argtypes = [ctypes.POINTER(CREDENTIAL), wintypes.DWORD]
advapi32.CredDeleteW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD]

KP = os.path.join(os.environ['ProgramFiles'], 'KeePassXC', 'keepassxc-cli.exe')
OUT = os.path.join(os.environ['TEMP'], 'tn-chooser-live')
DB, KEY = os.path.join(OUT, 'tn chooser.kdbx'), os.path.join(OUT, 'tn chooser.keyx')
TAG = '%06x' % random.randrange(1 << 24)
CRED = 'tn-live-chooser-' + TAG
HOST = 'Chooser test ' + TAG
REF = 'keepass:%s|Lab/Chooser' % DB


def cred_write(target, secret):
    blob = ctypes.create_string_buffer(secret.encode(), len(secret))
    c = CREDENTIAL(Type=1, TargetName=target, CredentialBlobSize=len(secret),
                   CredentialBlob=ctypes.cast(blob, ctypes.c_void_p), Persist=2, UserName='tn-live')
    if not advapi32.CredWriteW(ctypes.byref(c), 0):
        raise SystemExit('CredWrite failed (%d)' % ctypes.get_last_error())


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


def set_text(hwnd, value):
    buf = ctypes.create_unicode_buffer(value)
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, ctypes.cast(buf, ctypes.c_void_p).value)


def text(hwnd):
    buf = ctypes.create_unicode_buffer(2048)
    user32.SendMessageW(hwnd, WM_GETTEXT, 2048, ctypes.cast(buf, ctypes.c_void_p).value)
    return buf.value


def items(hwnd, count, length, get):
    out = []
    for i in range(user32.SendMessageW(hwnd, count, 0, 0)):
        buf = ctypes.create_unicode_buffer(user32.SendMessageW(hwnd, length, i, 0) + 1)
        user32.SendMessageW(hwnd, get, i, ctypes.cast(buf, ctypes.c_void_p).value)
        out.append(buf.value)
    return out


def click(window, id_):
    user32.PostMessageW(user32.GetDlgItem(window, id_), BM_CLICK, 0, 0)


if not os.path.exists(KP):
    raise SystemExit('KeePassXC (keepassxc-cli) is needed for this test.')
if os.path.exists(OUT):
    remove_out()
os.makedirs(OUT)
keepass('db-create', '--set-key-file', KEY, DB)
keepass('mkdir', '-q', '--no-password', '-k', KEY, DB, 'Lab')
keepass('add', '-q', '--no-password', '-k', KEY, '-u', 'chooser', '-p', DB, 'Lab/Chooser', stdin='made-up-%s\n' % TAG)
cred_write(CRED, 'made-up-' + TAG)
user_window = user32.GetForegroundWindow()
failures = 1
try:
    settings = {'passwordManagers': {'keepassDatabases': [{'database': DB, 'keyFile': KEY, 'noPassword': True}]},
                'vncHosts': []}
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=settings) as t:
        t.press(VK_P, CTRL + SHIFT, 0.6)
        t.send_text('VNC Hosts')
        time.sleep(0.4)
        t.press(VK_RETURN, wait=1.0)
        hosts = wait_until(lambda: user32.FindWindowW('#32770', 'VNC Hosts'))
        if not hosts:
            raise SystemExit('The VNC Hosts window did not open.')
        click(hosts, ID_ADD)
        editor = wait_until(lambda: user32.FindWindowW('#32770', 'Add VNC Host'))
        if not editor:
            raise SystemExit('The Add VNC Host box did not open.')
        combo = user32.GetDlgItem(editor, ID_PASSWORD_FROM)
        listed = items(combo, CB_GETCOUNT, CB_GETLBTEXTLEN, CB_GETLBTEXT)
        t.check('cred:' + CRED in listed, 'the box lists the Credential Manager entries', '%d listed' % len(listed))
        set_text(user32.GetDlgItem(editor, ID_NAME), HOST)
        set_text(user32.GetDlgItem(editor, ID_HOST), '127.0.0.1')

        click(editor, ID_CHOOSE)
        chooser = wait_until(lambda: user32.FindWindowW('#32770', 'Choose a Saved Password'))
        t.check(bool(chooser), '"..." opens the chooser')
        if chooser:
            box = user32.GetDlgItem(chooser, ID_PICK_LIST)
            first = items(box, LB_GETCOUNT, LB_GETTEXTLEN, LB_GETTEXT)
            t.check(any(('cred:' + CRED) in r for r in first) and not any('Lab/Chooser' in r for r in first),
                    'it lists the saved entries at once, not yet the password managers\'', '%d rows' % len(first))
            click(chooser, ID_PICK_MANAGERS)
            more = wait_until(lambda: [r for r in items(box, LB_GETCOUNT, LB_GETTEXTLEN, LB_GETTEXT)
                                       if 'Lab/Chooser' in r], 60.0)
            t.check(bool(more) and 'tn chooser.kdbx' in more[0],
                    '"Look in password managers" adds the KeePass entry, saying where it is from',
                    (more or [''])[0] + ' / ' + text(user32.GetDlgItem(chooser, ID_PICK_NOTE)))
            rows = items(box, LB_GETCOUNT, LB_GETTEXTLEN, LB_GETTEXT)
            at = next((i for i, r in enumerate(rows) if 'Lab/Chooser' in r), -1)
            user32.SendMessageW(box, LB_SETCURSEL, max(at, 0), 0)
            click(chooser, IDOK)
            wait_until(lambda: not user32.IsWindow(chooser), 4.0)
        t.check(text(combo) == REF, 'choosing it puts its reference in the box', text(combo))
        t.shot('password-chooser', whole_monitor=True)

        # Something that can't name a saved password is refused.
        set_text(combo, 'hunter2')
        click(editor, IDOK)
        warning = wait_until(lambda: user32.FindWindowW('#32770', 'Termi-nous'), 5.0)
        t.check(bool(warning) and user32.IsWindow(editor), 'a box that names no saved password is refused')
        if warning:
            user32.PostMessageW(warning, WM_CLOSE, 0, 0)
            wait_until(lambda: not user32.FindWindowW('#32770', 'Termi-nous'), 4.0)

        set_text(combo, REF)
        click(editor, IDOK)
        wait_until(lambda: not user32.IsWindow(editor), 4.0)
        click(hosts, IDOK)
        wait_until(lambda: not user32.IsWindow(hosts), 4.0)

        def saved():
            try:
                s = json.load(open(t.settings_path, encoding='utf-8'))
            except (OSError, ValueError):
                return None
            return next((h for h in s.get('vncHosts', []) if h.get('name') == HOST), None)

        host = wait_until(saved, 6.0)
        t.check(bool(host) and host.get('passwordFrom') == REF, 'the host is saved with the reference chosen',
                json.dumps(host))
        if user_window and user32.GetForegroundWindow() != user_window:
            user32.SetForegroundWindow(user_window)
        failures = t.failures
finally:
    advapi32.CredDeleteW(CRED, 1, 0)
    remove_out()
raise SystemExit(1 if failures else 0)
