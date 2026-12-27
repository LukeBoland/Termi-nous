# Live test that a window shown in a pane is left alone while nothing changes (see live_harness.py): a web console with
# the host's clock over it, and the Network Map. Before the fix each was placed again about 40 times a second, over the
# clock, which was then raised over it again: both flickered.
#
#   python tests\live_embedded_still_test.py
#
# Only messages are posted. live_popped_out_remote_test.py counts the same for Remote Desktop and VNC.
import ctypes
import functools
import http.server
import subprocess
import sys
import tempfile
import threading
import time
from ctypes import wintypes

from live_dialogs import children, class_of, wait_until
from live_harness import DEFAULT_EXE, Live, pane, user32

CLOCK = 'TermiNousHostClock'
HOOK = ctypes.WINFUNCTYPE(None, wintypes.HANDLE, wintypes.DWORD, wintypes.HWND, wintypes.LONG, wintypes.LONG, wintypes.DWORD,
                          wintypes.DWORD)
user32.SetWinEventHook.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.HMODULE, HOOK, wintypes.DWORD, wintypes.DWORD,
                                   wintypes.DWORD]
user32.SetWinEventHook.restype = wintypes.HANDLE
user32.UnhookWinEvent.argtypes = [wintypes.HANDLE]
user32.GetWindow.argtypes = [wintypes.HWND, wintypes.UINT]
user32.GetWindow.restype = wintypes.HWND


def moves(t, window, seconds=4.0):
    """How often `window` was placed, and the order of the panel's child windows changed, in that time."""
    placed, ordered = [], []

    def event(_hook, what, hwnd, obj, _child, _thread, _time):
        if what == 0x800B and hwnd == window and obj == 0:  # EVENT_OBJECT_LOCATIONCHANGE
            placed.append(1)
        elif what == 0x8004 and hwnd == t.hwnd:  # EVENT_OBJECT_REORDER
            ordered.append(1)

    callback = HOOK(event)
    hook = user32.SetWinEventHook(0x8004, 0x800B, None, callback, t.proc.pid, 0, 0)
    assert hook
    msg, end = wintypes.MSG(), time.time() + seconds
    while time.time() < end:
        while user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):
            user32.DispatchMessageW(ctypes.byref(msg))
        time.sleep(0.01)
    user32.UnhookWinEvent(hook)
    return len(placed), len(ordered)


def check_still(t, window, what):
    placed, ordered = moves(t, window)
    # A few, for something that did change meanwhile, such as the mouse coming near the clock.
    t.check(placed <= 3 and ordered <= 6, what + ' is left where it is', 'placed %d times, reordered %d, in 4 s' % (placed, ordered))


def check_clock_above(t, window, what):
    """The clock is in front of `window`, though it may be hidden for the mouse."""
    above, w = [], user32.GetWindow(window, 3)  # GW_HWNDPREV
    while w:
        above.append(class_of(w))
        w = user32.GetWindow(w, 3)
    t.check(CLOCK in above, 'the clock is above ' + what, repr(above))


def main():
    folder = tempfile.TemporaryDirectory(prefix='tn-still-')
    with open(folder.name + '/index.html', 'w', encoding='utf-8') as f:
        f.write('<!doctype html><title>Still</title><body style="background:#246;color:#fff"><h1>Nothing moves here</h1></body>')

    class Quiet(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *args):
            pass

    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Quiet, directory=folder.name))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    page = {'name': 'Still page', 'url': 'http://127.0.0.1:%d/' % server.server_address[1], 'timezone': 'Asia/Tokyo'}
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'webConsoles': [page], 'networkMap': {}, 'disabledPlugins': []}) as t:
            for name, cls in (('Still page', 'TermiNousWebConsoleView'), ('Network Map', 'TermiNousNetworkMap')):
                def shown():
                    return next((h for h in children(t.hwnd) if class_of(h) == cls and user32.IsWindowVisible(h)), None)

                subprocess.run([DEFAULT_EXE, '--profile', name], timeout=15, check=False)
                window = wait_until(shown, 20.0, 0.5)
                if not t.check(bool(window), name + ' opens in its pane'):
                    continue
                time.sleep(4.0)
                t.give_back_foreground()
                check_still(t, window, name)
                if name == 'Still page':
                    check_clock_above(t, window, 'it')
                t.shot('still-' + cls)
            return t.failures
    finally:
        server.shutdown()
        server.server_close()
        folder.cleanup()


if __name__ == '__main__':
    sys.exit(1 if main() else 0)
