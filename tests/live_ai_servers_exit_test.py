# Live test that Termi-nous stops AI servers cleanly when their session closes or it exits (see live_harness.py), with a stand-in,
# fake_ai_server.exe as llama-server.exe, run from Command Prompt:
#
#   close      closed with two servers running, which take 2 and 4 seconds to stop: both get Ctrl+C and stop by
#              themselves, Termi-nous exits after the slower one, and the tabs are saved;
#   last_tab   the same when closing the last tab is what exits;
#   sign_out   the same when Windows says it is signing out;
#   never      a server that doesn't stop is ended after 20 seconds, and the error log says so;
#   tab        closing one tab of two: it goes at once, and its server gets Ctrl+C and stops by itself;
#   pane       the same for a split pane;
#   popout     the same for a popped-out window;
#   tab_exit   exiting just after closing a tab waits for that tab's server, which gets Ctrl+C only once;
#   tab_never  a server in a closed tab that doesn't stop is ended after 20 seconds, with Termi-nous still usable;
#   none       with no server, it exits at once;
#   real       llama.cpp's own server, with the first model found (skipped without one; a big model takes minutes to
#              load), stops by itself with exit code 0.
#
#   python tests\live_ai_servers_exit_test.py [part...]
import ctypes
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

from live_harness import DEFAULT_EXE, ERROR_LOG, HERE, VK_CONTROL, VK_MENU, VK_OEM_PLUS, VK_SHIFT, WM_CLOSE, Live, kernel32, pane, user32
from live_local_models_test import health, llama_profiles, wait_until
from live_cursor_focus_test import windows_of
from live_update_test import palette

WORK = os.path.join(tempfile.gettempdir(), 'tn_live_ai_servers')
SERVER = os.path.join(WORK, 'llama-server.exe')
LOG = os.path.join(WORK, 'server.log')
WM_ENDSESSION = 0x0016
START = 15 if 'asan' in DEFAULT_EXE else 5  # that build is still loading at 5 s


def read(path):
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            return f.read()
    except OSError:
        return ''


def running():
    out = subprocess.run(['tasklist', '/fi', 'imagename eq llama-server.exe', '/fo', 'csv', '/nh'], capture_output=True, text=True).stdout
    return out.count('llama-server.exe')


def exited(t, seconds):
    """How long Termi-nous took to exit, or None."""
    start = time.time()
    try:
        t.proc.wait(seconds)
    except subprocess.TimeoutExpired:
        return None
    return time.time() - start


def start_servers(t, takes):
    """One in each tab, the last tab last."""
    for i, ms in enumerate(takes):
        if i:
            t.press(0x09, [VK_CONTROL], 1.0)  # Ctrl+Tab: the next session
        t.send_text('"%s" %s\r' % (SERVER, ms))
        time.sleep(1.5)
    ok = read(LOG).count('started') == len(takes)
    t.check(ok, '%d stand-in server(s) started' % len(takes), read(LOG))
    return ok


def part(name, takes, leave, least, most, clean):
    print('--- %s' % name, flush=True)
    for old in (LOG, ERROR_LOG):
        if os.path.exists(old):
            os.remove(old)
    before = running()
    with Live(tabs=[pane('Command Prompt') for _ in takes or [0]], start_wait=START, settings={'restoreSession': True}) as t:
        if not start_servers(t, takes):
            return t.failures
        leave(t)
        took = exited(t, most + 5)
        t.check(took is not None and least <= took <= most, 'Termi-nous exited after %s s (%s to %s expected)' %
                ('%.1f' % took if took is not None else 'more than %d' % (most + 5), least, most))
        log = read(LOG)
        t.check(log.count('Ctrl+C') == len(takes) and log.count('stopped cleanly') == clean,
                '%d got Ctrl+C and %d stopped by themselves' % (len(takes), clean), log)
        t.check(running() == before, 'none is left running')
        errors = read(ERROR_LOG)
        t.check(('20 seconds after Ctrl+C' in errors) == (clean < len(takes)), 'the error log says so only of one that had to be ended', errors[-400:])
        if name == 'close':
            saved = json.loads(read(t.workspace_path))
            t.check(len(saved.get('tabs', [])) == len(takes), 'the open tabs were saved', str(len(saved.get('tabs', []))))
        return t.failures


def close(t):
    user32.PostMessageW(t.hwnd, WM_CLOSE, 0, 0)


def sign_out(t):
    # As Windows does; it would then end the program, which here is closed.
    start = time.time()
    user32.SendMessageW(t.hwnd, WM_ENDSESSION, 1, 0)
    took = time.time() - start
    t.check(took >= 1.9 and read(LOG).count('stopped cleanly') == 1, 'signing out waited for it (%.1f s)' % took, read(LOG))
    close(t)


def one_closed(name, close_it, stops=True, exit_now=False):
    """Command Prompt in two sessions, a server in one, and that one closed."""
    print('--- %s' % name, flush=True)
    for old in (LOG, ERROR_LOG):
        if os.path.exists(old):
            os.remove(old)
    before = running()
    tabs = [pane('Command Prompt')] * (1 if name == 'pane' else 2)
    with Live(tabs=tabs, start_wait=START, settings={'restoreSession': True}) as t:
        if name == 'pane':
            t.press(VK_OEM_PLUS, [VK_MENU, VK_SHIFT], 2.0)  # split right: the new pane is the active one
        if not start_servers(t, ['3000' if stops else 'never']):
            return t.failures
        closed = time.time()
        close_it(t)
        if exit_now:
            time.sleep(0.5)
            close(t)
            took = exited(t, 10)
            t.check(took is not None and 1.5 <= took <= 6, 'exiting just after waited for it (%s s)' % took)
        else:
            t.check(wait_until(lambda: 'Ctrl+C' in read(LOG), 3.0, 0.05), 'its server got Ctrl+C')
            answered = time.time()
            t._wait_answering(t.hwnd, 5)
            t.check(time.time() - answered < 1.0 and running() == before + 1, 'meanwhile Termi-nous answers, and the server is still stopping')
            t.shot('ai-servers-%s-stopping' % name)
            t.check(wait_until(lambda: running() == before, 25.0, 0.2), 'the server ended %.1f s after closing' % (time.time() - closed))
            time.sleep(0.5)
            t.shot('ai-servers-%s-stopped' % name)
            t.check(t.proc.poll() is None, 'Termi-nous is still open')
            took = time.time() - closed
            t.check(took < 8 if stops else took >= 20, 'in the time expected')
            close(t)
            took = exited(t, 10)
            t.check(took is not None and took < 3, 'and then exits at once')
        log = read(LOG)
        t.check(log.count('Ctrl+C') == 1 and log.count('stopped cleanly') == int(stops), 'one Ctrl+C, and it %s' %
                ('stopped by itself' if stops else 'had to be ended'), log)
        t.check(running() == before, 'none is left running')
        errors = read(ERROR_LOG)
        t.check(('20 seconds after Ctrl+C' in errors) != stops, 'the error log says so only if it had to be ended', errors[-400:])
        saved = json.loads(read(t.workspace_path))
        t.check(len(saved.get('tabs', [])) == 1, 'the closed session was gone when the tabs were saved', str(len(saved.get('tabs', []))))
        return t.failures


def close_pane(t):
    t.press(0x57, [VK_CONTROL, VK_SHIFT], 0)


def close_popout(t):
    palette(t, 'Detach')
    found = wait_until(lambda: windows_of(t.proc.pid, 'TermiNousDetachedWindowClass', True), 8.0)
    if t.check(bool(found), 'it popped out into its own window'):
        user32.PostMessageW(found[0], WM_CLOSE, 0, 0)


def real():
    print('--- real', flush=True)
    profiles = llama_profiles()
    if not profiles or running():
        print('skip   real: no llama.cpp server and model, or one is running already')
        return 0
    with Live(tabs=[pane(profiles[1])], start_wait=START) as t:
        if not t.check(wait_until(health, 600.0, 1.0), 'llama-server is up with %s' % profiles[2]):
            return t.failures
        row = subprocess.run(['tasklist', '/fi', 'imagename eq llama-server.exe', '/fo', 'csv', '/nh'], capture_output=True, text=True).stdout
        kernel32.OpenProcess.restype = ctypes.c_void_p
        server = ctypes.c_void_p(kernel32.OpenProcess(0x101000, False, int(row.split('","')[1])))  # to wait, and ask how it ended
        close(t)
        took = exited(t, 25)
        code = ctypes.c_ulong(259)
        ended = kernel32.WaitForSingleObject(server, 0) == 0
        kernel32.GetExitCodeProcess(server, ctypes.byref(code))
        kernel32.CloseHandle(server)
        t.check(took is not None and took < 20, 'Termi-nous exited after %s s' % ('%.1f' % took if took is not None else 'more than 25'))
        t.check(ended and code.value == 0, 'llama-server had ended by itself, with exit code 0', '%s, code %d' % (ended, code.value))
        t.check('20 seconds after Ctrl+C' not in read(ERROR_LOG), 'and nothing was logged about it')
        return t.failures


PARTS = {
    'close': lambda: part('close', ['2000', '4000'], close, 3.5, 8, 2),
    'last_tab': lambda: part('last_tab', ['2000'], lambda t: t.press(0x57, [VK_CONTROL, VK_SHIFT], 0), 1.5, 6, 1),
    'sign_out': lambda: part('sign_out', ['2000'], sign_out, 0, 4, 1),
    'never': lambda: part('never', ['never'], close, 19, 24, 0),
    'tab': lambda: one_closed('tab', close_pane),
    'pane': lambda: one_closed('pane', close_pane),
    'popout': lambda: one_closed('popout', close_popout),
    'tab_exit': lambda: one_closed('tab_exit', close_pane, exit_now=True),
    'tab_never': lambda: one_closed('tab_never', close_pane, stops=False),
    'none': lambda: part('none', [], close, 0, 4, 0),
    'real': real,
}


def main():
    build = os.path.join(HERE, '..', 'out', 'build', 'windows-x64-release')  # the ASan one needs a DLL beside it
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK)
    shutil.copyfile(os.path.join(build, 'fake_ai_server.exe'), SERVER)
    os.environ['TN_FAKE_SERVER_LOG'] = LOG
    failures = 0
    try:
        for name in sys.argv[1:] or PARTS:
            failures += PARTS[name]()
    finally:
        shutil.rmtree(WORK, ignore_errors=True)
    print('AI servers on exit: %d failed' % failures)
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
