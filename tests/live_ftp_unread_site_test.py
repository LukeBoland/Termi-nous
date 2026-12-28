# Live test that the FTP window keeps a site it can't read (see live_harness.py): settings.json's ftpSites has two
# sites and, between them, an entry with no host, which the window doesn't list. Removing a listed site rewrites the
# list: the entry it couldn't read is still there afterwards, exactly as it was. No server is needed: nothing connects.
# The window is opened from the command palette (keys posted); the question is answered by a click posted to its OK.
#
#   python tests\live_ftp_unread_site_test.py
import ctypes
import json
import time
from ctypes import wintypes

from live_dialogs import children, class_of
from live_harness import CTRL, SHIFT, VK_RETURN, Live, hosts_of, pane, user32

VK_P = 0x50
WM_COMMAND, BM_CLICK, CB_GETCOUNT, CB_SETCURSEL, CBN_SELCHANGE = 0x0111, 0x00F5, 0x0146, 0x014E, 1
ID_SITE, ID_REMOVE_SITE = 100, 105
IDOK = 1

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]

UNREAD = {'name': 'Broken', 'port': 21, 'note': 'no host: kept as it is'}
SITES = [{'name': 'Keep', 'host': '127.0.0.1', 'port': 2121, 'user': 'me', 'security': 'tls'},
         UNREAD,
         {'name': 'Gone', 'host': '127.0.0.2', 'port': 21, 'user': 'me', 'security': 'none'}]


def wait_until(condition, seconds=8.0):
    deadline = time.time() + seconds
    while time.time() < deadline:
        v = condition()
        if v:
            return v
        time.sleep(0.2)
    return condition()


def question(pid):
    """The window's "Remove the site" message box: a dialog titled FTP that has an OK button."""
    found = []

    def each(h, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(h, ctypes.byref(owner))
        if owner.value == pid and class_of(h) == '#32770' and user32.IsWindowVisible(h) and user32.GetDlgItem(h, IDOK) \
                and user32.GetDlgItem(h, 2) and not user32.GetDlgItem(h, ID_SITE):
            found.append(h)
        return True

    user32.EnumWindows(ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)(each), 0)
    return found[0] if found else 0


def main():
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'ftpSites': SITES}) as t:
        t.press(VK_P, CTRL + SHIFT, 0.6)
        t.send_text('FTP Sites')
        time.sleep(0.4)
        t.press(VK_RETURN, wait=1.5)
        window = wait_until(lambda: user32.FindWindowW('#32770', 'FTP'))
        t.check(bool(window), 'the FTP window opened')
        if not window:
            return t.failures
        combo = user32.GetDlgItem(window, ID_SITE)
        t.check(user32.SendMessageW(combo, CB_GETCOUNT, 0, 0) == 2, 'it lists the two sites it can read',
                str(user32.SendMessageW(combo, CB_GETCOUNT, 0, 0)))
        user32.SendMessageW(combo, CB_SETCURSEL, 1, 0)  # Gone
        user32.SendMessageW(window, WM_COMMAND, (CBN_SELCHANGE << 16) | ID_SITE, combo)
        time.sleep(0.5)
        user32.PostMessageW(user32.GetDlgItem(window, ID_REMOVE_SITE), BM_CLICK, 0, 0)
        box = wait_until(lambda: question(t.proc.pid), 5.0)
        t.check(bool(box), 'Remove Site asks first')
        if box:
            user32.PostMessageW(user32.GetDlgItem(box, IDOK), BM_CLICK, 0, 0)
            wait_until(lambda: not user32.IsWindow(box), 4.0)
        time.sleep(1.0)
        settings = json.load(open(t.settings_path, encoding='utf-8'))
        saved = settings.get('ftpSites', []) + hosts_of(settings, 'ftp')  # one without an address stays in the old list
        names = [s.get('name') for s in saved]
        t.check('Gone' not in names and 'Keep' in names, 'the chosen site was removed', repr(names))
        t.check(UNREAD in saved, 'the entry it couldn\'t read is still there, as it was', repr(saved))
        user32.PostMessageW(window, 0x0010, 0, 0)  # WM_CLOSE
        return t.failures


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
