# Live test of what a Windows program in the terminal is told, and of files dropped onto it (see live_harness.py). The
# program is this file run with --child in Command Prompt: it asks for what it is given and writes the bytes it reads
# to a file.
#
#   - Kitty keyboard: with flag 1, Shift+Enter and Ctrl+I as escape codes; with flag 8, a plain letter too;
#   - synchronized output: an update that never ends is held back, then shown after about a second;
#   - focus reports (mode 1004) in a detached window: in as it comes to the front, out as it leaves it. This takes the
#     focus for a second or two, once the PC has been idle for 3 s (skipped if it isn't within a minute);
#   - files dropped (WM_DROPFILES, as Explorer's drop arrives): in Command Prompt, two with spaces, one with a path of
#     over 260 characters; in the same detached window; and in WSL, translated to /mnt/c, one with a $ in its name, there
#     and in a detached window; and names with a $ and quotes, straight and curly, in PowerShell and Git Bash.
#
#   python tests\live_programs_drops_test.py
import ctypes
import functools
import os
import shutil
import struct
import subprocess
import sys
import time
from ctypes import wintypes

OUT = os.path.join(os.environ['TEMP'], 'tn-live', 'programs')
KEYS = os.path.join(OUT, 'keys.bin')


def child(what):
    """Reads the console raw, with VT input, into KEYS until 'q' is read."""
    k = ctypes.WinDLL('kernel32')
    k.GetStdHandle.restype = wintypes.HANDLE
    k.GetConsoleMode.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
    k.SetConsoleMode.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    k.ReadFile.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
    stdin, stdout = k.GetStdHandle(-10), k.GetStdHandle(-11)
    old_in, old_out = wintypes.DWORD(), wintypes.DWORD()
    k.GetConsoleMode(stdin, ctypes.byref(old_in))
    k.GetConsoleMode(stdout, ctypes.byref(old_out))
    k.SetConsoleMode(stdin, 0x0200)  # ENABLE_VIRTUAL_TERMINAL_INPUT, no line, echo or Ctrl+C handling
    k.SetConsoleMode(stdout, 0x0001 | 0x0004)
    start = {'kitty1': '\x1b[>1u', 'kitty8': '\x1b[>8u', 'focus': '\x1b[?1004h',
             'sync': '\x1b[2J\x1b[H\x1b[?2026h' + ('\x1b[48;2;200;0;0m' + ' ' * 60 + '\x1b[0m\r\n') * 6}[what]
    sys.stdout.write(start)
    sys.stdout.flush()
    open(KEYS, 'wb').close()
    buf, n = ctypes.create_string_buffer(256), wintypes.DWORD()
    while k.ReadFile(stdin, buf, 256, ctypes.byref(n), None):
        data = buf.raw[:n.value]
        with open(KEYS, 'ab') as f:
            f.write(data)
        if data.endswith((b'q', b'\x1b[113u')):
            break
    sys.stdout.write({'focus': '\x1b[?1004l', 'sync': '\x1b[?2026l'}.get(what, '\x1b[<u'))
    sys.stdout.flush()
    k.SetConsoleMode(stdin, old_in)
    k.SetConsoleMode(stdout, old_out)


def main():
    from live_detach_test import find_detached_windows, run_palette
    from live_dialogs import wait_until
    from live_harness import (to_front, LASTINPUTINFO, VK_CONTROL, VK_RETURN, VK_SHIFT, WM_CHAR, WM_KEYDOWN, WM_KEYUP, Live,
                              kernel32, pane, user32)

    def idle_seconds():
        info = LASTINPUTINFO(ctypes.sizeof(LASTINPUTINFO), 0)
        user32.GetLastInputInfo(ctypes.byref(info))
        return (kernel32.GetTickCount() - info.dwTime) / 1000.0

    def drop(hwnd, paths):
        """WM_DROPFILES with a list of paths: Windows copies the block to the window's process."""
        data = struct.pack('<IiiII', 20, 5, 5, 0, 1) + ('\0'.join(paths) + '\0\0').encode('utf-16le')
        handle = kernel32.GlobalAlloc(0x0042, len(data))  # GMEM_MOVEABLE | GMEM_ZEROINIT
        ctypes.memmove(kernel32.GlobalLock(handle), data, len(data))
        kernel32.GlobalUnlock(handle)
        user32.PostMessageW(hwnd, 0x0233, handle, 0)
        time.sleep(0.8)

    def read(path, seconds=6.0):
        return (wait_until(lambda: os.path.exists(path) and open(path, 'rb').read(), seconds) or b'')

    def post_text(window, text):
        for ch in text.rstrip('\r'):
            user32.PostMessageW(window, WM_CHAR, ord(ch), 1)
            time.sleep(0.005)
        if text.endswith('\r'):
            user32.PostMessageW(window, WM_KEYDOWN, VK_RETURN, 0x001C0001)
            user32.PostMessageW(window, WM_KEYUP, VK_RETURN, 0xC01C0001)
            time.sleep(0.8)

    def dropped(hwnd, paths, name, type_text):
        out = os.path.join(OUT, name)
        type_text('echo ')
        drop(hwnd, paths)
        type_text(' > "%s"\r' % out)
        return read(out).decode('utf-8', 'replace').strip()

    me = os.path.abspath(__file__)
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    running = subprocess.run(['wsl.exe', '-l', '--running', '-q'], capture_output=True).stdout.decode('utf-16le', 'replace')
    failures = 0
    try:
        with Live(tabs=[pane('Command Prompt', OUT)], start_wait=5, settings={'theme': 'dark'}) as t:

            def begin(what):
                if os.path.exists(KEYS):
                    os.remove(KEYS)
                t.run('"%s" "%s" --child %s' % (sys.executable, me, what), wait=0.5)
                t.check(wait_until(lambda: os.path.exists(KEYS), 10.0), what + ': the program started')
                time.sleep(0.5)

            def pressed(vk, mods, want, what):
                before = os.path.getsize(KEYS)
                t.press(vk, mods, 0.6)
                got = open(KEYS, 'rb').read()[before:]
                t.check(got == want, what, 'read %r, not %r' % (got, want))

            begin('kitty1')
            pressed(VK_RETURN, [VK_SHIFT], b'\x1b[13;2u', 'Kitty flag 1: Shift+Enter')
            pressed(0x49, [VK_CONTROL], b'\x1b[105;5u', 'Kitty flag 1: Ctrl+I, told from Tab')
            pressed(0x42, [], b'b', 'Kitty flag 1: a plain letter as it is')
            pressed(0x51, [], b'q', 'and the program left')
            begin('kitty8')
            pressed(0x42, [], b'\x1b[98u', 'Kitty flag 8: a plain letter as an escape code')
            pressed(0x51, [], b'\x1b[113u', 'and the program left')

            def red():
                w, h, data = t.screenshot()
                return sum(1 for y in range(0, h, 4) for x in range(0, w, 8)
                           if abs(data[(y * w + x) * 4 + 2] - 200) < 25 and data[(y * w + x) * 4 + 1] < 30)
            t.send_text('"%s" "%s" --child sync' % (sys.executable, me))
            if os.path.exists(KEYS):
                os.remove(KEYS)
            t.press(VK_RETURN, wait=0)
            wait_until(lambda: os.path.exists(KEYS), 10.0, step=0.02)
            began, held = time.time(), red()
            shown = wait_until(red, 5.0, step=0.05)
            took = time.time() - began
            t.check(not held and shown and 0.5 < took < 2.5, 'an update that never ends is held, then shown',
                    'held %r, shown %r after %.1f s' % (held, shown, took))
            t.press(0x51, [], 1.0)

            # Dropped files. The names needn't exist: what is typed is checked.
            def typed(text):
                t.send_text(text.rstrip('\r'))
                if text.endswith('\r'):
                    t.press(VK_RETURN, wait=0.8)

            two = [r'C:\Some Folder\one file.txt', r'C:\two.txt']
            got = dropped(t.hwnd, two, 'two.txt', typed)
            t.check(got == '"%s" "%s"' % tuple(two), 'two files dropped: both paths typed, in quotes', repr(got))
            long_path = 'C:\\' + '\\'.join(['folder-%02d-%s' % (i, 'x' * 30) for i in range(8)]) + '\\file.txt'
            got = dropped(t.hwnd, [long_path], 'long.txt', typed)
            t.check(got == '"%s"' % long_path, 'a path of %d characters dropped: typed whole' % len(long_path),
                    '%d characters: ...%s' % (len(got), got[-40:]))

            # In a detached window: focus reports, and a drop.
            run_palette(t, 'Split Pane Right', wait=2.0)
            run_palette(t, 'Detach Active Pane into New Window', wait=1.5)
            windows = wait_until(find_detached_windows, 6.0)
            t.check(bool(windows), 'a detached window opened')
            if windows:
                window = windows[0]

                there = functools.partial(post_text, window)
                got = dropped(window, two, 'detached.txt', there)
                t.check(got == '"%s" "%s"' % tuple(two), 'files dropped on a detached window', repr(got))
                if wait_until(lambda: idle_seconds() > 3, 60.0):
                    if user32.GetForegroundWindow() == window:  # it opened in front: coming to the front must be seen
                        to_front(t.hwnd)
                        time.sleep(0.5)
                    before = user32.GetForegroundWindow()
                    os.remove(KEYS)
                    there('"%s" "%s" --child focus\r' % (sys.executable, me))
                    wait_until(lambda: os.path.exists(KEYS), 10.0)
                    time.sleep(0.5)
                    start = os.path.getsize(KEYS)
                    to_front(window)
                    time.sleep(0.8)
                    in_front = user32.GetForegroundWindow() == window
                    first = open(KEYS, 'rb').read()[start:]
                    if not (before and before != window and to_front(before)):
                        to_front(t.hwnd)
                    time.sleep(0.8)
                    left = user32.GetForegroundWindow() != window
                    both = open(KEYS, 'rb').read()[start:]
                    t.check(in_front and first.endswith(b'\x1b[I'), 'focus reports in a detached window: in',
                            'in front %r, read %r' % (in_front, first))
                    t.check(left and both.endswith(b'\x1b[O'), 'and out', 'left %r, read %r' % (left, both))
                    there('q')
                else:
                    print('SKIPPED focus reports: the PC is in use', flush=True)
        failures += t.failures

        with Live(tabs=[pane('Ubuntu (WSL)')], start_wait=10) as t:
            mnt = '/mnt/c' + OUT[2:].replace('\\', '/')

            def wsl(paths, name):
                t.send_text("printf '%s\\n' ")
                drop(t.hwnd, paths)
                t.run(' > "%s/%s"' % (mnt, name), wait=1.0)
                return read(os.path.join(OUT, name)).decode('utf-8', 'replace').splitlines()

            got = wsl(two, 'wsl.txt')
            t.check(got == ['/mnt/c/Some Folder/one file.txt', '/mnt/c/two.txt'],
                    'WSL: dropped files typed as /mnt/c paths', repr(got))
            got = wsl([r'C:\cost $HOME.txt'], 'wsl-dollar.txt')
            t.check(got == ['/mnt/c/cost $HOME.txt'], 'WSL: a $ in a dropped name is kept, not expanded by the shell',
                    repr(got))
            run_palette(t, 'Split Pane Right', wait=4.0)
            run_palette(t, 'Detach Active Pane into New Window', wait=1.5)
            windows = wait_until(find_detached_windows, 6.0)
            t.check(bool(windows), 'WSL: a detached window opened')
            if windows:
                got = dropped(windows[0], [r'C:\cost $HOME.txt'], 'wsl-detached.txt',
                              lambda text: post_text(windows[0], text.replace(OUT + '\\', mnt + '/')))
                t.check(got == '/mnt/c/cost $HOME.txt', 'and in a detached window', repr(got))
        failures += t.failures

        names = ['C:\\cost $HOME.txt', "C:\\it's $HOME.txt", 'C:\\it\u2019s $HOME.txt']
        with Live(tabs=[pane('Windows PowerShell')], start_wait=6) as t:
            for i, name in enumerate(names):
                out = os.path.join(OUT, 'ps%d.txt' % i)
                t.send_text("Set-Content -Encoding UTF8 -LiteralPath '%s' -Value " % out)
                drop(t.hwnd, [name])
                t.run('', wait=1.0)
                got = read(out).decode('utf-8-sig', 'replace').strip()
                t.check(got == name, 'PowerShell: %s dropped is typed as it is' % ascii(name), ascii(got))
        failures += t.failures
        with Live(tabs=[pane('Git Bash')], start_wait=6) as t:
            for i, name in enumerate(names):
                t.send_text("printf '%s\\n' ")
                drop(t.hwnd, [name])
                t.run(' > "/c%s/bash%d.txt"' % (OUT[2:].replace('\\', '/'), i), wait=1.0)
                got = read(os.path.join(OUT, 'bash%d.txt' % i)).decode('utf-8', 'replace').strip()
                t.check(got == '/c/' + name[3:], 'Git Bash: %s dropped is typed as a /c path' % ascii(name), ascii(got))
        return failures + t.failures
    finally:
        time.sleep(0.5)
        shutil.rmtree(OUT, ignore_errors=True)
        if 'Ubuntu' not in running.split():
            subprocess.run(['wsl.exe', '-t', 'Ubuntu'], capture_output=True)


if __name__ == '__main__':
    if sys.argv[1:2] == ['--child']:
        child(sys.argv[2])
    else:
        raise SystemExit(1 if main() else 0)
