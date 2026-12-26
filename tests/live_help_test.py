# Live test of the Help buttons on errors (see live_harness.py): each opens the help window on the right file, at the
# right section, which is its first line shown.
#
#   boxes    a telnet host refused by its editor: the box's Help button, which leaves the box up;
#   banner   a telnet session and a web console to a port where nothing listens: the banner's Help button, clicked,
#            "Help on the Last Error" after it has gone, and the web console's own; Esc closes the help window;
#   windows  the Help buttons of the FTP, TFTP, Find Files, Type a Password, SSH keys and pull request windows;
#   ssh      a tunnel, and the files sidebar, that can't connect; the sidebar opened beside something that isn't SSH;
#   transfer a ZMODEM transfer the other side gives up;
#   assistant  a model server that answers with an error;
#   rdp      a Remote Desktop host where nothing listens, in the light theme and the narrowest panel;
#   vault    a KeePass database that doesn't open, when a host's saved password is chosen (needs KeePassXC);
#   update   a check that can't reach GitHub: a copy of the program whose address for it is a name that doesn't exist;
#   prompt   ssh's password box, with a saved password that is gone;
#   link     a link in the help window, which opens the browser: only run when named.
#
# Messages are posted, but for one real F1 key (skipped while the PC is in use). settings.json and workspace.json are put back by the harness. The servers are this test's own,
# on loopback.
#
#   python tests\live_help_test.py [boxes|banner|windows|...]...
import ctypes
import os
import shutil
import socket
import stat
import struct
import subprocess
import sys
import tempfile
import threading
import time
from ctypes import wintypes

from live_dialogs import (IDOK, Remote, children, class_of, click_button, close_dialog, dialogs_of, dismiss_box,
                          message_boxes, shot_window, text_of, wait_until)
from live_editors_test import click, palette, window
from live_harness import (CTRL, DEFAULT_EXE, KEYEVENTF_KEYUP, LASTINPUTINFO, SHIFT, Live, _key, _send, kernel32, pane,
                          user32)

IDHELP, VK_ESCAPE = 9, 0x1B
WM_KEYDOWN, EM_GETSELTEXT = 0x0100, 0x043E
EM_GETSEL, EM_LINEFROMCHAR, EM_GETFIRSTVISIBLELINE = 0x00B0, 0x00C9, 0x00CE
TROUBLE = 'If something goes wrong'
BLUE, LIGHT_BLUE = 0x38BDF8, 0x0369A1  # the banner's text and button, in the dark and light themes (Theme.cpp)
KP = os.path.join(os.environ['ProgramFiles'], 'KeePassXC', 'keepassxc-cli.exe')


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
        t.give_back_foreground()  # which goes to the panel when the help closes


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
            time.sleep(1.0)  # drawn, for its picture
            shot_window('help_box', box)
            t.check(user32.GetDpiForWindow(box) == user32.GetDpiForSystem(), 'the box is scaled whole, with no grey band')
            t.check(click_button(box, 'Help'), 'the box has a Help button')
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
    want = bytes([colour & 255, colour >> 8 & 255, colour >> 16 & 255])  # BGR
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


def click_banner(t, what, title, section, colour=BLUE, seconds=15.0):
    """The banner of an error comes up; its Help button, clicked, opens the help and closes it."""
    at = wait_until(lambda: banner_button(t, colour), seconds, 0.2)
    t.shot('help_banner_' + what.split()[-1])
    t.check(bool(at), what + ': a banner with a Help button')
    if at:
        t.check(bool(user32.IsWindowEnabled(t.hwnd)), what + ': it can be clicked')
        where = at[1] << 16 | at[0]
        for message, keys in ((0x0200, 0), (0x0201, 1), (0x0202, 0)):
            user32.PostMessageW(t.hwnd, message, keys, where)
        helped(t, what, title, section)
        t.check(wait_until(lambda: not banner_button(t, colour), 3.0), what + ': and the banner has gone')


def closed_port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


class Server:
    """Hands each connection to `each(connection, its number)`, until the end of the `with`."""

    def __init__(self, each):
        self.each, self.open = each, []

    def __enter__(self):
        self.s = socket.create_server(('127.0.0.1', 0))
        self.port = self.s.getsockname()[1]
        threading.Thread(target=self.serve, daemon=True).start()
        return self

    def serve(self):
        try:
            while True:
                c = self.s.accept()[0]
                self.open.append(c)
                threading.Thread(target=self.each, args=(c, len(self.open)), daemon=True).start()
        except OSError:
            pass  # closed

    def __exit__(self, *_):
        for c in [self.s] + self.open:
            c.close()


def test_ssh():
    # The session's connection is held without an answer, so that it stays open; the sidebar's own is refused.
    with Server(lambda c, n: c.close() if n > 1 else None) as silent:
        hosts = [{'name': 'tn-live silent', 'host': '127.0.0.1', 'port': silent.port, 'user': 'nobody'},
                 {'name': 'tn-live closed', 'host': '127.0.0.1', 'port': closed_port(), 'user': 'nobody'}]
        with Live(tabs=[pane('SSH: tn-live silent')], settings={'hosts': hosts, 'tunnels': []}, start_wait=4.0) as t:
            t.press(0x4C, CTRL + SHIFT, 0.5)
            click_banner(t, 'the files sidebar', 'SSH', TROUBLE)
        failures = t.failures
        tunnel = {'name': 'tn-live', 'host': 'tn-live closed', 'type': 'local', 'listenPort': closed_port(),
                  'targetHost': '127.0.0.1', 'targetPort': 9, 'autoStart': True}
        with Live(tabs=[pane('Command Prompt')], settings={'hosts': hosts, 'tunnels': [tunnel]}, start_wait=0.5) as t:
            click_banner(t, 'the tunnel', 'SSH', TROUBLE)
            t.press(0x4C, CTRL + SHIFT, 0.5)
            click_banner(t, 'the sidebar without SSH', 'SSH', 'Files')
    return failures + t.failures


def test_transfer():
    def give_up(c, _):
        time.sleep(1.0)
        c.sendall(b'rz\r**\x18B00000000000000\r\x8a\x11')  # ZRQINIT: a ZMODEM send begins
        time.sleep(2.0)
        c.sendall(b'\x18' * 8 + b'\x08' * 8)  # and is cancelled
    folder = tempfile.mkdtemp(prefix='tn-live-help-')
    try:
        with Server(give_up) as server:
            settings = {'telnetHosts': [{'name': 'tn-live', 'host': '127.0.0.1', 'port': server.port}],
                        'fileTransfers': {'folder': folder, 'autoZmodem': True}}
            with Live(tabs=[pane('Telnet: tn-live')], settings=settings, start_wait=0.5) as t:
                click_banner(t, 'the transfer', 'Telnet', 'File transfers')
        return t.failures
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def test_assistant():
    import live_assistant_keys_shells_test as panels

    def fail(c, _):
        c.recv(65536)
        body = b'{"error":{"message":"made-up failure"}}'
        c.sendall(b'HTTP/1.1 500 Internal Server Error\r\nContent-Type: application/json\r\nConnection: close\r\n'
                  b'Content-Length: %d\r\n\r\n' % len(body) + body)
        c.close()
    with Server(fail) as server:
        settings = {'assistant': {'provider': 'local', 'localServer': 'http://127.0.0.1:%d' % server.port, 'localModel': 'none'}}
        with Live(tabs=[pane('Command Prompt')], settings=settings) as t:
            panel = t.press_until(panels.VK_X, CTRL + SHIFT, lambda: panels.find_panel(t.hwnd))
            t.check(bool(panel), 'the AI Assistant panel opened')
            panels.send(panel, 'hello')
            click_banner(t, 'the assistant', 'AI Assistant', TROUBLE)
    return t.failures


def test_rdp():
    settings = {'rdpHosts': [{'name': 'tn-live', 'host': '127.0.0.1', 'port': closed_port()}], 'theme': 'light',
                'panelWidthPercent': 20,  # and no other tabs, whose bar would keep the panel wide
                'disabledPlugins': [n[:-3] for n in os.listdir(os.path.join(os.path.dirname(DEFAULT_EXE), 'help'))
                                    if n not in ('rdp.md', 'termi-nous.md')]}
    with Live(tabs=[pane('tn-live')], settings=settings, start_wait=0.5) as t:
        click_banner(t, 'the desktop', 'Remote Desktop', TROUBLE, LIGHT_BLUE, 40.0)
    return t.failures


def test_vault():
    if not os.path.exists(KP):
        print('SKIPPED: KeePassXC is not installed', flush=True)
        return 0
    folder = tempfile.mkdtemp(prefix='tn-live-help-')
    db, key, other = (os.path.join(folder, n) for n in ('help.kdbx', 'right.keyx', 'wrong.keyx'))
    try:
        for d, k in ((db, key), (os.path.join(folder, 'other.kdbx'), other)):
            subprocess.run([KP, 'db-create', '--set-key-file', k, d], capture_output=True, check=True, timeout=60)
        settings = {'passwordManagers': {'keepassDatabases': [{'database': db, 'keyFile': other, 'noPassword': True}]}, 'vncHosts': []}
        with Live(tabs=[pane('Command Prompt')], settings=settings) as t:
            palette(t, 'VNC Hosts')
            hosts = window('VNC Hosts')
            click_button(hosts, 'Add...')
            editor = window('Add VNC Host')
            click_button(editor, '...')
            chooser = window('Choose a Saved Password')
            t.check(click_button(chooser, 'Look in password managers'), 'the password chooser opened')
            boxes = wait_until(lambda: message_boxes(t.proc.pid), 15.0) or []
            t.shot('help_vault')
            t.check(bool(boxes) and "didn't open" in boxes[0][1], 'the chooser says that the database didn\'t open', repr(boxes))
            for box, _ in boxes:
                t.check(click_button(box, 'Help'), 'the box has a Help button')
                helped(t, 'the vault', 'Password Managers', TROUBLE)
                dismiss_box(box)
            for h in (chooser, editor, hosts):
                close_dialog(h)
        return t.failures
    finally:
        shutil.rmtree(folder, onerror=lambda f, path, _: (os.chmod(path, stat.S_IWRITE), f(path)))  # key files are read-only


def test_update():
    build, folder = os.path.dirname(os.path.abspath(DEFAULT_EXE)), tempfile.mkdtemp(prefix='tn-live-help-')
    try:
        for name in os.listdir(build):
            if name.startswith(('conpty', 'OpenConsole', 'clang_rt')):
                shutil.copy(os.path.join(build, name), folder)
        shutil.copytree(os.path.join(build, 'help'), os.path.join(folder, 'help'))
        with open(DEFAULT_EXE, 'rb') as f:
            program = f.read()
        if program.count(b'https://api.github.com/') != 1:
            raise SystemExit('the address asked for updates was not found once in the program')
        copy = os.path.join(folder, 'Termi-nous.exe')
        with open(copy, 'wb') as f:
            f.write(program.replace(b'https://api.github.com/', b'https://api.gh.invalid/'))
        with Live(exe=copy, tabs=[pane('Command Prompt')], settings={'checkForUpdates': False}) as t:
            palette(t, 'Check for Updates')
            click_banner(t, 'the update', 'Termi-nous', 'Updates')
        return t.failures
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def pc_idle():
    info = LASTINPUTINFO(ctypes.sizeof(LASTINPUTINFO), 0)
    user32.GetLastInputInfo(ctypes.byref(info))
    return kernel32.GetTickCount() - info.dwTime >= 2000


def real_f1(box):
    """F1 on the real keyboard, as a message box takes no posted one; False if the PC is in use or the box can't be in front."""
    idle = pc_idle()
    if idle:
        user32.SetForegroundWindow(box)
        time.sleep(0.5)
    if not idle or user32.GetForegroundWindow() != box:
        print('SKIPPED F1: ' + ('the box is not in front' if idle else 'the PC is being used'), flush=True)
        return False
    _send([_key(0x70), _key(0x70, 0, KEYEVENTF_KEYUP)])
    return True


def test_prompt():
    """ssh's password box is Termi-nous run again, by itself. F1 does what the button does."""
    with Live() as t:
        env = dict(os.environ, TERMINOUS_ASKPASS='1', TERMINOUS_ASKPASS_TITLE='tn-live', TERMINOUS_ASKPASS_CREDENTIAL='cred:tn-live-not-there')
        p = subprocess.Popen([os.path.abspath(DEFAULT_EXE), "nobody@127.0.0.1's password: "], env=env, stdout=subprocess.PIPE)
        try:
            prompt = window('Termi-nous: tn-live')
            t.check(bool(prompt) and click_button(prompt, 'Fill from cred:tn-live-not-there'), 'the password box opened')
            boxes = wait_until(lambda: message_boxes(p.pid), 6.0) or []
            t.check(bool(boxes) and "couldn't be read" in boxes[0][1], 'the saved password is not there', repr(boxes))
            for box, _ in boxes:
                t.check(click_button(box, 'Help'), 'the box has a Help button')
                helped(t, 'the prompt', 'Termi-nous', 'Secret Vault and saved passwords')
                if real_f1(box):
                    helped(t, 'F1', 'Termi-nous', 'Secret Vault and saved passwords')
                dismiss_box(box)
            close_dialog(prompt)
            t.check(wait_until(lambda: p.poll() is not None, 5.0), 'closed, it ends')
        finally:
            if p.poll() is None:
                p.kill()
    return t.failures


def test_link():
    """The last section's "reference" link, clicked: the browser shows the plugin's page on GitHub."""
    def titles():
        out = []
        each = user32.EnumWindows.argtypes[0](
            lambda h, _: out.append(text_of(h)) or True)
        user32.EnumWindows(each, 0)
        return out
    settings = {'telnetHosts': [{'name': 'tn-live', 'host': '127.0.0.1', 'port': closed_port()}]}
    with Live(tabs=[pane('Telnet: tn-live')], settings=settings, start_wait=4.0) as t:
        palette(t, 'Help on the Last Error')
        h = wait_until(help_window, 6.0)
        edit = children(h)[0]
        with Remote(t.proc.pid, 4096) as mem:
            def pair(offset):
                buf = ctypes.create_string_buffer(8)
                kernel32.ReadProcessMemory(mem.proc, ctypes.c_void_p(mem.addr + offset), buf, ctypes.c_size_t(8), None)
                return struct.unpack('<ii', buf.raw)
            mem.write(ctypes.create_unicode_buffer('reference'), 64)
            at, found = 0, None  # the last "reference"
            while True:
                mem.write(ctypes.create_string_buffer(struct.pack('<iiQii', at, -1, mem.addr + 64, 0, 0), 24))  # FINDTEXTEXW
                if user32.SendMessageW(edit, 0x047C, 1, mem.addr) < 0:  # EM_FINDTEXTEXW, FR_DOWN
                    break
                found = pair(16)
                at = found[1]
            t.check(bool(found), 'the help has a link to the reference')
            user32.SendMessageW(edit, 0x00D6, mem.addr, found[0] + 2)  # EM_POSFROMCHAR
            x, y = pair(0)
        where = (y + 6) << 16 | (x + 2)
        for message, keys in ((0x0200, 0), (0x0201, 1), (0x0202, 0)):
            user32.PostMessageW(edit, message, keys, where)
        got = wait_until(lambda: [n for n in titles() if 'Termi-nous/docs/plugins/telnet.md' in n], 20.0)
        t.check(bool(got), 'the browser opened the plugin\'s page on GitHub', repr([n for n in titles() if 'GitHub' in n or 'github' in n]))
        user32.PostMessageW(edit, WM_KEYDOWN, VK_ESCAPE, 0)
    return t.failures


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
    failures = t.failures
    settings['theme'] = 'dark'
    with Live(tabs=[pane('plugin:webconsoles:page:tn-live web')], settings=settings, start_wait=4.0) as t:
        t.shot('help_web')
        view = wait_until(lambda: next((h for h in children(t.hwnd) if text_of(h) == 'Help' and class_of(h) == 'Button'), None), 8.0)
        t.check(bool(view), 'the web console has a Help button')
        user32.PostMessageW(view, 0x00F5, 0, 0)
        helped(t, 'the web console', 'Web Consoles', TROUBLE)
    return failures + t.failures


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
    tests = {'boxes': test_boxes, 'banner': test_banner, 'windows': test_windows, 'ssh': test_ssh, 'transfer': test_transfer,
             'assistant': test_assistant, 'rdp': test_rdp, 'vault': test_vault, 'update': test_update, 'prompt': test_prompt,
             'link': test_link}
    failures = 0
    for name in sys.argv[1:] or [n for n in tests if n != 'link']:
        print('--- ' + name, flush=True)
        failures += tests[name]()
    print('help: %d failed' % failures)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
