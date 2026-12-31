# Live test of installing an update, on the copy the installer put in Program Files (see live_harness.py). It
# reinstalls the newest release over itself: TN_UPDATE_AS_VERSION=0.1.0 makes that copy think it is older. With
# --real it doesn't pretend: the installed copy must be older than the newest release, and is upgraded to it (its
# file version checked before and after).
#   - Check for Updates...: the offer, now with Download and install (this is the installed copy);
#   - the download (progress in the banner), then Install now? answered Later;
#   - Check for Updates... again: the kept download is used, so Install now? comes straight away;
#   - Install now: Termi-nous closes, the installer runs (msiexec /passive, logged next to the download) and
#     Termi-nous starts again from Program Files, with its tabs back.
# With --server, a stand-in AI server (fake_ai_server.exe as llama-server.exe) that takes 5 seconds to stop runs in a
# tab meanwhile: it gets Ctrl+C and stops by itself before the installer starts.
# Run from an elevated terminal the installer doesn't ask for permission; from an ordinary one, Windows asks and the
# prompt must be answered by hand.
#
#   python tests\live_update_install_test.py --yes [--real] [--server]
import ctypes
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

from live_harness import HERE, Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane, user32 as hu32
from live_dialogs import (children, class_of, click_button, close_dialog, dialogs_of, open_settings, show_page,
                          shot_window, text_of, wait_until, user32)

VK_P = 0x50
TITLE = 'Termi-nous Update'
INSTALLED = r'C:\Program Files\Termi-nous\Termi-nous.exe'
WM_CLOSE = 0x0010


def update_dialog(pid):
    found = [d for d in dialogs_of(pid) if d[1] == TITLE]
    return found[0] if found else None


def check_from_about(t):
    """Check for Updates... on the About page of Settings (opened with its hotkey: no keys typed)."""
    dialog = open_settings(t)
    t.check(bool(dialog), 'Settings opened')
    if not dialog or not show_page(dialog, 'About'):
        t.check(False, 'the About page shown')
        return
    for page in children(dialog):
        if class_of(page) == '#32770' and user32.IsWindowVisible(page) and click_button(page, 'Check for Updates...'):
            t.check(True, 'About: Check for Updates... pressed')
            return
    t.check(False, 'About: Check for Updates... pressed')


def press(t, label, where, seconds=60):
    dialog = wait_until(lambda: update_dialog(t.proc.pid), seconds)
    t.check(bool(dialog), 'the dialog for "%s" opened (%s)' % (label, where))
    if not dialog:
        return False
    hwnd, _, buttons = dialog
    shot_window('update-install-' + where, hwnd)
    ok = any(b.startswith(label) for b in buttons)
    t.check(ok, 'it has "%s"' % label, ' | '.join(buttons))
    if not ok:
        click_button(hwnd, 'Close')
        return False
    # Command links are Buttons whose text starts with the label (the note follows on another line).
    for b in buttons:
        if b.startswith(label):
            t.check(click_button(hwnd, b), 'pressed "%s"' % label)
    t.check(wait_until(lambda: not user32.IsWindow(hwnd), 6), 'the dialog closed')
    return True


def file_version(path):
    """The ProductVersion string of an exe ('0.1.5'), or ''."""
    ver = ctypes.windll.version
    size = ver.GetFileVersionInfoSizeW(path, None)
    if not size:
        return ''
    data = ctypes.create_string_buffer(size)
    if not ver.GetFileVersionInfoW(path, 0, size, data):
        return ''
    value = ctypes.c_void_p()
    length = ctypes.c_uint()
    if not ver.VerQueryValueW(data, '\\StringFileInfo\\040904b0\\ProductVersion', ctypes.byref(value),
                              ctypes.byref(length)) or not length.value:
        return ''
    return ctypes.wstring_at(value.value, length.value).rstrip('\0')


def running_copies():
    out = subprocess.run(['powershell', '-NoProfile', '-Command',
                          "Get-Process Termi-nous -ErrorAction SilentlyContinue | ForEach-Object { \"$($_.Id)|$($_.Path)\" }"],
                         capture_output=True, text=True).stdout
    return [line.strip().split('|', 1) for line in out.splitlines() if '|' in line]


def main():
    if '--yes' not in sys.argv:
        raise SystemExit('This reinstalls Termi-nous in Program Files. Run it with --yes.')
    if not os.path.exists(INSTALLED):
        raise SystemExit('Termi-nous is not installed in Program Files.')
    folder = os.path.join(os.environ['TEMP'], 'Termi-nous Update')
    for old in glob.glob(os.path.join(folder, 'Termi-nous-*-win64.msi*')):
        os.remove(old)
    real = '--real' in sys.argv
    before = file_version(INSTALLED)
    print('installed version: %s%s' % (before or '(unknown)', ', upgrading for real' if real else ''), flush=True)
    if not real:
        os.environ['TN_UPDATE_AS_VERSION'] = '0.1.0'
    settings = {'checkForUpdates': False, 'notifications': False}
    relaunched = None
    work = tempfile.mkdtemp(prefix='tn_live_update_server_')
    server, server_log = os.path.join(work, 'llama-server.exe'), os.path.join(work, 'server.log')
    if '--server' in sys.argv:
        shutil.copyfile(os.path.join(HERE, '..', 'out', 'build', 'windows-x64-release', 'fake_ai_server.exe'), server)
        os.environ['TN_FAKE_SERVER_LOG'] = server_log
    try:
        with Live(tabs=[pane('Command Prompt'), pane('Command Prompt')], exe=INSTALLED, start_wait=4,
                  settings=settings) as t:
            # 1. The offer, then the download, then Later.
            check_from_about(t)
            if not press(t, 'Download and install', 'offer', 20):
                return 1
            time.sleep(1.5)
            t.shot('update-install-downloading')  # the banner's progress, if still downloading
            if not press(t, 'Later', 'install-later', 120):
                return 1
            msis = glob.glob(os.path.join(folder, 'Termi-nous-*-win64.msi'))
            t.check(len(msis) == 1 and not glob.glob(os.path.join(folder, '*.part')), 'the download is kept',
                    ', '.join(msis))
            # 2. Again: the kept download, so Install now? straight away (no download).
            check_from_about(t)
            if not press(t, 'Download and install', 'offer-again', 20):
                return 1
            started = time.time()
            dialog = wait_until(lambda: update_dialog(t.proc.pid), 10)
            t.check(bool(dialog) and time.time() - started < 8, 'Install now? came without downloading again')
            # 3. Install now: Termi-nous closes, the installer runs, Termi-nous starts again.
            old_pid = t.proc.pid
            if '--server' in sys.argv:
                t.send_text('"%s" 5000\r' % server)
                t.check(wait_until(lambda: os.path.exists(server_log), 6), 'a stand-in AI server started')
            if not press(t, 'Install now', 'install-now', 10):
                return 1
            try:
                t.proc.wait(20)
                t.check(True, 'Termi-nous closed')
            except subprocess.TimeoutExpired:
                t.check(False, 'Termi-nous closed')
            if '--server' in sys.argv:
                said = open(server_log).read()
                t.check('stopped cleanly' in said, 'the AI server had stopped by itself', said)
                log = glob.glob(os.path.join(folder, '*.msi.log'))
                t.check(not log or os.path.getctime(log[0]) >= os.path.getmtime(server_log) - 0.5,
                        'the installer started only after that')
            started = time.time()
            window = wait_until(lambda: hu32.FindWindowW('TermiNousWindowClass', None), 180, 0.5)
            t.check(bool(window), 'Termi-nous started again (%.0f s after closing)' % (time.time() - started))
            copies = running_copies()
            t.check(any(int(pid) != old_pid and path.lower() == INSTALLED.lower() for pid, path in copies),
                    'the new copy runs from Program Files', repr(copies))
            logs = glob.glob(os.path.join(folder, 'Termi-nous-*-win64.msi.log'))
            text = ''
            if logs:
                raw = open(logs[0], 'rb').read()
                text = raw.decode('utf-16', 'replace') if raw[:2] == b'\xff\xfe' else raw.decode('utf-8', 'replace')
            ok_line = [l for l in text.splitlines() if 'success or error status' in l or 'completed successfully' in l]
            t.check(bool(ok_line), "the installer's log says how it went", ok_line[-1] if ok_line else 'no log')
            if ok_line:
                print('log    ' + ok_line[-1].strip(), flush=True)
            name = re.search(r'Termi-nous-(\d+\.\d+\.\d+)-win64\.msi', msis[0] if msis else '')
            after = file_version(INSTALLED)
            if real:
                t.check(bool(name) and after == name.group(1) and after != before,
                        'Program Files now has %s (was %s)' % (after, before), msis[0] if msis else 'no download')
            else:
                t.check(after == before, 'Program Files still has %s' % before, after)
            time.sleep(4)
            relaunched = window
            if window:
                t.hwnd = window  # for the screenshot
                t.shot('update-install-relaunched')  # its two Command Prompt tabs back
                user32.PostMessageW(window, WM_CLOSE, 0, 0)
                t.check(wait_until(lambda: not running_copies(), 10), 'the new copy closed')
            t.hwnd = None
        return 1 if t.failures else 0
    finally:
        os.environ.pop('TN_UPDATE_AS_VERSION', None)
        shutil.rmtree(work, ignore_errors=True)
        if relaunched and running_copies():
            user32.PostMessageW(relaunched, WM_CLOSE, 0, 0)


if __name__ == '__main__':
    sys.exit(main())
