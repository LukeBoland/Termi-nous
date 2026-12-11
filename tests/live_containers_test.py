# Live test of the Containers tab's start and stop rows, in the running program (see live_harness.py), with Docker
# Desktop installed and stopped beforehand (it is left stopped again):
#
#   - with Docker stopped, the tab's menu has "Start Docker", and choosing it starts Docker Desktop;
#   - a throwaway container (alpine, sleeping) shows "Stop <name>", and choosing it stops the container;
#   - stopped, it shows "Start <name>", and choosing it starts it again;
#   - "Stop Docker" stops Docker Desktop (with the question about running containers answered Yes).
#
# The container steps only run when the throwaway container is the only one Docker has, so that a row chosen by its
# number can't be one of the user's. Rows are chosen by typing their number into the menu (messages posted to the tab
# bar); the effects are checked with the docker CLI.
#
#   python tests\live_containers_test.py            (the whole test)
#   python tests\live_containers_test.py probe      (just a screenshot of the tab bar and the Containers menu)
import ctypes
import random
import subprocess
import sys
import time
from ctypes import wintypes

from live_harness import Live, pane, user32

WM_HOTKEY, WM_CHAR, WM_KEYDOWN, BM_CLICK = 0x0312, 0x0102, 0x0100, 0x00F5
VK_ESCAPE, IDYES = 0x1B, 6
EnumProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
NAME = 'tnlive-%06x' % random.randrange(1 << 24)


def docker(*args, timeout=60):
    r = subprocess.run(['docker'] + list(args), capture_output=True, text=True, timeout=timeout)
    return r.returncode, r.stdout.strip()


def engine_up():
    return docker('info', '--format', '{{.ServerVersion}}', timeout=20)[0] == 0


def state(name):
    rc, out = docker('inspect', '-f', '{{.State.Status}}', name)
    return out if rc == 0 else None


def wait_until(condition, seconds):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(1.0)
    return condition()


def question_box(pid):
    found = []

    def each(h, _):
        cls, title = ctypes.create_unicode_buffer(64), ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(h, cls, 64)
        user32.GetWindowTextW(h, title, 64)
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(h, ctypes.byref(owner))
        if cls.value == '#32770' and title.value == 'Termi-nous' and owner.value == pid and user32.IsWindowVisible(h):
            found.append(h)
        return True

    user32.EnumWindows(EnumProc(each), 0)
    return found[0] if found else None


SECTION_KEY = int(sys.argv[2]) if len(sys.argv) > 2 else 10  # the Containers tab's F key (F9 is Cloud & VMs)


def open_menu(t):
    user32.PostMessageW(t.hwnd, WM_HOTKEY, 99 + SECTION_KEY, 0)
    time.sleep(1.5)


def choose(t, number):
    user32.PostMessageW(t.bar(), WM_CHAR, ord(str(number)), 0)
    time.sleep(1.5)


probe = len(sys.argv) > 1 and sys.argv[1] == 'probe'
if not probe and engine_up():
    raise SystemExit('Docker is running: the test starts from Docker stopped (and leaves it stopped), so it stops here.')

failures = 1
with Live(tabs=[pane('Command Prompt')], start_wait=6) as t:
    open_menu(t)
    t.shot('containers-menu-stopped', whole_monitor=True)
    if probe:
        user32.PostMessageW(t.bar(), WM_KEYDOWN, VK_ESCAPE, 0)
        raise SystemExit(0)

    # --- Start Docker: the first row while it isn't running ---
    choose(t, 1)
    up = wait_until(engine_up, 240)
    t.check(bool(up), '"Start Docker" starts Docker Desktop')
    if not up:
        raise SystemExit(1)
    time.sleep(3)

    # --- A throwaway container: Stop, then Start ---
    rc, _ = docker('run', '-d', '--name', NAME, 'alpine', 'sleep', '900', timeout=180)
    others = [n for n in docker('ps', '-a', '--format', '{{.Names}}')[1].splitlines() if n and n != NAME]
    if rc != 0:
        t.check(False, 'the throwaway container started', 'docker run failed')
    elif others:
        print('skip   container rows: Docker has other containers (%s), so rows chosen by number might be theirs'
              % ', '.join(others))
    else:
        # Rows: "+ New <name>" (its shell), "Stop <name>", "Stop Docker", "Look again".
        open_menu(t)
        t.shot('containers-menu-running', whole_monitor=True)
        choose(t, 2)
        stopped = wait_until(lambda: state(NAME) == 'exited', 30)
        t.check(bool(stopped), '"Stop <container>" stops it', state(NAME))
        # Rows now: "Start <name>", "Stop Docker", "Look again".
        open_menu(t)
        time.sleep(2.0)  # it looks again on opening; the rows follow
        user32.PostMessageW(t.bar(), WM_KEYDOWN, VK_ESCAPE, 0)
        time.sleep(1.0)
        open_menu(t)
        t.shot('containers-menu-exited', whole_monitor=True)
        choose(t, 1)
        started = wait_until(lambda: state(NAME) == 'running', 30)
        t.check(bool(started), '"Start <container>" starts it again', state(NAME))
    docker('rm', '-f', NAME)

    # --- Stop Docker: the row before "Look again" ---
    time.sleep(2.0)
    open_menu(t)
    user32.PostMessageW(t.bar(), WM_KEYDOWN, VK_ESCAPE, 0)
    time.sleep(2.5)  # looked again, without the container
    open_menu(t)
    t.shot('containers-menu-before-stop', whole_monitor=True)
    running = [n for n in docker('ps', '--format', '{{.Names}}')[1].splitlines() if n]
    all_names = [n for n in docker('ps', '-a', '--format', '{{.Names}}')[1].splitlines() if n]
    # Rows: a "+ New" for each running container, one start/stop row for each container, then "Stop Docker".
    row = len(running) + len(all_names) + 1
    if row > 9:
        print('skip   Stop Docker: its row is past 9')
    else:
        choose(t, row)
        box = wait_until(lambda: question_box(t.proc.pid), 5) if running else None
        if box:
            user32.PostMessageW(user32.GetDlgItem(box, IDYES), BM_CLICK, 0, 0)
        down = wait_until(lambda: not engine_up(), 240)
        t.check(bool(down), '"Stop Docker" stops Docker Desktop')
    t.shot('containers-after', whole_monitor=True)
    failures = t.failures
if engine_up():
    docker('desktop', 'stop', timeout=240)  # as it was before the test
print('Docker left stopped: %s' % (not engine_up()))
raise SystemExit(1 if failures else 0)
