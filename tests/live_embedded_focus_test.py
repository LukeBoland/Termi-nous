# Live test of where the keyboard goes when a tab with an embedded window (here a web console, a web
# view) is left for a new tab, and of pasting one line copied with a line break after it. In the running program (see
# live_harness.py), with real keys, only while the PC is idle and only while Termi-nous is in front:
#   - the web console (a page served from this test) opened from its section's menu has the
#     keyboard; an SSH tab opened from the SSH menu then has it, in Termi-nous's own window, which can be seen. Before
#     the fix it stayed in the web console's web view, hidden, so what was typed (a password) went there unseen.
#   - pasting "command + line break" into Command Prompt: no Confirm Paste box takes the keyboard, the command isn't
#     run by the paste, and Enter runs it.
#
#   python tests\live_embedded_focus_test.py
import ctypes
import functools
import http.server
import json
import os
import socketserver
import tempfile
import threading
import time
from ctypes import wintypes

from live_harness import (KEYEVENTF_KEYUP, VK_CONTROL, VK_F1, VK_MENU, VK_RETURN, VK_SHIFT, Live, _key, _send,
                          get_clipboard, pane, set_clipboard, user32)

T = os.path.join(os.environ['TEMP'], 'tn-live')
os.makedirs(T, exist_ok=True)
MARKER = os.path.join(T, 'paste-marker.txt')
kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)


class GUITHREADINFO(ctypes.Structure):
    _fields_ = [('cbSize', wintypes.DWORD), ('flags', wintypes.DWORD), ('hwndActive', wintypes.HWND),
                ('hwndFocus', wintypes.HWND), ('hwndCapture', wintypes.HWND), ('hwndMenuOwner', wintypes.HWND),
                ('hwndMoveSize', wintypes.HWND), ('hwndCaret', wintypes.HWND), ('rcCaret', wintypes.RECT)]


def class_of(h):
    buf = ctypes.create_unicode_buffer(64)
    user32.GetClassNameW(h, buf, 64)
    return buf.value


def keyboard_window():
    info = GUITHREADINFO(cbSize=ctypes.sizeof(GUITHREADINFO))
    user32.GetGUIThreadInfo(0, ctypes.byref(info))
    return info.hwndFocus


def idle_seconds():
    class LASTINPUTINFO(ctypes.Structure):
        _fields_ = [('cbSize', ctypes.c_uint), ('dwTime', ctypes.c_uint)]
    info = LASTINPUTINFO(ctypes.sizeof(LASTINPUTINFO), 0)
    user32.GetLastInputInfo(ctypes.byref(info))
    return (kernel32.GetTickCount() - info.dwTime) / 1000.0


def section_key(name):
    """The F key of a section in the bar, from the order and hidden sections in settings.json."""
    settings = json.load(open(os.path.join(os.environ['APPDATA'], 'Termi-nous', 'settings.json'), encoding='utf-8'))
    renamed = {'Home Assistant': 'Web Consoles'}  # as Termi-nous reads settings saved by the Home Assistant plugin's versions
    order = [renamed.get(s, s) for s in settings.get('sectionOrder') or []]
    hidden = set(renamed.get(s, s) for s in settings.get('hiddenSections') or [])
    shown = [s for s in order if s not in hidden]
    return shown.index(name) + 1 if name in shown else None


def serve_page():
    folder = tempfile.mkdtemp(prefix='tn-focus-')
    with open(os.path.join(folder, 'index.html'), 'w', encoding='utf-8') as f:
        f.write('<!doctype html><title>Focus test</title><body style="background:#123"><input autofocus '
                'placeholder="typing here would be unseen"></body>')
    class Quiet(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *args):
            pass

    handler = functools.partial(Quiet, directory=folder)
    server = socketserver.TCPServer(('127.0.0.1', 0), handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, folder


def main():
    if idle_seconds() < 10:
        print('The PC is in use: this test needs real keys, so it waits for the PC to be idle (try again).')
        return 1
    wc_key, ssh_key, cmd_key = section_key('Web Consoles'), section_key('SSH'), section_key('Command Prompt')
    if not (wc_key and ssh_key and cmd_key) or max(wc_key, ssh_key, cmd_key) > 12:
        print('The Web Consoles, SSH and Command Prompt sections must be shown in the bar (F1-F12).')
        return 1
    server, folder = serve_page()
    port = server.server_address[1]
    saved_clipboard = get_clipboard()
    settings = {
        'webConsoles': [{'name': 'Focus test', 'url': 'http://127.0.0.1:%d/' % port}],
        'hosts': [{'name': 'Focus target', 'host': '127.0.0.1', 'port': 9}],  # nothing listens there: it just ends
    }
    if os.path.exists(MARKER):
        os.remove(MARKER)
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=6, settings=settings) as t:
            def in_front():
                pid = wintypes.DWORD()
                user32.GetWindowThreadProcessId(user32.GetForegroundWindow(), ctypes.byref(pid))
                return pid.value == t.proc.pid

            def press(vk, mods=()):
                if not in_front():
                    raise RuntimeError('Termi-nous is not in front: stopping before typing elsewhere.')
                _send([_key(m) for m in mods] + [_key(vk), _key(vk, 0, KEYEVENTF_KEYUP)] +
                      [_key(m, 0, KEYEVENTF_KEYUP) for m in reversed(mods)])

            def menu_row(key, row):
                # The section's hotkey is the one key sent while something else may be in front: it's Termi-nous's.
                _send([_key(VK_CONTROL), _key(VK_MENU), _key(VK_F1 + key - 1), _key(VK_F1 + key - 1, 0, KEYEVENTF_KEYUP),
                       _key(VK_MENU, 0, KEYEVENTF_KEYUP), _key(VK_CONTROL, 0, KEYEVENTF_KEYUP)])
                time.sleep(1.0)
                press(0x30 + row)  # the digit key opens that row

            # The web console, then an SSH tab.
            menu_row(wc_key, 1)
            time.sleep(6.0)
            focus = keyboard_window()
            t.check(bool(focus) and class_of(user32.GetAncestor(focus, 2)) == 'TermiNousWindowClass' and
                    class_of(focus) != 'TermiNousWindowClass',
                    'the web console has the keyboard (its web view, inside Termi-nous)', class_of(focus))
            menu_row(ssh_key, 1)
            time.sleep(1.5)
            focus = keyboard_window()
            t.check(class_of(focus) == 'TermiNousWindowClass' and bool(user32.IsWindowVisible(focus)),
                    'after opening an SSH tab, the terminal has the keyboard, not the hidden web console',
                    '%s, visible %s' % (class_of(focus), bool(focus and user32.IsWindowVisible(focus))))
            t.shot('embedded-focus-ssh')

            # Pasting one line with a line break after it, in a Command Prompt tab.
            menu_row(cmd_key, 1)
            time.sleep(1.5)
            set_clipboard('echo pasted> "%s"\r\n' % MARKER)
            press(0x56, (VK_CONTROL, VK_SHIFT))
            time.sleep(1.5)
            boxes = []

            def each(h, _):
                pid = wintypes.DWORD()
                user32.GetWindowThreadProcessId(h, ctypes.byref(pid))
                if pid.value == t.proc.pid and class_of(h) == '#32770' and user32.IsWindowVisible(h):
                    boxes.append(h)
                return True

            user32.EnumWindows(ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)(each), 0)
            t.check(not boxes, 'no Confirm Paste box for one line with a line break after it')
            for box in boxes:  # if there was one: No, so nothing runs
                user32.PostMessageW(box, 0x0111, 7, 0)  # IDNO
            t.check(not os.path.exists(MARKER), 'the paste did not run it (no Enter pressed by the paste)')
            if not boxes:
                press(VK_RETURN)
                time.sleep(1.5)
                t.check(os.path.exists(MARKER), 'Enter ran it')
            t.shot('embedded-focus-paste')
            return t.failures
    finally:
        set_clipboard(saved_clipboard)
        print('clipboard put back: %s' % (get_clipboard() == saved_clipboard))
        server.shutdown()
        server.server_close()
        for p in (MARKER, os.path.join(folder, 'index.html')):
            if os.path.exists(p):
                os.remove(p)
        os.rmdir(folder)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
