# Live test of what happens when things go wrong (see live_harness.py), and of the error log, errors.log (the tests'
# own, not the user's: TN_ERROR_LOG):
#
#   locked     settings.json held open by another program while Termi-nous starts: it starts with the defaults, says so in
#              the log, and leaves the file as it was, byte for byte.
#   plugins    a copy of the program with a plugin that throws in every function, one that isn't a program at all, and a
#              trigger that isn't a regular expression: Termi-nous starts, logs all three and goes on.
#   sessions   telnet, VNC, RCON and a web page to a port where nothing listens: each is logged with the reason.
#   crash      a crash, made by a thread this test starts in Termi-nous at an address where there is no code: the last
#              line of the log says what and where.
#   dialog     a copy of the program with a plugin whose dialog throws when its button is pressed: a box says so, its
#              Help button opens the help, the dialog still works, and it is logged.
#   helped     what live_help_test.py makes fail, in the log: the files sidebar, a tunnel, a ZMODEM transfer, the AI
#              Assistant, Remote Desktop, a KeePass database (needs KeePassXC) and an update check.
#   ftp        a server that isn't there, a folder that isn't there, a folder that can't be made, a file dropped on a
#              folder that has gone, and a download of a file that has gone (Windows' folder box, typed into with the
#              real keyboard: skipped while the PC is in use).
#   compare    a pull request compared with a base branch that isn't there.
#   tftp       a file that isn't there, a device that gives up, and the server stopped halfway.
#   saving     settings.json held open by another program when a host is added.
#   nohelp     a plugin whose help file is missing, when the Help button of its error is pressed.
#   throwing   a plugin that throws in everything but its start, until Termi-nous has ended.
#   webview    a web console when WebView2 isn't installed.
#   webcrash   a web console whose WebView2 is ended, first the page's process,
#              then all of it: the pane says so, and Reload opens the page again.
#   ssh        a session to a port where nothing listens.
#   upload     a pull request's files, and a file dropped on the files sidebar, for a folder that has gone from the host
#              (the test sshd in WSL's Ubuntu, wsl_test_servers.sh).
#   open       Open Error Log, with a log and without one. It opens in the user's own program for .log files, where it
#              is left open (closing that could close their work): only run when named.
#
# Only messages are posted. settings.json and workspace.json are put back by the harness.
#
#   python tests\live_errors_test.py [locked|plugins|sessions|crash|dialog|...]...
import ctypes
import json
import os
import re
import shutil
import socket
import sys
import tempfile
import time

import live_harness
from live_dialogs import (children, class_of, click_button, close_dialog, dismiss_box, message_boxes, pick_folder,
                          shot_window, text_of, wait_until)
from live_editors_test import click, fill, palette, window
from live_harness import DEFAULT_EXE, ERROR_LOG, Live, kernel32, pane, user32
from live_rcon_test import answer_password, rcon_tab

LINE = re.compile(r'^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ \[[\w-]+\] pid \d+: .+$')


def log():
    if not os.path.exists(ERROR_LOG):
        return ''
    with open(ERROR_LOG, encoding='utf-8', newline='') as f:
        return f.read()


def logged(t, pattern, what, seconds=15.0):
    found = wait_until(lambda: re.search(pattern, log()), seconds, 0.25)
    t.check(bool(found), 'logged: ' + what, 'the log has:\n' + log())


def well_formed(t):
    lines = log().split('\r\n')
    bad = [x for x in lines[:-1] if not LINE.match(x)]
    t.check(lines[-1] == '' and not bad, 'every line of the log has its time, source and process', repr(bad))


def closed_port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


class HeldOpen(Live):
    """Settings.json is opened, shared with nobody, just before the program is started."""
    handle = None

    def _start(self):
        start = live_harness.subprocess.Popen

        def hold(*args, **kwargs):
            kernel32.CreateFileW.restype = ctypes.c_void_p
            self.written = open(self.settings_path, 'rb').read()
            self.handle = kernel32.CreateFileW(self.settings_path, 0x80000000, 0, None, 3, 0, None)
            return start(*args, **kwargs)
        live_harness.subprocess.Popen = hold
        try:
            super()._start()
        finally:
            live_harness.subprocess.Popen = start

    def ready(self):
        self.monitor = self.monitor_of(self.hwnd)  # the defaults don't put it where it was
        super().ready()

    def let_go(self):
        if self.handle:
            kernel32.CloseHandle(ctypes.c_void_p(self.handle))
            self.handle = None

    def _stop(self):
        self.let_go()  # or the harness couldn't put it back
        super()._stop()


def test_locked():
    with HeldOpen(settings={'liveErrorsTest': 'kept'}) as t:
        t.check(t.handle not in (None, ctypes.c_void_p(-1).value), 'settings.json was held open')
        logged(t, r"\[Termi-nous\].*settings\.json couldn't be read, so the defaults are used", 'settings.json is in use')
        t.let_go()
        t.check(open(t.settings_path, 'rb').read() == t.written, 'settings.json was left as it was')
        well_formed(t)
    return t.failures


class Copy:
    """A copy of the program with the probe plugin, told in which way to misbehave."""

    def __init__(self, fault):
        self.fault = fault

    def __enter__(self):
        self.folder = tempfile.mkdtemp(prefix='tn-live-errors-')
        build = os.path.dirname(os.path.abspath(DEFAULT_EXE))
        for name in os.listdir(build):
            if name == 'Termi-nous.exe' or name.startswith(('conpty', 'OpenConsole', 'clang_rt')):
                shutil.copy(os.path.join(build, name), self.folder)
        shutil.copytree(os.path.join(build, 'plugins'), os.path.join(self.folder, 'plugins'),
                        ignore=shutil.ignore_patterns('*.pdb', '*.lib', '*.exp', '*.ilk'))
        shutil.copy(os.path.join(build, 'test_plugins', 'probe.dll'), os.path.join(self.folder, 'plugins'))
        shutil.copytree(os.path.join(build, 'help'), os.path.join(self.folder, 'help'))
        shutil.copy(os.path.join(build, 'help', 'telnet.md'), os.path.join(self.folder, 'help', 'probe.md'))
        os.environ['TN_PROBE_FAULT'] = self.fault
        self.exe = os.path.join(self.folder, 'Termi-nous.exe')
        return self

    def __exit__(self, *_):
        os.environ.pop('TN_PROBE_FAULT', None)
        shutil.rmtree(self.folder, ignore_errors=True)


def test_plugins():
    with Copy('throw-load') as copy:
        with open(os.path.join(copy.folder, 'plugins', 'broken.dll'), 'w') as f:
            f.write('not a program')
        with Live(exe=copy.exe, settings={'triggers': [{'pattern': '(unclosed'}]}) as t:
            logged(t, r"Loading the broken plugin: Windows couldn't load broken\.dll: \S+", 'the broken plugin file, with why')
            logged(t, r'The probe plugin had an unexpected error, starting: probe broke', 'the plugin that throws')
            logged(t, r'trigger pattern "\(unclosed" isn\'t a valid regular expression', 'the bad trigger')
            t.check(t.proc.poll() is None and user32.IsWindow(t.hwnd), 'Termi-nous goes on')
            t.shot('errors_plugins')
            well_formed(t)
    return t.failures


def test_dialog():
    from live_help_test import helped
    with Copy('dialog') as copy:
        with Live(exe=copy.exe, tabs=[pane('Command Prompt')]) as t:
            dialog = window('Probe Dialog')
            t.check(bool(dialog) and click_button(dialog, 'Do It'), 'the dialog opened, and its button was pressed')
            boxes = wait_until(lambda: message_boxes(t.proc.pid), 6.0) or []
            t.check(bool(boxes) and 'unexpected error' in boxes[0][1] and 'probe broke' in boxes[0][1],
                    'a box says that it went wrong, and why', repr(boxes))
            for box, _ in boxes[:1]:
                time.sleep(0.5)
                shot_window('errors_dialog', box)
                t.check(click_button(box, 'Help'), 'the box has a Help button')
                helped(t, 'the box', 'Telnet', 'If something goes wrong')  # the copy's probe.md is Telnet's
                t.check(dismiss_box(box), 'OK closes it')
            logged(t, r'\[probe\].*An unexpected error in a window \(message 273\): probe broke', 'the dialog\'s error')
            t.check(bool(user32.IsWindow(dialog)) and bool(user32.IsWindowEnabled(dialog)), 'the dialog can still be used')
            close_dialog(dialog)
            t.check(wait_until(lambda: not user32.IsWindow(dialog), 4.0), 'and closes')
            t.check(t.proc.poll() is None, 'Termi-nous goes on')
            well_formed(t)
    return t.failures


def test_sessions():
    port = closed_port()
    hosts = {'telnetHosts': [{'name': 'tn-live telnet', 'host': '127.0.0.1', 'port': port}],
             'vncHosts': [{'name': 'tn-live vnc', 'host': '127.0.0.1', 'port': port}],
             'webConsoles': [{'name': 'tn-live web', 'url': 'http://127.0.0.1:%d/' % port}]}
    tabs = [pane('Telnet: tn-live telnet'), pane('tn-live vnc'), pane('tn-live web'), rcon_tab('127.0.0.1:%d' % port)]
    with Live(tabs=tabs, settings=hosts, start_wait=2.0) as t:
        answer_password(t)
        logged(t, r'\[telnet\].*Telnet to 127\.0\.0\.1:%d: Could not connect to 127\.0\.0\.1: \S+' % port, 'telnet')
        logged(t, r'\[vnc\].*VNC to 127\.0\.0\.1:%d: \S+' % port, 'VNC')
        logged(t, r'\[rcon\].*RCON to .*:%d\): Could not connect to 127\.0\.0\.1:%d: \S+' % (port, port), 'RCON')
        logged(t, r"\[webconsoles\].*Web console tn-live web .*couldn't be opened: the connection was refused", 'the web page', 25.0)
        well_formed(t)
        t.shot('errors_sessions')
        print(log())
    return t.failures


class Tally:
    """For the checks made once the program has gone."""
    check, failures = Live.check, 0

    def __init__(self):
        self.checks = 0


def test_helped():
    """Each failure as live_help_test.py makes it; here only its line in the log is new."""
    import live_help_test as tests
    expected = [
        ('ssh', [(r'\[ssh\].*Files on tn-live silent: \S+', 'the files sidebar, with why'),
                 (r"\[ssh\].*Tunnel tn-live couldn't open\. .*refused\. Trying again\.", 'the tunnel, with why')]),
        ('transfer', [(r'\[telnet\].*ZMODEM.*: \S+', 'the transfer')]),
        ('assistant', [(r'\[assistant\].*Asking none: .*made-up failure', "the assistant, with the server's words")]),
        ('rdp', [(r'\[rdp\].*Remote Desktop to 127\.0\.0\.1:\d+: .+ \(reason \d+\)', 'Remote Desktop, with why')]),
        ('vault', [(r'\[vault\].*Asking keepassxc-cli\.exe: it ended with code -?\d+', 'the password manager'),
                   (r"\[vault\].*The KeePass database help\.kdbx: it didn't open", 'which database')]),
        ('update', [(r'\[Termi-nous\].*[Uu]pdate', 'the update check')])]
    failures = 0
    for name, patterns in expected:
        if os.path.exists(ERROR_LOG):
            os.remove(ERROR_LOG)
        print('- ' + name, flush=True)
        failures += getattr(tests, 'test_' + name)()
        if name == 'vault' and not os.path.exists(tests.KP):
            continue
        after = Tally()
        for pattern, what in patterns:
            logged(after, pattern, what, 2.0)
        well_formed(after)
        after.check('tn-live-help-' not in log() or name == 'transfer', 'and no more than it should say')
        print(log())
        failures += after.failures
    return failures


def choose(dialog, control, index):
    combo = user32.GetDlgItem(dialog, control)
    user32.SendMessageW(combo, 0x014E, index, 0)  # CB_SETCURSEL
    user32.SendMessageW(dialog, 0x0111, 1 << 16 | control, combo)  # WM_COMMAND, CBN_SELCHANGE


def test_ftp():
    from ftp_client_test import start_server
    from live_help_test import pc_idle
    from live_ssh_sidebar_tunnel_test import drop
    SITE, CONNECT, PATH, GO, NEW_FOLDER, LIST, STATUS, ANSWER, DOWNLOAD = 100, 101, 110, 111, 132, 120, 140, 300, 130
    root = tempfile.mkdtemp(prefix='tn-live-errors-')
    os.mkdir(os.path.join(root, 'there'))
    work = tempfile.mkdtemp(prefix='tn-live-errors-')
    for path in (os.path.join(root, 'there', 'gone.txt'), os.path.join(work, 'sent.txt')):
        with open(path, 'w') as f:
            f.write('made up')
    server, port = start_server(root, 'plain')
    closed = closed_port()
    site = {'host': '127.0.0.1', 'user': 'tester', 'security': 'none'}
    sites = [dict(site, name='tn-live gone', port=closed), dict(site, name='tn-live there', port=port)]
    try:
        with Live(tabs=[pane('Command Prompt')], settings={'ftpSites': sites}, keyboard=True) as t:
            palette(t, 'FTP Sites')
            ftp = window('FTP')
            status = lambda: text_of(user32.GetDlgItem(ftp, STATUS))

            def answer(title, value):
                box = window(title)
                fill(box, ANSWER, value)
                click(box, 1)
                return wait_until(lambda: not user32.IsWindow(box), 4.0)

            choose(ftp, SITE, 0)
            click(ftp, CONNECT)
            t.check(answer('Connect to tn-live gone', 'made-up-pass'), 'a site where nothing listens, connected to')
            logged(t, r'\[ftp\].*Connecting to tn-live gone \(127\.0\.0\.1:%d\): \S+' % closed, 'the connection, with why')
            choose(ftp, SITE, 1)
            click(ftp, CONNECT)
            answer('Connect to tn-live there', 'tn-ftp-pass')
            t.check(wait_until(lambda: user32.SendMessageW(user32.GetDlgItem(ftp, LIST), 0x1004, 0, 0) == 1, 10.0),
                    'the site that is there, connected to', status())
            fill(ftp, PATH, '/not there')
            click(ftp, GO)
            logged(t, r'\[ftp\].*Reading the folder /not there: The server said: 5\d\d \S+', "a folder that isn't there, with the server's answer")
            click(ftp, NEW_FOLDER)
            answer('New Folder', 'there')
            logged(t, r'\[ftp\].*Making there: The server said: 5\d\d \S+', "a folder that can't be made")
            rows = lambda: user32.SendMessageW(user32.GetDlgItem(ftp, LIST), 0x1004, 0, 0)
            fill(ftp, PATH, '/there')
            click(ftp, GO)
            t.check(wait_until(lambda: '/there' in status() and rows() == 1, 8.0), 'the folder with a file opened', status())
            os.remove(os.path.join(root, 'there', 'gone.txt'))
            if pc_idle():
                user32.PostMessageW(user32.GetDlgItem(ftp, LIST), 0x0100, 0x24, 0)  # WM_KEYDOWN, Home: the file
                time.sleep(0.4)
                click(ftp, DOWNLOAD)
                t.check(pick_folder('Download to', work), 'Download asks where')
                logged(t, r'\[ftp\].*Downloading to \S+: The server said: 5\d\d \S+', 'the download')
                print(status())
                t.check(os.listdir(work) == ['sent.txt'], 'and nothing half made is left', repr(os.listdir(work)))
            else:
                print('SKIPPED the download: the PC is being used', flush=True)
            os.rmdir(os.path.join(root, 'there'))
            drop(ftp, [os.path.join(work, 'sent.txt')])
            logged(t, r'\[ftp\].*Uploading to /there: The server said: 5\d\d \S+', 'the upload')
            print(status())
            t.check('pass' not in log().lower(), 'no password in the log', log())
            well_formed(t)
            print(log())
            close_dialog(ftp)
        return t.failures
    finally:
        server.kill()
        server.wait()
        shutil.rmtree(root, ignore_errors=True)
        shutil.rmtree(work, ignore_errors=True)


def test_compare():
    MODE, INPUT, COMPARE, STATUS = 204, 205, 208, 214
    with Live(tabs=[pane('Command Prompt')], settings={'hosts': [{'name': 'tn-live', 'host': '127.0.0.1', 'port': closed_port()}]}) as t:
        palette(t, 'SSH: Diff PR with Host')
        dialog = window('Diff PR with SSH Host & Upload Changed Files')
        fill(dialog, 202, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
        choose(dialog, MODE, 1)  # against a base branch
        fill(dialog, INPUT, 'tn-live-no-such-branch')
        click(dialog, COMPARE)
        logged(t, r'\[ssh\].*Comparing a pull request: \S+', "a base branch that isn't there, with why", 30.0)
        print(text_of(user32.GetDlgItem(dialog, STATUS)))
        well_formed(t)
        print(log())
        close_dialog(dialog)
    return t.failures


def test_tftp():
    folder = tempfile.mkdtemp(prefix='tn-live-errors-')
    with open(os.path.join(folder, 'there.bin'), 'wb') as f:
        f.write(b'x' * 5000)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(('127.0.0.1', 0))
        port = s.getsockname()[1]

    def ask(name):
        device = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        device.settimeout(5)
        device.sendto(b'\0\1' + name + b'\0octet\0', ('127.0.0.1', port))
        return (device,) + device.recvfrom(1024)
    try:
        with Live(tabs=[pane('Command Prompt')], settings={'disabledPlugins': [], 'tftp': {'folder': folder, 'address': '127.0.0.1', 'port': port}}) as t:
            palette(t, 'TFTP Server...')
            server = window('TFTP Server')
            t.check(bool(server) and click_button(server, 'Start'), 'the TFTP server window opened')
            time.sleep(1.0)
            device, answer, _ = ask(b'missing.bin')
            t.check(answer[:2] == b'\0\5', 'the device is told that the file is not there', repr(answer))
            device.close()
            logged(t, r'\[tftp\].*TFTP: missing\.bin for 127\.0\.0\.1\S*: \S+', "a file that isn't there")
            device, answer, where = ask(b'there.bin')
            t.check(answer[:4] == b'\0\3\0\1', 'a file that is there begins', repr(answer[:8]))
            device.sendto(b'\0\5\0\0made-up reason\0', where)
            logged(t, r'\[tftp\].*TFTP: there\.bin for 127\.0\.0\.1\S*: .*made-up reason', 'a device that gives up, with its reason')
            device.close()
            device, _, _ = ask(b'there.bin')
            click_button(server, 'Stop')
            logged(t, r'\[tftp\].*TFTP: there\.bin for 127\.0\.0\.1\S*: The server was stopped', 'the server stopped halfway')
            device.close()
            well_formed(t)
            print(log())
            close_dialog(server)
        return t.failures
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def test_saving():
    from live_help_test import BLUE, banner_button
    with Live(tabs=[pane('Command Prompt')], settings={'telnetHosts': []}) as t:
        palette(t, 'Telnet Hosts...')
        hosts = window('Telnet Hosts')
        click_button(hosts, 'Add...')
        editor = window('Add Telnet Host')
        written = open(t.settings_path, 'rb').read()
        kernel32.CreateFileW.restype = ctypes.c_void_p
        handle = kernel32.CreateFileW(t.settings_path, 0x80000000, 1, None, 3, 0, None)  # read, and only read by others
        try:
            for edit, value in zip([c for c in children(editor) if class_of(c) == 'Edit'], ('tn-live', '127.0.0.1')):
                fill(editor, user32.GetDlgCtrlID(edit), value)
            click(editor, 1)
            wait_until(lambda: not user32.IsWindow(editor), 4.0)
            click(hosts, 1)
            t.check(bool(wait_until(lambda: banner_button(t, BLUE), 6.0)), 'a banner with a Help button says that it could not be saved')
            t.shot('errors_saving')
            logged(t, r"Saving settings\.json: \S+", 'the settings, with why')
            t.check(open(t.settings_path, 'rb').read() == written, 'settings.json was left as it was')
        finally:
            kernel32.CloseHandle(ctypes.c_void_p(handle))
        for dialog in (editor, hosts):
            if user32.IsWindow(dialog):
                close_dialog(dialog)
        well_formed(t)
        print(log())
    return t.failures


def test_nohelp():
    with Copy('dialog') as copy:
        os.remove(os.path.join(copy.folder, 'help', 'probe.md'))
        with Live(exe=copy.exe, tabs=[pane('Command Prompt')]) as t:
            dialog = window('Probe Dialog')
            click_button(dialog, 'Do It')
            box = (wait_until(lambda: message_boxes(t.proc.pid), 6.0) or [(None, '')])[0][0]
            t.check(bool(box) and click_button(box, 'Help'), "the plugin's error has a Help button")
            told = wait_until(lambda: [b for b in message_boxes(t.proc.pid) if "couldn't be read" in b[1]], 6.0) or []
            t.check(bool(told), 'pressed, a box says that the help file is missing', repr(message_boxes(t.proc.pid)))
            logged(t, r"The help file .*probe\.md couldn't be read", 'the help file')
            for b in [b for b, _ in told] + [box]:
                dismiss_box(b)
            close_dialog(dialog)
            t.check(t.proc.poll() is None, 'Termi-nous goes on')
            well_formed(t)
    return t.failures


def test_throwing():
    with Copy('throw') as copy:
        with Live(exe=copy.exe, tabs=[pane('Command Prompt')]) as t:
            t.check(t.proc.poll() is None, 'Termi-nous starts')
            palette(t, 'Exit Termi-nous')
            t.check(wait_until(lambda: t.proc.poll() is not None, 10.0), 'and ends when asked to')
            t.check(t.proc.poll() == 0, 'as it should', repr(t.proc.poll()))
        logged(t, r'The probe plugin had an unexpected error, .+: probe broke', 'the plugin that throws, and at what')
        well_formed(t)
        print(log())
    return t.failures


def test_webview():
    # Where Termi-nous looks for it: nowhere that has it.
    folder, places = tempfile.mkdtemp(prefix='tn-live-errors-'), ('ProgramFiles', 'ProgramFiles(x86)', 'LOCALAPPDATA')
    before = {name: os.environ[name] for name in places}
    os.environ.update({name: folder for name in places})
    try:
        with Live(tabs=[pane('tn-live web')], settings={'webConsoles': [{'name': 'tn-live web', 'url': 'http://127.0.0.1:%d/' % closed_port()}]}) as t:
            logged(t, r'\[webconsoles\].*Web console tn-live web: .*WebView2 Runtime not found', "WebView2 isn't there")
            t.shot('errors_webview')
            t.check(t.proc.poll() is None, 'Termi-nous goes on')
            well_formed(t)
            print(log())
        return t.failures
    finally:
        os.environ.update(before)
        shutil.rmtree(folder, ignore_errors=True)


def test_webcrash():
    import http.server
    import subprocess
    import threading
    asked = []

    class Page(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            asked.append(self.path)
            self.send_response(200)
            self.end_headers()
            self.wfile.write(b'made up')

        def log_message(self, *_):
            pass
    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Page)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    pages = lambda: asked.count('/')

    def end(t, renderer):
        """This Termi-nous's own WebView2, or only its page."""
        query = ("$m = Get-CimInstance Win32_Process -Filter \"Name='msedgewebview2.exe' and ParentProcessId=%d\"; " % t.proc.pid +
                 ("Get-CimInstance Win32_Process -Filter \"Name='msedgewebview2.exe'\" | Where-Object { $m.ProcessId -contains "
                  "$_.ParentProcessId -and $_.CommandLine -match '--type=renderer' }" if renderer else '$m') +
                 ' | ForEach-Object { Stop-Process -Id $_.ProcessId -Force; $_.ProcessId }')
        return subprocess.run(['powershell', '-NoProfile', '-Command', query], capture_output=True, text=True).stdout.split()
    try:
        with Live(tabs=[pane('tn-live web')], settings={'webConsoles': [{'name': 'tn-live web', 'url': 'http://127.0.0.1:%d/' % server.server_port}]}) as t:
            t.check(wait_until(pages, 15.0), 'the page opened')
            time.sleep(1.0)
            t.check(bool(end(t, True)), "the page's process was ended")
            logged(t, r"\[webconsoles\].*Web console tn-live web: the page's process ended unexpectedly", 'the page')
            t.check(bool(end(t, False)), 'all of WebView2 was ended')
            logged(t, r'\[webconsoles\].*Web console tn-live web: The web page stopped: .*Click Reload', 'WebView2')
            time.sleep(0.5)
            t.shot('errors_webcrash')
            before = pages()
            t.check(click_button(t.hwnd, 'Reload') and wait_until(lambda: pages() > before, 15.0), 'Reload opens the page again')
            time.sleep(1.0)
            t.shot('errors_webcrash_reloaded')
            t.check(t.proc.poll() is None, 'Termi-nous goes on')
            well_formed(t)
        return t.failures
    finally:
        server.shutdown()


def test_ssh():
    host = {'name': 'tn-live closed', 'host': '127.0.0.1', 'port': closed_port(), 'user': 'nobody'}
    with Live(tabs=[pane('SSH: tn-live closed')], settings={'hosts': [host]}) as t:
        logged(t, r"\[Termi-nous\].*tn-live closed.*: ssh couldn't connect, or lost the connection", 'the session')
        well_formed(t)
    return t.failures


def test_upload():
    import subprocess
    import live_ssh_sidebar_tunnel_test as ssh
    HOST, REMOTE_DIR, LOCAL_DIR, MODE, INPUT, COMPARE, LIST, UPLOAD, STATUS = 200, 201, 202, 204, 205, 208, 210, 212, 214
    folder = tempfile.mkdtemp(prefix='tn-live-errors-')
    key, known, repo, remote = (os.path.join(folder, n) for n in ('key', 'known', 'repo', 'remote'))
    os.mkdir(repo)
    os.mkdir(remote)

    def git(*args):
        subprocess.run(['git', '-C', repo, '-c', 'user.name=tn-live', '-c', 'user.email=tn-live@example.invalid', '-c',
                        'commit.gpgsign=false'] + list(args), check=True, capture_output=True)
    git('init', '-b', 'base')
    git('commit', '--allow-empty', '-m', 'base')
    git('checkout', '-b', 'change')
    ssh.write(os.path.join(repo, 'new.txt'), 'new')
    git('add', 'new.txt')
    git('commit', '-m', 'change')
    subprocess.run(['ssh-keygen.exe', '-q', '-t', 'ed25519', '-N', '', '-C', 'tn-live', '-f', key], check=True)
    keep = subprocess.Popen(['wsl.exe', '-d', 'Ubuntu', '--', 'sleep', '300'], stdin=subprocess.DEVNULL,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        code, out = ssh.wsl('bash', ssh.SERVERS, 'start', ssh.wsl_path(key + '.pub'))
        if code != 0:
            raise SystemExit('the test servers did not start: ' + out)
        hk = ssh.wsl('bash', '-c', 'cat ~/.cache/tn-live-servers/host_key.pub')[1].split()
        ssh.write(known, '[127.0.0.1]:2222 %s %s\n' % (hk[0], hk[1]))
        host = {'name': 'tn-live', 'host': '127.0.0.1', 'port': 2222, 'user': ssh.wsl('whoami')[1].strip(), 'identityFile': key,
                'options': ['UserKnownHostsFile=' + known.replace('\\', '/'), 'StrictHostKeyChecking=yes']}
        with Live(tabs=[pane('SSH: tn-live')], settings={'hosts': [host]}, start_wait=6) as t:
            palette(t, 'SSH: Diff PR with Host')
            dialog = window('Diff PR with SSH Host & Upload Changed Files')
            status = lambda: text_of(user32.GetDlgItem(dialog, STATUS))
            fill(dialog, REMOTE_DIR, ssh.wsl_path(remote))
            fill(dialog, LOCAL_DIR, repo)
            choose(dialog, MODE, 1)
            fill(dialog, INPUT, 'base')
            click(dialog, COMPARE)
            t.check(wait_until(lambda: 'Compared 1 PR files: 1 changed' in status(), 20.0), 'compared with the host', status())
            os.rmdir(remote)
            ssh.write(remote, 'a file where the folder was')
            click(dialog, UPLOAD)
            logged(t, r"\[ssh\].*Uploading a pull request's files: \S+", 'the upload, with why', 20.0)
            t.check('before stopping' in status(), 'and the window says so', status())
            print(status())
            close_dialog(dialog)

            os.remove(remote)
            os.mkdir(remote)
            t.run('cd ' + ssh.wsl_path(remote), wait=2.0)
            t.press(ssh.VK_L, [0x11, 0x10], 1.0)
            files = wait_until(lambda: ssh.panel(t.hwnd, 'TermiNousFilesPanel'), 6.0)
            t.check(bool(files), 'the files sidebar opened')
            time.sleep(4.0)
            t.run('cd /', wait=0.2)
            os.rmdir(remote)
            ssh.write(remote, 'a file where the folder was')
            ssh.drop(files, [os.path.join(repo, 'new.txt')])
            logged(t, r'\[ssh\].*Files on tn-live: \S+', 'the files sidebar, with why')
            t.shot('errors_sidebar')
            well_formed(t)
            print(log())
        return t.failures
    finally:
        ssh.wsl('bash', ssh.SERVERS, 'stop')
        keep.kill()
        shutil.rmtree(folder, onerror=lambda f, path, _: (os.chmod(path, 0o200), f(path)))  # git's are read-only


def test_open():
    name = os.path.splitext(os.path.basename(ERROR_LOG))[0]

    def showing():
        out = []
        each = user32.EnumWindows.argtypes[0](lambda h, _: out.append(text_of(h)) or True)
        user32.EnumWindows(each, 0)
        return [n for n in out if name in n]
    if showing():
        print('SKIPPED: %s is open already' % name)
        return 0
    # Without Containers, which logs that Docker isn't running.
    with Live(tabs=[pane('Command Prompt')], settings={'disabledPlugins': ['containers']}) as t:
        palette(t, 'Open Error Log')
        time.sleep(0.5)
        t.shot('errors_none')
        t.check(not os.path.exists(ERROR_LOG) and not wait_until(showing, 2.0), 'with nothing wrong yet, nothing is opened or made')
        with open(ERROR_LOG, 'w', encoding='utf-8', newline='') as f:
            f.write('2026-01-01T00:00:00Z [Termi-nous] pid 1: made up by live_errors_test.py\r\n')
        palette(t, 'Open Error Log')
        got = wait_until(showing, 15.0)
        t.check(bool(got), 'with a log, it is opened', repr(got))
        print(got)
    return t.failures


def test_crash():
    if 'asan' in os.environ.get('TN_LIVE_EXE', ''):
        print('skipped: AddressSanitizer reports a crash itself and ends the program first')
        return 0
    kernel32.SetErrorMode(0x0002)  # SEM_NOGPFAULTERRORBOX, which Termi-nous inherits: no box from Windows
    with Live() as t:
        kernel32.OpenProcess.restype = kernel32.CreateRemoteThread.restype = ctypes.c_void_p
        process = kernel32.OpenProcess(0x1F0FFF, False, t.proc.pid)
        thread = kernel32.CreateRemoteThread(ctypes.c_void_p(process), None, ctypes.c_size_t(0), ctypes.c_void_p(0x10),
                                             None, 0, None)
        t.check(bool(thread), 'a thread with no code was started in it')
        for handle in (thread, process):
            kernel32.CloseHandle(ctypes.c_void_p(handle))
        logged(t, r'Termi-nous ended unexpectedly: access violation \(0xC0000005\) at \S+\+0x[0-9A-F]+', 'the crash')
        well_formed(t)
    return t.failures


def main():
    tests = {'locked': test_locked, 'plugins': test_plugins, 'sessions': test_sessions, 'crash': test_crash,
             'dialog': test_dialog, 'helped': test_helped, 'ftp': test_ftp, 'compare': test_compare, 'tftp': test_tftp,
             'saving': test_saving, 'nohelp': test_nohelp, 'throwing': test_throwing, 'webview': test_webview,
             'webcrash': test_webcrash,
             'ssh': test_ssh, 'upload': test_upload, 'open': test_open}
    failures = 0
    for name in sys.argv[1:] or [n for n in tests if n != 'open']:
        print('--- ' + name, flush=True)
        if os.path.exists(ERROR_LOG):
            os.remove(ERROR_LOG)
        failures += tests[name]()
    print('errors: %d failed' % failures)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
