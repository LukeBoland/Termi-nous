# Live test of Keeper Commander in the Password Managers plugin (see live_harness.py):
#   - Places a stand-in `keeper.cmd` on PATH and configures `"passwordManagers": {"keeperConfig": "..."}`
#   - Opens Type a Password (Ctrl+Shift+U), verifies Keeper's login record appears (and non-credential records are filtered)
#   - Verifies "Type user name" and "Password and Enter" type the exact username and v3 JSON password into Command Prompt
#   - Verifies `--config` was passed to `keeper`
#
#   python tests\live_keeper_test.py
import ctypes
from ctypes import wintypes
import os
import shutil
import tempfile
import time

from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane, user32

VK_U = 0x55
WM_SETTEXT, WM_GETTEXT, BM_CLICK = 0x000C, 0x000D, 0x00F5
LVM_GETITEMCOUNT, LVM_GETNEXTITEM, LVNI_SELECTED = 0x1004, 0x100C, 0x0002
ID_QUERY, ID_LIST, ID_ENTER, ID_USER = 100, 101, 103, 104
TITLE = 'Type a Password'

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]


def set_text(hwnd, value):
    buf = ctypes.create_unicode_buffer(value)
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, ctypes.cast(buf, ctypes.c_void_p).value)


def wait_until(cond, seconds=8.0, step=0.15):
    end = time.time() + seconds
    while time.time() < end:
        v = cond()
        if v:
            return v
        time.sleep(step)
    return cond()


def write_text(path, content):
    with open(path, 'w', encoding='utf-8', newline='\r\n') as f:
        f.write(content)


def read_file(path):
    return open(path, 'rb').read().decode('utf-8', 'replace').strip() if os.path.isfile(path) else ''


def main():
    tmp = tempfile.mkdtemp(prefix='tn_live_keeper_')
    old_path = os.environ.get('PATH', '')
    try:
        cfg_path = os.path.join(tmp, 'keeper config.json')
        write_text(cfg_path, '{}')
        list_json = os.path.join(tmp, 'keeper_list.json')
        get_json = os.path.join(tmp, 'keeper_get.json')
        invoked_log = os.path.join(tmp, 'keeper_calls.txt')
        user_out = os.path.join(tmp, 'user_got.txt')
        pass_out = os.path.join(tmp, 'pass_got.txt')

        write_text(list_json, (
            '['
            '{"record_uid":"KpUid_1234-AbCd","type":"login","title":"Prod Keeper Bastion","description":"keeper-ops"},'
            '{"record_uid":"KpCard_9999","type":"paymentCard","title":"Prod Keeper Card","description":"4111"}'
            ']'
        ))
        write_text(get_json, (
            '{"record_uid":"KpUid_1234-AbCd","fields":['
            '{"type":"login","value":["keeper-ops"]},'
            '{"type":"password","value":["KeeperSecret#987"]}'
            ']}'
        ))
        write_text(os.path.join(tmp, 'keeper.cmd'), (
            '@echo off\n'
            'echo %* >> "' + invoked_log + '"\n'
            'if "%1"=="--config" (\n'
            '  shift\n'
            '  shift\n'
            ')\n'
            'if "%1"=="list" (\n'
            '  type "' + list_json + '"\n'
            '  exit /b 0\n'
            ')\n'
            'if "%1"=="get" (\n'
            '  type "' + get_json + '"\n'
            '  exit /b 0\n'
            ')\n'
            'exit /b 1\n'
        ))

        os.environ['PATH'] = tmp + os.pathsep + old_path

        with Live(tabs=[pane('Command Prompt', tmp)], start_wait=5,
                  settings={'passwordManagers': {'keeperConfig': cfg_path}}) as t:
            def open_keeper_row():
                t.press(VK_U, [VK_CONTROL, VK_SHIFT], 0.4)
                win = wait_until(lambda: user32.FindWindowW('#32770', TITLE), 6.0)
                t.check(bool(win), 'Type a Password dialog opened')
                if not win:
                    return 0
                set_text(user32.GetDlgItem(win, ID_QUERY), 'Prod Keeper')
                lst = user32.GetDlgItem(win, ID_LIST)
                found = wait_until(lambda: user32.SendMessageW(lst, LVM_GETITEMCOUNT, 0, 0) == 1 and
                                   user32.SendMessageW(lst, LVM_GETNEXTITEM, -1, LVNI_SELECTED) == 0, 8.0)
                t.check(bool(found), 'Keeper login entry listed (and paymentCard filtered out)')
                return win

            # 1. Type user name.
            t.send_text('>"' + user_out + '" echo ')
            win = open_keeper_row()
            if win:
                user32.PostMessageW(user32.GetDlgItem(win, ID_USER), BM_CLICK, 0, 0)
                wait_until(lambda: not user32.FindWindowW('#32770', TITLE), 5.0)
                time.sleep(0.4)
                t.press(VK_RETURN, wait=1.0)
                got_u = wait_until(lambda: read_file(user_out), 5.0)
                t.check(got_u == 'keeper-ops', 'Type user name typed Keeper username', repr(got_u))

            # 2. Password and Enter into `set /p` prompt.
            t.run('set /p P=', wait=0.8)
            win2 = open_keeper_row()
            if win2:
                user32.PostMessageW(user32.GetDlgItem(win2, ID_ENTER), BM_CLICK, 0, 0)
                wait_until(lambda: not user32.FindWindowW('#32770', TITLE), 5.0)
                time.sleep(0.6)
                t.run('>"' + pass_out + '" echo %P%', wait=1.0)
                got_p = wait_until(lambda: read_file(pass_out), 6.0)
                t.check(got_p == 'KeeperSecret#987', 'Password and Enter typed Keeper v3 password', repr(got_p))

            calls = read_file(invoked_log)
            t.check('--config' in calls and 'get --format json -- KpUid_1234-AbCd' in calls,
                    'keeper invoked with --config and safe `-- <uid>` argument', repr(calls))

        return 1 if t.failures else 0
    finally:
        os.environ['PATH'] = old_path
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(main())
