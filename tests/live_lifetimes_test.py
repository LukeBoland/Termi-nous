# Live test of things that go while something else still uses them (see live_harness.py). What it looks for is a crash, so
# it is worth most on the AddressSanitizer build (TN_LIVE_EXE), which stops at the first use of freed memory:
#
#   panes      a pane closed, and the mouse clicked or dragged where it was before anything is drawn again, in the main
#              window and in a detached one
#   paste      a detached window closed while the box about pasting several lines is open, then Yes
#   unload     Telnet unloaded with its only session in a detached window, which closes first
#   ftp        the site connected to taken out of settings.json, then its folder read again
#   netmap     a device taken out of the lookup list while another is held over it
#   quit       Termi-nous closed while a plugin's dialog is open
#   console    a web console closed while WebView2 is starting, then Web Consoles unloaded
#
# Everything it connects to is its own, on 127.0.0.1. Keys and clicks are posted.
#
#   python tests\live_lifetimes_test.py [panes|paste|unload|ftp|netmap|quit|console]
import json
import os
import shutil
import sys
import tempfile
import time
from ctypes import byref, wintypes

from ftp_client_test import start_server
from live_detach_test import find_detached_windows, run_palette
from live_dialogs import children, class_of, click_button, close_dialog, dismiss_box, message_boxes, open_settings, text_of, wait_until
from live_editors_test import click, fill, window
from live_harness import (VK_CONTROL, VK_SHIFT, VK_TAB, WM_CLOSE, WM_KEYDOWN, WM_KEYUP, Live, get_clipboard, pane, set_clipboard,
                          termi_nous_running, user32)
from live_netmap_test import device, menu, open_map, point, select
from live_plugins_reload_test import set_loaded, state_of
from live_scanner_test import Plain
from live_web_consoles_test import Server

WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP, MK_LBUTTON = 0x200, 0x201, 0x202, 1
VK_D, VK_V, VK_W = 0x44, 0x56, 0x57
FTP_CONNECT, FTP_REFRESH, FTP_LIST, FTP_ANSWER, IDOK, LVM_GETITEMCOUNT = 101, 113, 120, 300, 1, 0x1004


class Kept(Plain):
    """A server that keeps its connections open."""

    def talk(self, s):
        s.sendall(b'lifetimes test server\r\n')
        self.greeted.append(s)


def alive(t, what):
    time.sleep(1.0)
    code = t.proc.poll()
    return t.check(code is None and user32.IsWindow(t.hwnd), what, 'Termi-nous ended with %s' % code)


def chord(t, hwnd, vk, then=()):
    """Ctrl+Shift+`vk` posted to a window and, right behind it, the messages of `then`: they are taken before the next
    paint, which waits until the queue is empty."""
    t._wait_answering(hwnd)
    t._set_mods([VK_CONTROL, VK_SHIFT], True)
    try:
        user32.PostMessageW(hwnd, WM_KEYDOWN, vk, 1)
        for msg, wparam, lparam in then:
            user32.PostMessageW(hwnd, msg, wparam, lparam)
        user32.PostMessageW(hwnd, WM_KEYUP, vk, 0xC0000001)
        time.sleep(0.8)
    finally:
        t._set_mods([VK_CONTROL, VK_SHIFT], False)


def at(hwnd, x, y):
    """A place in a window, by parts of its width and height, as a mouse message has it."""
    r = wintypes.RECT()
    user32.GetClientRect(hwnd, byref(r))
    return int(r.bottom * y) << 16 | int(r.right * x)


def close_under_mouse(t, hwnd, where):
    right, near = at(hwnd, 0.75, 0.5), at(hwnd, 0.7, 0.4)
    chord(t, hwnd, VK_W, [(WM_LBUTTONDOWN, MK_LBUTTON, right), (WM_MOUSEMOVE, MK_LBUTTON, near), (WM_LBUTTONUP, 0, near)])
    if not alive(t, '%s: a click where a pane was, just after it closed' % where):
        return False
    chord(t, hwnd, VK_D)
    time.sleep(1.5)
    user32.PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, right)
    chord(t, hwnd, VK_W, [(WM_MOUSEMOVE, MK_LBUTTON, near), (WM_LBUTTONUP, 0, near)])
    return alive(t, '%s: a pane closed while text in it was being selected' % where)


def panes():
    with Live(tabs=[pane('Command Prompt'), pane('Command Prompt')], start_wait=5) as t:
        run_palette(t, 'Split Pane Right', wait=2.0)
        if close_under_mouse(t, t.hwnd, 'main window'):
            run_palette(t, 'Split Pane Right', wait=2.0)
            run_palette(t, 'Detach Active Tab into New Window', wait=1.5)
            found = wait_until(find_detached_windows, 6.0)
            if t.check(bool(found), 'the tab is in a window of its own'):
                close_under_mouse(t, found[0], 'detached window')
    return t.failures


def paste():
    was = get_clipboard()
    try:
        with Live(tabs=[pane('Command Prompt'), pane('Command Prompt')], settings={'pasteWarnings': True}, start_wait=5) as t:
            run_palette(t, 'Detach Active Tab into New Window', wait=1.5)
            found = wait_until(find_detached_windows, 6.0)
            if not t.check(bool(found), 'the tab is in a window of its own'):
                return t.failures
            set_clipboard('rem one\r\nrem two\r\n')
            chord(t, found[0], VK_V)
            box = window('Confirm Paste')
            if t.check(bool(box), 'pasting two lines asks first'):
                user32.PostMessageW(found[0], WM_CLOSE, 0, 0)
                t.check(wait_until(lambda: not user32.IsWindow(found[0]), 5.0), 'the detached window closes meanwhile')
                click_button(box, 'Yes')
                alive(t, 'Yes with the window gone')
    finally:
        set_clipboard(was)
    return t.failures


def unload_plugin(t, name):
    """Unticked in Settings > Plugins, with Yes to closing its sessions: whether it asked."""
    dialog = open_settings(t)
    if not t.check(bool(dialog), 'the Settings dialog opened'):
        return False
    set_loaded(t, dialog, name, False)
    boxes = message_boxes(t.proc.pid)
    for box, text in boxes:
        t.check('which will close' in text, 'it asks before closing the session', text)
        click_button(box, 'Yes')
    t.check(wait_until(lambda: state_of(dialog, t.proc.pid, name)[1] == 'Not loaded', 8.0), '%s unloaded' % name,
            repr((state_of(dialog, t.proc.pid, name), message_boxes(t.proc.pid))))
    for box, _ in message_boxes(t.proc.pid):
        dismiss_box(box)
    close_dialog(dialog)
    return bool(boxes)


def unload():
    server = Kept()
    settings = {'telnetHosts': [{'name': 'tn-live telnet', 'host': '127.0.0.1', 'port': server.port}], 'disabledPlugins': []}
    with Live(tabs=[pane('Command Prompt'), pane('Telnet: tn-live telnet')], settings=settings, start_wait=5) as t:
        t.press(VK_TAB, [VK_CONTROL], 1.0)  # to the Telnet tab
        if not wait_until(lambda: server.greeted, 6.0):
            t.check(False, 'the telnet session connected')
            return t.failures
        run_palette(t, 'Detach Active Tab into New Window', wait=1.5)
        found = wait_until(find_detached_windows, 6.0)
        if t.check(bool(found), 'the session is in a window of its own'):
            t.check(unload_plugin(t, 'Telnet'), 'a session in a detached window counts')
            t.check(wait_until(lambda: not user32.IsWindow(found[0]), 5.0), 'its window closed with it')
            alive(t, 'Telnet unloaded with a detached session')
    return t.failures


def change_settings(t, values):
    with open(t.settings_path, encoding='utf-8') as f:
        settings = json.load(f)
    settings.update(values)
    with open(t.settings_path, 'w', encoding='utf-8') as f:
        json.dump(settings, f, indent=2)
    run_palette(t, 'Reload settings.json', wait=1.5)


def ftp():
    root = tempfile.mkdtemp(prefix='tn-live-ftp-')
    with open(os.path.join(root, 'one.txt'), 'w') as f:
        f.write('one')
    server, port = start_server(root, 'plain')
    try:
        sites = [{'name': 'Lifetimes', 'host': '127.0.0.1', 'port': port, 'user': 'tester', 'security': 'none'}]
        with Live(tabs=[pane('Command Prompt')], settings={'ftpSites': sites, 'disabledPlugins': []}, start_wait=5) as t:
            run_palette(t, 'FTP Sites', wait=1.5)
            dialog = window('FTP')
            if not t.check(bool(dialog), 'the FTP window opened'):
                return t.failures
            click(dialog, FTP_CONNECT)
            box = window('Connect to Lifetimes')
            if t.check(bool(box), 'it asks for the password'):
                fill(box, FTP_ANSWER, 'tn-ftp-pass')
                click(box, IDOK)
            rows = lambda: user32.SendMessageW(user32.GetDlgItem(dialog, FTP_LIST), LVM_GETITEMCOUNT, 0, 0)
            t.check(wait_until(lambda: rows() == 1, 10.0), 'connected and listed')
            t.give_back_foreground()
            with open(os.path.join(root, 'two.txt'), 'w') as f:
                f.write('two')
            change_settings(t, {'ftpSites': []})
            click(dialog, FTP_REFRESH)
            t.check(wait_until(lambda: user32.IsWindow(dialog) and rows() == 2, 8.0),
                    'the folder is read again, though the site is no longer saved', repr((rows(), text_of(user32.GetDlgItem(dialog, 140)))))
            alive(t, 'the connected site taken out of the settings')
    finally:
        server.kill()
        server.wait()
        shutil.rmtree(root, ignore_errors=True)
    return t.failures


def netmap():
    hosts = [{'name': n, 'host': '127.0.0.%d' % (i + 1), 'plugins': {}} for i, n in enumerate(('nas', 'rack'))]
    settings = {'hostLookup': hosts, 'networkMap': None, 'disabledPlugins': []}
    with Live(tabs=[pane('Command Prompt')], settings=settings, start_wait=5) as t:
        canvas = open_map(t)
        if not t.check(bool(canvas), 'the map opened'):
            return t.failures
        select(canvas, 'nas')
        menu(canvas, ['Kind', 'Storage'])  # a change, so that the map is saved, with where everything is
        if not t.check(wait_until(lambda: device(t, 'nas').get('kind') == 'storage', 4.0), 'and is saved'):
            return t.failures
        t.give_back_foreground()  # the menu can have put Termi-nous in front
        held, over = (p[1] << 16 | p[0] for p in (point(t, canvas, 'nas')[0], point(t, canvas, 'rack')[0]))
        user32.PostMessageW(canvas, WM_LBUTTONDOWN, MK_LBUTTON, held)
        for _ in range(3):
            user32.PostMessageW(canvas, WM_MOUSEMOVE, MK_LBUTTON, over)
            time.sleep(0.1)
        change_settings(t, {'hostLookup': hosts[:1]})
        alive(t, 'a device taken off the map with another held over it')
        user32.PostMessageW(canvas, WM_LBUTTONUP, 0, over)
        alive(t, 'and let go')
    return t.failures


def quit_():
    with Live(tabs=[pane('Command Prompt')], settings={'disabledPlugins': []}, start_wait=5) as t:
        run_palette(t, 'VNC Hosts...', wait=1.0)
        t.check(bool(window('VNC Hosts')), 'a dialog of the VNC plugin is open')
        user32.PostMessageW(t.hwnd, WM_CLOSE, 0, 0)
        wait_until(lambda: t.proc.poll() is not None, 5.0)
        t.check(t.proc.poll() == 0, 'Termi-nous ends as it should', repr(t.proc.poll()))
    return t.failures


def console():
    server = Server()
    settings = {'webConsoles': [{'name': 'tn-live page', 'url': 'http://127.0.0.1:%d/' % server.port}], 'disabledPlugins': []}
    try:
        with Live(tabs=[pane('Command Prompt'), pane('plugin:webconsoles:page:tn-live page')], settings=settings, start_wait=5) as t:
            t.press(VK_TAB, [VK_CONTROL], 1.0)
            views = lambda: sum(class_of(h) == 'TermiNousWebConsoleView' for h in children(t.hwnd))
            t.check(wait_until(lambda: views() == 1, 6.0), 'a web console is open', repr(views()))
            for i in range(4):
                run_palette(t, 'Duplicate Active Pane', wait=0)
                t.check(wait_until(lambda: views() == 2, 6.0, 0.02), 'another opens', repr(views()))
                time.sleep(0.15 * i)
                chord(t, t.hwnd, VK_W)
                if not alive(t, 'a web console closed while it was starting (%d)' % (i + 1)):
                    return t.failures
            run_palette(t, 'Duplicate Active Pane', wait=0)
            t.give_back_foreground()
            unload_plugin(t, 'Web Consoles')
            time.sleep(4.0)  # for what WebView2 still had to say
            alive(t, 'Web Consoles unloaded')
    finally:
        server.close()
    return t.failures


def main():
    parts = {'panes': panes, 'paste': paste, 'unload': unload, 'ftp': ftp, 'netmap': netmap, 'quit': quit_, 'console': console}
    failures = 0
    for name in sys.argv[1:] or parts:
        print('--- ' + name, flush=True)
        failures += parts[name]()
        wait_until(lambda: not termi_nous_running(), 30.0)  # writing its report, if it broke
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
