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
#
# Only messages are posted. settings.json and workspace.json are put back by the harness.
#
#   python tests\live_errors_test.py [locked|plugins|sessions|crash]...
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
from live_dialogs import wait_until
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


def test_plugins():
    folder = tempfile.mkdtemp(prefix='tn-live-errors-')
    build = os.path.dirname(os.path.abspath(DEFAULT_EXE))
    try:
        for name in os.listdir(build):
            if name == 'Termi-nous.exe' or name.startswith(('conpty', 'OpenConsole', 'clang_rt')):
                shutil.copy(os.path.join(build, name), folder)
        shutil.copytree(os.path.join(build, 'plugins'), os.path.join(folder, 'plugins'),
                        ignore=shutil.ignore_patterns('*.pdb', '*.lib', '*.exp', '*.ilk'))
        shutil.copy(os.path.join(build, 'test_plugins', 'probe.dll'), os.path.join(folder, 'plugins'))
        with open(os.path.join(folder, 'plugins', 'broken.dll'), 'w') as f:
            f.write('not a program')
        os.environ['TN_PROBE_FAULT'] = 'throw-load'
        with Live(exe=os.path.join(folder, 'Termi-nous.exe'), settings={'triggers': [{'pattern': '(unclosed'}]}) as t:
            logged(t, r"Loading the broken plugin: Windows couldn't load broken\.dll: \S+", 'the broken plugin file, with why')
            logged(t, r'The probe plugin had an unexpected error, starting: probe broke', 'the plugin that throws')
            logged(t, r'trigger pattern "\(unclosed" isn\'t a valid regular expression', 'the bad trigger')
            t.check(t.proc.poll() is None and user32.IsWindow(t.hwnd), 'Termi-nous goes on')
            t.shot('errors_plugins')
            well_formed(t)
        return t.failures
    finally:
        os.environ.pop('TN_PROBE_FAULT', None)
        shutil.rmtree(folder, ignore_errors=True)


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
    tests = {'locked': test_locked, 'plugins': test_plugins, 'sessions': test_sessions, 'crash': test_crash}
    failures = 0
    for name in sys.argv[1:] or tests:
        print('--- ' + name, flush=True)
        if os.path.exists(ERROR_LOG):
            os.remove(ERROR_LOG)
        failures += tests[name]()
    print('errors: %d failed' % failures)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
