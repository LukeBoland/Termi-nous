# Live test of the AI Agents tab's broken installs, in the running program (see live_harness.py):
#
#   - a folder put first on the PATH Termi-nous starts with holds npm's text placeholder as openclaw.exe, and a
#     hermes.cmd shim pointing at a 16-bit program (what made Windows ask about 16-bit support);
#   - the AI Agents menu lists "OpenClaw (broken install)" and "Hermes (broken install)", each with a "fix" badge, and
#     no "New OpenClaw..." or "New Hermes...";
#   - choosing a broken row shows the banner naming the file and what is wrong;
#   - with openclaw.exe mended (a copy of a real program) and hermes' target removed, the next opening of the menu has
#     neither row.
#
# Rows are chosen by typing their number into the menu (posted to the tab bar). What is shown is checked by
# screenshots, kept in out\shots\agents-broken-*.png, and by the menu's text read through UI Automation where it can be.
#
#   python tests\live_agents_broken_test.py probe [F]   (screenshots of each section's menu, F1..F12 or just F)
#   python tests\live_agents_broken_test.py F           (the whole test, with the AI Agents tab on key F)
import os
import shutil
import sys
import tempfile
import time

from live_harness import Live, pane, user32

WM_HOTKEY, WM_CHAR, WM_KEYDOWN, VK_ESCAPE = 0x0312, 0x0102, 0x0100, 0x1B

FOLDER = os.path.join(tempfile.gettempdir(), 'tn_live_agents_broken')
HERMES_BIN = os.path.join(FOLDER, 'node_modules', 'hermes', 'bin')
STUB = b'echo "Error: openclaw native binary not installed." >&2\nexit 1\n'
NE = bytearray(256)
NE[0:2], NE[0x3C], NE[0x40:0x42] = b'MZ', 0x40, b'NE'


def write(path, data):
    with open(path, 'wb') as f:
        f.write(data)


def make_broken():
    os.makedirs(HERMES_BIN, exist_ok=True)
    write(os.path.join(FOLDER, 'openclaw.exe'), STUB)
    write(os.path.join(FOLDER, 'hermes.cmd'), b'@ECHO off\r\n"%~dp0node_modules\\hermes\\bin\\hermes.exe" %*\r\n')
    write(os.path.join(HERMES_BIN, 'hermes.exe'), bytes(NE))


def open_menu(t, key):
    user32.PostMessageW(t.hwnd, WM_HOTKEY, 99 + key, 0)
    time.sleep(2.0)


def close_menu(t):
    user32.PostMessageW(t.bar(), WM_KEYDOWN, VK_ESCAPE, 0)
    time.sleep(1.0)


def choose(t, number):
    user32.PostMessageW(t.bar(), WM_CHAR, ord(str(number)), 0)
    time.sleep(1.0)


shutil.rmtree(FOLDER, ignore_errors=True)
make_broken()
os.environ['PATH'] = FOLDER + ';' + os.environ.get('PATH', '')

probe = len(sys.argv) > 1 and sys.argv[1] == 'probe'
failures = 1
try:
    with Live(tabs=[pane('Command Prompt')], start_wait=6) as t:
        t.shot('agents-broken-start', whole_monitor=True)
        if probe:
            keys = [int(sys.argv[2])] if len(sys.argv) > 2 else range(1, 13)
            for key in keys:
                open_menu(t, key)
                t.shot('agents-broken-probe-F%d' % key, whole_monitor=True)
                close_menu(t)
            raise SystemExit(0)
        key = int(sys.argv[1])
        row_openclaw = int(sys.argv[2]) if len(sys.argv) > 2 else 0

        open_menu(t, key)
        t.shot('agents-broken-menu', whole_monitor=True)
        if row_openclaw:
            choose(t, row_openclaw)  # the menu closes; the banner shows
            t.shot('agents-broken-banner', whole_monitor=True)
        else:
            close_menu(t)

        # Mended and removed: the rows go on the next opening (it looks again each time).
        shutil.copyfile(os.path.join(os.environ['SystemRoot'], 'System32', 'where.exe'),
                        os.path.join(FOLDER, 'openclaw.exe'))
        os.remove(os.path.join(HERMES_BIN, 'hermes.exe'))
        time.sleep(1.0)
        open_menu(t, key)
        t.shot('agents-broken-mended', whole_monitor=True)
        close_menu(t)
        failures = t.failures
finally:
    shutil.rmtree(FOLDER, ignore_errors=True)
raise SystemExit(1 if failures else 0)
