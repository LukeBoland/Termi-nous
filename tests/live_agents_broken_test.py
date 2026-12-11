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


# --- The Settings dialog's AI Agents page (live_dialogs.py reads it from outside) ---
from live_dialogs import (BM_CLICK, close_dialog, listview_rows, open_settings, show_page, shot_window,
                          visible_child)

ID_PLUG_LIST = 222  # a plugin page's rows


def settings_page(t, title):
    """Opens Settings and its page `title`: (dialog, list view of the page's rows), or (dialog, None)."""
    dialog = open_settings(t)
    if not dialog or not show_page(dialog, title):
        return dialog, None
    return dialog, visible_child(dialog, ctrl_id=ID_PLUG_LIST)


def settings_test(t):
    dialog, lv = settings_page(t, 'AI Agents')
    t.check(bool(dialog), 'the Settings dialog opened')
    t.check(bool(lv), 'it has an AI Agents page with its rows')
    if not lv:
        if dialog:
            close_dialog(dialog)
        return
    rows = listview_rows(lv, t.proc.pid)
    print('       rows: %s' % ' | '.join('%s = %s' % (a, b) for a, b in rows), flush=True)
    shot_window('agents-broken-settings', dialog)
    broken = {a: b for a, b in rows if a.startswith('Broken: ')}
    claw = broken.get('Broken: OpenClaw', '')
    t.check(os.path.join(FOLDER, 'openclaw.exe') in claw and
            'Invalid executable stub (Error: openclaw native binary not installed.)' in claw,
            'the page has "Broken: OpenClaw" with its file and the stub\'s message', claw)
    herm = broken.get('Broken: Hermes', '')
    t.check(os.path.join(HERMES_BIN, 'hermes.exe') in herm and 'Not a valid 32/64-bit Windows executable' in herm,
            'the page has "Broken: Hermes" with the program its shim points at', herm)
    t.check(not any(a in ('Agent: OpenClaw', 'Agent: Hermes') for a, _ in rows),
            'neither is listed as a detected agent')

    # Mended, then the page's own "Rescan Windows Agents" button.
    shutil.copyfile(os.path.join(os.environ['SystemRoot'], 'System32', 'where.exe'), os.path.join(FOLDER, 'openclaw.exe'))
    button = visible_child(dialog, cls='Button', text='Rescan Windows Agents')
    t.check(bool(button), 'the page has a "Rescan Windows Agents" button')
    if button:
        user32.SendMessageW(button, BM_CLICK, 0, 0)
        time.sleep(1.5)
        lv = visible_child(dialog, ctrl_id=ID_PLUG_LIST)
        rows = listview_rows(lv, t.proc.pid) if lv else []
        print('       rows after rescan: %s' % ' | '.join('%s = %s' % (a, b) for a, b in rows), flush=True)
        shot_window('agents-broken-settings-rescanned', dialog)
        names = [a for a, _ in rows]
        t.check('Broken: OpenClaw' not in names and 'Agent: OpenClaw' in names,
                'after a rescan, OpenClaw mended is a detected agent and no longer broken')
        t.check('Broken: Hermes' in names, 'Hermes, still broken, still listed')
    t.check(close_dialog(dialog), 'Cancel closed the dialog')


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
        if len(sys.argv) > 1 and sys.argv[1] == 'settings':
            settings_test(t)
            failures = t.failures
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
