# Live test of the Help buttons on errors (see live_harness.py): each opens the help window on the right file, at the
# right section, which is its first line shown.
#
#   boxes    a telnet host refused by its editor: the box's Help button, which leaves the box up;
#   banner   a telnet session and a web console to a port where nothing listens: the banner's Help button, clicked,
#            "Help on the Last Error" after it has gone, and the web console's own; Esc closes the help window;
#   windows  the Help buttons of the FTP, TFTP, Find Files, Type a Password, SSH keys and pull request windows.
#
# Only messages are posted. settings.json and workspace.json are put back by the harness.
#
#   python tests\live_help_test.py [boxes|banner|windows]...
import ctypes
import socket
import sys
import time
from ctypes import wintypes

from live_dialogs import (IDOK, Remote, children, class_of, click_button, close_dialog, dialogs_of, dismiss_box,
                          message_boxes, shot_window, text_of, wait_until)
from live_editors_test import click, palette, window
from live_harness import Live, pane, user32

IDHELP, VK_ESCAPE = 9, 0x1B
WM_KEYDOWN, EM_GETSELTEXT = 0x0100, 0x043E
EM_GETSEL, EM_LINEFROMCHAR, EM_GETFIRSTVISIBLELINE = 0x00B0, 0x00C9, 0x00CE
TROUBLE = 'If something goes wrong'


def help_window():
    h = user32.FindWindowW('TermiNousHelp', None)
    return h if h and user32.IsWindowVisible(h) else None


def shown():
    """(title, selected heading, how many lines below the top it is) of the help window."""
    h = help_window()
    if not h:
        return None
    edit = children(h)[0]
    pid = wintypes.DWORD()
    user32.GetWindowThreadProcessId(h, ctypes.byref(pid))
    start = user32.SendMessageW(edit, EM_GETSEL, 0, 0) & 0xFFFF
    with Remote(pid.value, 4096) as mem:
        user32.SendMessageW(edit, EM_GETSELTEXT, 0, mem.addr)
        selected = mem.read_text(0, 1000)
    below = user32.SendMessageW(edit, EM_LINEFROMCHAR, start, 0) - user32.SendMessageW(edit, EM_GETFIRSTVISIBLELINE, 0, 0)
    return text_of(h), selected, below


def helped(t, what, title, section, picture=None):
    """The help window came up on `title`'s help at `section`; closed again with Esc."""
    ok = lambda: (lambda s: s and title in s[0] and s[1].startswith(section) and s)(shown())
    got = wait_until(ok, 6.0)
    # At the top, or as near as the end of the file allows.
    t.check(bool(got), '%s: help on %s, at "%s"' % (what, title, section), repr(shown()))
    if got:
        t.check(0 <= got[2] <= 25, '%s: the section is in view' % what, repr(got))
    if picture:
        time.sleep(0.5)
        shot_window(picture, help_window())
    if help_window():
        user32.PostMessageW(children(help_window())[0], WM_KEYDOWN, VK_ESCAPE, 0)
        t.check(wait_until(lambda: not help_window(), 4.0), '%s: Esc closes it' % what)


def test_boxes():
    with Live(settings={'telnetHosts': []}) as t:
        palette(t, 'Telnet Hosts...')
        dialog = window('Telnet Hosts')
        t.check(bool(dialog), 'Telnet Hosts... opened')
        for add in ('Add...', 'New...'):
            if click_button(dialog, add):
                break
        editor = wait_until(lambda: next((h for title in ('Add Telnet Host', 'Telnet Host', 'New Telnet Host')
                                          for h in [user32.FindWindowW('#32770', title)] if h), None), 6.0)
        t.check(bool(editor), 'its editor opened')
        click(editor, IDOK)  # with nothing filled in
        boxes = wait_until(lambda: message_boxes(t.proc.pid), 5.0) or []
        t.check(bool(boxes), 'an empty host is refused')
        for box, _ in boxes:
            t.check(click_button(box, 'Help'), 'the box has a Help button')
            shot_window('help_box', box)
            helped(t, 'the box', 'Telnet', 'Each host', 'help_telnet')
            t.check(t.proc.poll() is None, 'Termi-nous still runs')
            t.check(user32.IsWindow(box) and user32.IsWindowVisible(box), 'the box is still up')
            t.check(dismiss_box(box), 'OK closes it')
        close_dialog(editor)
        close_dialog(dialog)
    return t.failures


def banner_button(t, colour):
    """The middle of the banner's Help button, by its outline: two lines of `colour`, one above the other."""
    w, h, data = t.screenshot()
    scale = user32.GetDpiForWindow(t.hwnd) / 96.0
    want = bytes([colour & 255, colour >> 8 & 255, colour >> 16 & 255])
    long, tall = int(42 * scale), 24 * scale
    lines = []
    for y in range(h):
        row, x = data[y * w * 4:(y + 1) * w * 4], 0
        run = b''.join([want + b'\xff']) * long
        at = row.find(run)
        if at < 0:
            at = row.find((want + b'\x00') * long)
        if at >= 0 and at % 4 == 0:
            lines.append((at // 4, y))
    for x, y in lines:
        for x2, y2 in lines:
            if abs(x - x2) <= 2 and abs((y2 - y) - tall) <= 3:
                return x + long // 2, (y + y2) // 2
    return None


def test_banner():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        port = s.getsockname()[1]
    settings = {'theme': 'highContrast', 'telnetHosts': [{'name': 'tn-live telnet', 'host': '127.0.0.1', 'port': port}],
                'webConsoles': [{'name': 'tn-live web', 'url': 'http://127.0.0.1:%d/' % port}]}
    with Live(tabs=[pane('Telnet: tn-live telnet')], settings=settings, start_wait=0.5) as t:
        at = wait_until(lambda: banner_button(t, 0xFFFF00), 8.0, 0.2)
        t.shot('help_banner')
        t.check(bool(at), 'the failed session has a banner with a Help button')
        if at:
            where = at[1] << 16 | at[0]
            user32.PostMessageW(t.hwnd, 0x0200, 0, where)
            user32.PostMessageW(t.hwnd, 0x0201, 1, where)
            user32.PostMessageW(t.hwnd, 0x0202, 0, where)
            helped(t, 'the banner', 'Telnet', TROUBLE, 'help_contrast')
            t.check(not banner_button(t, 0xFFFF00), 'and the banner has gone')
        palette(t, 'Help on the Last Error')
        helped(t, 'the palette', 'Telnet', TROUBLE)
    settings['theme'] = 'dark'
    with Live(tabs=[pane('plugin:webconsoles:page:tn-live web')], settings=settings, start_wait=4.0) as t:
        t.shot('help_web')
        view = wait_until(lambda: next((h for h in children(t.hwnd) if text_of(h) == 'Help' and class_of(h) == 'Button'), None), 8.0)
        t.check(bool(view), 'the web console has a Help button')
        user32.PostMessageW(view, 0x00F5, 0, 0)
        helped(t, 'the web console', 'Web Consoles', TROUBLE)
    return t.failures


def test_windows():
    windows = [('FTP Sites...', 'FTP', 'FTP', TROUBLE), ('TFTP Server...', None, 'TFTP', TROUBLE),
               ('Find Files...', None, 'Termi-nous', 'Find Files'),
               ('Type a Password from a Password Manager...', 'Type a Password', 'Password Managers', TROUBLE),
               ('SSH Keys and Known Hosts...', 'SSH Keys & Known Hosts', 'SSH', 'Keys and known hosts'),
               ('SSH: Diff PR with Host', None, 'SSH', "Uploading a pull request's files")]
    with Live(settings={'hosts': [{'name': 'tn-live', 'host': '192.0.2.1'}], 'disabledPlugins': []}) as t:
        for command, title, file, section in windows:
            palette(t, command)
            find = lambda: window(title, 0.1) if title else next((user32.GetParent(b) for b in all_help_buttons(t)), None)
            dialog = wait_until(find, 8.0)
            t.check(bool(dialog), command + ' opened')
            if not dialog:
                continue
            user32.SetWindowPos(dialog, ctypes.c_void_p(-1), 0, 0, 0, 0, 0x13)  # topmost, for its picture: over the panel
            time.sleep(0.5)
            shot_window('help_in_' + file + '_' + section[:4].strip(), dialog)
            click(dialog, IDHELP)
            helped(t, command, file, section)
            close_dialog(dialog)
    return t.failures


def all_help_buttons(t):
    return [c for h, _, buttons in dialogs_of(t.proc.pid) if 'Help' in buttons
            for c in children(h) if text_of(c).replace('&', '') == 'Help']


def main():
    tests = {'boxes': test_boxes, 'banner': test_banner, 'windows': test_windows}
    failures = 0
    for name in sys.argv[1:] or tests:
        print('--- ' + name, flush=True)
        failures += tests[name]()
    print('help: %d failed' % failures)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
