# Live test of the Containers tab with Podman, in the running program (see live_harness.py). Podman runs in Docker as
# a service on 127.0.0.1:8888, and the test copy of Termi-nous uses the Windows podman.exe remote client against it
# (through CONTAINER_HOST), with two throwaway containers in it: tnpod-run (running) and tnpod-idle (created, never
# started).
#
#   docker run -d --name tnlive-podman --privileged -p 127.0.0.1:8888:8888 quay.io/podman/stable sh -c \
#       'rm -rf /run/containers/storage /run/libpod; exec podman system service --time=0 tcp://0.0.0.0:8888'
#   (the rm: after Docker itself restarts, Podman won't start on the last boot's state)
#   set TN_PODMAN=<folder of podman.exe>   (default: out\tools\podman\podman-6.2.1\usr\bin)
#
# Parts:
#   podman  Docker made to look stopped to the test copy (DOCKER_HOST pointed at a port nothing listens on: Windows
#           resets %ProgramFiles% for each program, so Docker can't be hidden), so that it shows only "Start Docker"
#           and none of the user's containers, and every row chosen by its number is "Start Docker" (never chosen) or
#           one of the throwaway containers: the rows, a shell in tnpod-run,
#           Start and Stop of tnpod-idle, Stop Podman asked about (No, then Yes: there is no Podman machine to stop
#           with a remote client), and the service stopped ("Start Podman", not running) and started again.
#   both    Docker and Podman both seen: only looked at, never chosen (the user's own Docker containers are listed):
#           the menu shown, and the Settings tab's engines read.
#
#   python tests\live_podman_test.py [part ...]
import ctypes
import os
import subprocess
import sys
import time
from ctypes import wintypes

import live_dialogs as dlg
from live_harness import Live, pane, user32

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PODMAN_DIR = os.environ.get('TN_PODMAN') or os.path.join(ROOT, 'out', 'tools', 'podman', 'podman-6.2.1', 'usr', 'bin')
PODMAN = os.path.join(PODMAN_DIR, 'podman.exe')
SERVICE = 'tnlive-podman'
HOST = 'tcp://127.0.0.1:8888'
RUN, IDLE = 'tnpod-run', 'tnpod-idle'

WM_HOTKEY, WM_CHAR, WM_KEYDOWN = 0x0312, 0x0102, 0x0100
VK_ESCAPE = 0x1B
SECTION_KEY = int(os.environ.get('TN_CONTAINERS_KEY', '10'))  # the Containers tab's F key


def podman(*args, timeout=60):
    env = dict(os.environ, CONTAINER_HOST=HOST)
    r = subprocess.run([PODMAN] + list(args), capture_output=True, text=True, timeout=timeout, env=env)
    return r.returncode, r.stdout.strip()


def docker(*args, timeout=120):
    env = {k: v for k, v in os.environ.items() if k.upper() != 'DOCKER_HOST'}  # that one is for the test copy only
    r = subprocess.run(['docker'] + list(args), capture_output=True, text=True, timeout=timeout, env=env)
    return r.returncode, r.stdout.strip()


def state(name):
    rc, out = podman('inspect', '-f', '{{.State.Status}}', name)
    return out if rc == 0 else None


def service_up():
    return podman('ps', '-q', timeout=15)[0] == 0


def ps_rows():
    """[(name, running)] in the order `podman ps -a` gives, which is the order of the menu's rows."""
    rc, out = podman('ps', '-a', '--no-trunc', '--format', '{{.Names}}\t{{.State}}')
    rows = []
    for line in out.splitlines():
        name, st = line.split('\t')
        rows.append((name.split(',')[0], st.lower() in ('running', 'restarting')))
    return rows


def wait_until(condition, seconds, step=1.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(step)
    return condition()


def open_menu(t):
    user32.PostMessageW(t.hwnd, WM_HOTKEY, 99 + SECTION_KEY, 0)
    time.sleep(1.5)


def close_menu(t):
    user32.PostMessageW(t.bar(), WM_KEYDOWN, VK_ESCAPE, 0)
    time.sleep(0.5)


def choose(t, number):
    assert 1 <= number <= 9
    user32.PostMessageW(t.bar(), WM_CHAR, ord(str(number)), 0)
    time.sleep(1.5)


def palette(t, words):
    t.press(0x50, [0x11, 0x10], 0.6)  # Ctrl+Shift+P
    t.send_text(words)
    time.sleep(0.5)
    t.press(0x0D, wait=1.0)


def menu_rows(open_sessions=()):
    """The Containers menu's rows with Docker looking stopped: a shell for each running Podman container, Start
    Docker, a Start or Stop row for each Podman container, Stop Podman, then Look again. Before them all, a row for
    each session open in the tab (`open_sessions`, in tab order)."""
    rows = ps_rows()
    shells = [('shell', n) for n, up in rows if up]
    acts = [('stop' if up else 'start', n) for n, up in rows]
    return [('session', n) for n in open_sessions] + shells + [('startEngine', 'Docker')] + acts + [('stopEngine', 'Podman'), ('refresh', '')]


def row_of(kind, name='', open_sessions=()):
    rows = menu_rows(open_sessions)
    for i, r in enumerate(rows):
        if r == (kind, name):
            return i + 1
    raise RuntimeError('no row %s %s in %r' % (kind, name, rows))


def settings_rows(t, shot=None):
    """The Containers settings page's rows, {name: value}; {} if it couldn't be read."""
    dialog = dlg.open_settings(t)
    if not dialog:
        return {}
    try:
        if not dlg.show_page(dialog, 'Containers'):
            return {}
        time.sleep(1.0)
        lv = dlg.visible_child(dialog, 222)
        rows = dlg.listview_rows(lv, t.proc.pid) if lv else []
        if shot:
            dlg.shot_window(shot, dialog)
        print('  settings rows=%r' % rows)
        return dict((r[0], r[1]) for r in rows if len(r) >= 2)
    finally:
        dlg.close_dialog(dialog)


def podman_only_env():
    """The test copy's environment: podman.exe and CONTAINER_HOST, and a Docker that doesn't answer."""
    os.environ['PATH'] = PODMAN_DIR + os.pathsep + os.environ.get('PATH', '')
    os.environ['CONTAINER_HOST'] = HOST
    os.environ['DOCKER_HOST'] = 'tcp://127.0.0.1:1'


def part_podman():
    saved = dict(os.environ)
    try:
        # Restarted: after the service itself has been restarted, Podman can still think the old one runs.
        for _ in range(3):
            podman('stop', '-t', '0', RUN)
            podman('start', RUN)
            if wait_until(lambda: podman('exec', RUN, 'true')[0] == 0, 20):
                break
        podman('stop', '-t', '0', IDLE)
        podman_only_env()
        with Live(tabs=[pane('Command Prompt')], start_wait=6) as t:
            # Rows are chosen by number: only if Docker isn't answering, so that none can be the user's containers.
            engines = settings_rows(t)
            ok = (engines.get('Engine: Docker') == 'Installed (not running)' and
                  engines.get('Engine: Podman', '').startswith('Running'))
            t.check(ok, 'Docker looks stopped and Podman runs (no rows can be the user\'s containers)', repr(engines))
            if not ok:
                return t.failures
            open_menu(t)
            t.shot('podman-menu', whole_monitor=True)
            print('  rows expected: %r' % menu_rows())
            close_menu(t)

            # --- A shell in tnpod-run: its "+ New" row ---
            open_menu(t)
            choose(t, row_of('shell', RUN))
            time.sleep(4)
            t.run('echo tn-was-here > /tmp/tn-mark; cat /etc/alpine-release', wait=2.0)
            t.shot('podman-shell')
            rc, out = podman('exec', RUN, 'cat', '/tmp/tn-mark')
            t.check(rc == 0 and out == 'tn-was-here', 'the "+ New" row opened a shell inside tnpod-run',
                    'rc=%s out=%r' % (rc, out))

            # --- Start tnpod-idle ---
            open_menu(t)
            choose(t, row_of('start', IDLE, [RUN]))
            t.check(wait_until(lambda: state(IDLE) == 'running', 60) is True, '"Start tnpod-idle" started it',
                    'state=%r' % state(IDLE))
            time.sleep(3)  # the plugin looks again once it is done

            # --- Stop tnpod-idle ---
            open_menu(t)
            t.shot('podman-menu-both-running', whole_monitor=True)
            print('  rows expected: %r' % menu_rows([RUN]))
            choose(t, row_of('stop', IDLE, [RUN]))
            t.check(wait_until(lambda: state(IDLE) == 'exited', 60) is True, '"Stop tnpod-idle" stopped it',
                    'state=%r' % state(IDLE))
            time.sleep(3)

            # --- Stop Podman: asked first (1 running container), No leaves it ---
            open_menu(t)
            choose(t, row_of('stopEngine', 'Podman', [RUN]))
            box = wait_until(lambda: dlg.message_boxes(t.proc.pid), 6, 0.3)  # [(hwnd, text)]
            text = box[0][1] if box else ''
            print('  question=%r' % text)
            t.check(bool(box), 'Stop Podman asks first')
            t.check('1 running container stops too' in text, 'the question says one running container stops', text)
            if box:
                dlg.click_button(box[0][0], 'No')
                time.sleep(2)
            t.check(state(RUN) == 'running', 'No left tnpod-run running')

            # --- Stop Podman, Yes: a remote client has no machine to stop ---
            open_menu(t)
            choose(t, row_of('stopEngine', 'Podman', [RUN]))
            box = wait_until(lambda: dlg.message_boxes(t.proc.pid), 6, 0.3)
            t.check(bool(box), 'asked again')
            if box:
                dlg.click_button(box[0][0], 'Yes')
            time.sleep(6)
            t.shot('podman-stop-engine', whole_monitor=True)
            t.check(state(RUN) == 'running' and service_up(), 'the service and tnpod-run are still running')
            t.check(user32.IsWindow(t.hwnd), 'Termi-nous is still running')

            # --- The service stopped: "Start Podman" (not running) ---
            t.check(docker('stop', '-t', '2', SERVICE)[0] == 0, 'the Podman service was stopped')
            # (Not a menu row: until the plugin has looked again, the rows are the ones from before.)
            palette(t, 'Look for Running Containers')
            time.sleep(20)  # podman.exe gives up on the address it can't reach
            open_menu(t)
            t.shot('podman-menu-down', whole_monitor=True)
            close_menu(t)
            t.check(user32.IsWindow(t.hwnd), 'Termi-nous is still running with the service down')

            # --- Back up: the rows come back ---
            docker('start', SERVICE)
            t.check(bool(wait_until(service_up, 60)), 'the Podman service started again')
            podman('start', RUN)
            palette(t, 'Look for Running Containers')
            time.sleep(4)
            open_menu(t)
            t.shot('podman-menu-back', whole_monitor=True)
            close_menu(t)
            return t.failures
    finally:
        os.environ.clear()
        os.environ.update(saved)
        if not service_up():
            docker('start', SERVICE)
            wait_until(service_up, 60)


def part_both():
    saved = dict(os.environ)
    try:
        os.environ['PATH'] = PODMAN_DIR + os.pathsep + os.environ.get('PATH', '')
        os.environ['CONTAINER_HOST'] = HOST
        with Live(tabs=[pane('Command Prompt')], start_wait=8) as t:
            open_menu(t)
            t.shot('podman-docker-menu', whole_monitor=True)
            close_menu(t)
            d = settings_rows(t, 'podman-docker-settings')
            t.check(bool(d), 'the Containers settings page was read')
            n_docker = len(docker('ps', '-a', '-q')[1].split())
            n_podman = len(ps_rows())
            t.check(d.get('Detected engines') == '2', 'both engines detected', repr(d))
            t.check(d.get('Engine: Docker') == 'Running (%d container(s))' % n_docker, 'Docker\'s containers counted',
                    repr(d.get('Engine: Docker')))
            t.check(d.get('Engine: Podman') == 'Running (%d container(s))' % n_podman, 'Podman\'s containers counted',
                    repr(d.get('Engine: Podman')))
            return t.failures
    finally:
        os.environ.clear()
        os.environ.update(saved)


PARTS = {'podman': part_podman, 'both': part_both}


def main():
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    if not os.path.isfile(PODMAN) or not service_up() or state(RUN) is None or state(IDLE) is None:
        print('Needs %s, the Podman service on %s, and containers %s and %s in it' % (PODMAN, HOST, RUN, IDLE))
        return 2
    failures = 0
    for name in sys.argv[1:] or list(PARTS):
        print('== ' + name, flush=True)
        try:
            failures += PARTS[name]()
        except Exception as e:  # the part stopped partway
            print('ERROR in %s: %r' % (name, e))
            failures += 1
    print('TOTAL FAILURES: %d' % failures)
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
