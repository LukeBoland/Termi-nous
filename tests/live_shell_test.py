# Live test of Termi-nous in Windows' shell, in the running program (see live_harness.py):
#
#   - a second Termi-nous started with --dir and --profile hands them to the one running, which opens a Command Prompt
#     tab in that folder (the second exits at once);
#   - the Settings box "Add 'Open in Termi-nous' to Explorer's menu" writes the menu's keys under HKCU and removes
#     them; the command they hold, run as Explorer runs it for a folder (with a space in its name) and for a drive,
#     opens a tab there.
#
# Explorer's menu is put back as it was. Settings are ticked and saved by messages, not typed.
#
#   python tests\live_shell_test.py
import ctypes
import os
import subprocess
import time
import winreg
from ctypes import wintypes

from live_harness import DEFAULT_EXE, Live, pane, user32

OUT = os.path.join(os.environ['TEMP'], 'tn-live')
FOLDER = os.path.join(OUT, 'shell test folder')
os.makedirs(FOLDER, exist_ok=True)
VERB_KEY = r'Software\Classes\Directory\shell\TermiNous\command'
WM_COMMAND, WM_HOTKEY, BM_SETCHECK, BM_GETCHECK = 0x0111, 0x0312, 0x00F1, 0x00F0
BOX_TEXT = 'Add "Open in Termi-nous" to Explorer\'s menu for folders'

user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
user32.FindWindowW.restype = wintypes.HWND
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SetForegroundWindow.argtypes = [wintypes.HWND]
EnumProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.EnumChildWindows.argtypes = [wintypes.HWND, EnumProc, wintypes.LPARAM]


def menu_command():
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, VERB_KEY) as k:
            return winreg.QueryValueEx(k, '')[0]
    except OSError:
        return None


def remove_menu():
    for place in (r'Directory\shell', r'Directory\Background\shell', r'Drive\shell'):
        subprocess.run(['reg', 'delete', r'HKCU\Software\Classes\%s\TermiNous' % place, '/f'], capture_output=True)


def find_child(parent, text):
    found = []

    def each(hwnd, _):
        buf = ctypes.create_unicode_buffer(256)
        user32.GetWindowTextW(hwnd, buf, 256)
        if buf.value.replace('&', '') == text:
            found.append(hwnd)
        return True

    user32.EnumChildWindows(parent, EnumProc(each), 0)
    return found[0] if found else None


def wait_until(condition, seconds=6.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def set_box(t, on):
    user32.PostMessageW(t.hwnd, WM_HOTKEY, 2, 0)  # the Settings hotkey
    dialog = wait_until(lambda: user32.FindWindowW('#32770', 'Termi-nous Settings'))
    box = dialog and wait_until(lambda: find_child(dialog, BOX_TEXT))
    if not box:
        return False
    user32.SendMessageW(box, BM_SETCHECK, 1 if on else 0, 0)
    user32.PostMessageW(dialog, WM_COMMAND, 1, 0)  # Save
    return wait_until(lambda: not user32.FindWindowW('#32770', 'Termi-nous Settings'))


def cwd_of_tab(t, name):
    """The folder of the Command Prompt in front, by `cd`, which prints it."""
    path = os.path.join(OUT, name)
    if os.path.exists(path):
        os.remove(path)
    t.run('cd > "%s"' % path, wait=2.0)
    return open(path, errors='replace').read().strip() if os.path.exists(path) else None


had_menu = menu_command()
if had_menu is not None:
    raise SystemExit("Explorer's menu has Open in Termi-nous already: untick it in Settings first, or the test would "
                     "take it away.")
failures = 1
try:
    with Live(tabs=[pane('Windows PowerShell')], exe=DEFAULT_EXE, start_wait=5) as t:
        before = user32.GetForegroundWindow()

        def give_back():
            """The focus back to where the user was: Termi-nous, in front, gives it back itself when dismissed (the
            show-or-hide hotkey's message), as Windows lets only the program in front move the focus."""
            user32.PostMessageW(t.hwnd, WM_HOTKEY, 1, 0)
            wait_until(lambda: user32.GetForegroundWindow() not in (t.hwnd, t.bar()), 3.0)

        try:
            # A second copy hands its request to this one.
            second = subprocess.Popen([t.exe, '--dir', FOLDER, '--profile', 'Command Prompt'])
            try:
                second.wait(10)
                exited = True
            except subprocess.TimeoutExpired:
                second.kill()
                exited = False
            t.check(exited and second.returncode == 0, 'the second copy handed it over and exited')
            time.sleep(2.5)
            give_back()  # the new tab brought Termi-nous to the front, as it should
            t.check(cwd_of_tab(t, 'shell-1') == FOLDER, 'a Command Prompt tab opened in the folder asked for')
            t.shot('shell-second-copy')

            remove_menu()
            t.check(set_box(t, True) and menu_command() is not None, 'ticking the box added the menu')
            command = menu_command() or ''
            t.check(command == '"%s" --dir "%%V"' % t.exe, 'the menu runs this copy with --dir', command)
            # As Explorer runs it: %V replaced by the folder, or "C:\" for a drive. The tab is of the default profile
            # (Windows PowerShell here), so its folder is asked of PowerShell.
            for target, name in ((FOLDER, 'shell-2'), ('C:\\', 'shell-3')):
                subprocess.Popen(command.replace('%V', target)).wait(10)
                time.sleep(3.0)
                give_back()
                marker = os.path.join(OUT, name)
                if os.path.exists(marker):
                    os.remove(marker)
                t.run('(Get-Location).Path | Out-File -Encoding ascii "%s"' % marker, wait=2.5)
                got = open(marker).read().strip() if os.path.exists(marker) else None
                t.check(got == target, 'the menu\'s command opened a tab in %s' % target, repr(got))
            t.shot('shell-explorer-command')
            t.check(set_box(t, False) and menu_command() is None, 'unticking the box removed the menu')
        finally:
            if before:
                user32.SetForegroundWindow(before)
        failures = t.failures
finally:
    remove_menu()  # it wasn't there before
print('menu as before: %s' % (menu_command() is None))
raise SystemExit(1 if failures else 0)
