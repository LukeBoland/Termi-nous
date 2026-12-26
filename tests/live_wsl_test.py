# Live test with WSL's Ubuntu, in the running program, on one monitor (see live_harness.py for how it is driven):
#
#   apt    apt installing C++ tools (gdb, clang, ninja-build) and the test's sshd (openssh-server) in a
#          tab running as root (WSL's `-u root`, from a test profile, so no password is typed), zoomed in and out while
#          apt's progress bar shows. Ubuntu's own ssh service is disabled and stopped after (installing turns it on).
#   menu   the "Windows" rows of the WSL, SSH, Serial and RDP menus open WSL Settings, Optional Features, Device
#          Manager and Remote Desktop's settings (each closed again).
#   install  with the WSL profiles hidden, the WSL menu offers to install WSL. The row is only looked at (in the
#          screenshot), never chosen: that would run wsl --install.
#   tools  vim (editing, a resize while it shows, quitting), the C++ tools building and running a program, and
#          Termi-nous's SSH and Telnet tabs connecting to servers in Ubuntu: sshd on 127.0.0.1:2222 taking a
#          throwaway key and a small telnet server on 127.0.0.1:2323 (wsl_test_servers.sh), run for the test and stopped.
#
# Results are checked through files the commands write, read back with wsl.exe, and screenshots in %TEMP%\tn-live\wsl-*.
# settings.json, workspace.json and ~/.ssh/known_hosts are put back afterwards.
#
#   python tests\live_wsl_test.py [apt] [menu] [tools]     (all three if none are named)
import argparse
import ctypes
import os
import re
import subprocess
import sys
import time
from ctypes import wintypes

from live_harness import (CTRL, CTRL_ALT, DEFAULT_EXE, HERE, VK_0, VK_DOWN, VK_ESCAPE, VK_F1, VK_OEM_MINUS,
                          VK_OEM_PLUS, VK_RETURN, VK_TAB, WM_CLOSE, Live, pane, user32)

parser = argparse.ArgumentParser()
parser.add_argument('phases', nargs='*', default=['apt', 'menu', 'tools'], choices=['apt', 'menu', 'install', 'tools'])
parser.add_argument('--exe', default=DEFAULT_EXE)
parser.add_argument('--distro', default='Ubuntu')
parser.add_argument('--monitor', default=r'\\.\DISPLAY1')
args = parser.parse_args()

OUT = os.path.join(os.environ['TEMP'], 'tn-live')
os.makedirs(OUT, exist_ok=True)
PROFILE = args.distro + ' (WSL)'
ROOT_PROFILE = {'name': args.distro + ' as root (live test)', 'kind': 'wsl', 'tabColor': '#E95420',
                'commandline': 'wsl.exe -d %s -u root --cd ~' % args.distro}
TEST_HOST = 'Ubuntu live test'
KNOWN_HOSTS = os.path.join(os.environ['USERPROFILE'], '.ssh', 'known_hosts')
failures = 0


def wsl_path(path):
    path = os.path.abspath(path).replace('\\', '/')
    return '/mnt/' + path[0].lower() + path[2:]


def wsl(*command, user=None, timeout=60):
    """A command run in the distro from outside Termi-nous, without a shell between; (exit code, output)."""
    cmd = ['wsl.exe', '-d', args.distro] + (['-u', user] if user else []) + ['-e'] + list(command)
    r = subprocess.run(cmd, capture_output=True, timeout=timeout)
    return r.returncode, r.stdout.decode('utf-8', 'replace').replace('\r', '')


def marker(name):
    """A file a command in a tab writes when done, (its Windows path, its path in WSL)."""
    path = os.path.join(OUT, name)
    if os.path.exists(path):
        os.remove(path)
    return path, wsl_path(path)


def wait_for(path, seconds, every=None):
    """Waits for a marker file; every: (interval, function) called meanwhile, as for screenshots."""
    start = last = time.time()
    while time.time() - start < seconds:
        if os.path.exists(path) and os.path.getsize(path) > 0:
            time.sleep(0.2)
            return open(path, encoding='utf-8', errors='replace').read().strip()
        if every and time.time() - last >= every[0]:
            every[1](time.time() - start)
            last = time.time()
        time.sleep(0.5)
    return None


def zoom(t, steps):
    for _ in range(abs(steps)):
        t.press(VK_OEM_PLUS if steps > 0 else VK_OEM_MINUS, CTRL, 0.25)
    time.sleep(1.0)


user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
EnumProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.EnumWindows.argtypes = [EnumProc, wintypes.LPARAM]
dwmapi = ctypes.WinDLL('dwmapi')


def window_title(hwnd):
    buf = ctypes.create_unicode_buffer(256)
    user32.GetWindowTextW(hwnd, buf, 256)
    return buf.value


def windows_titled(pattern):
    """Top-level windows on screen whose title matches, {hwnd: title}. Not cloaked ones: a closed Settings app
    stays, suspended, cloaked."""
    found = {}

    def each(hwnd, _):
        cloaked = ctypes.c_int(0)
        dwmapi.DwmGetWindowAttribute(hwnd, 14, ctypes.byref(cloaked), 4)  # DWMWA_CLOAKED
        if user32.IsWindowVisible(hwnd) and not cloaked.value and re.search(pattern, window_title(hwnd)):
            found[hwnd] = window_title(hwnd)
        return True

    user32.EnumWindows(EnumProc(each), 0)
    return found


def finish(t):
    global failures
    failures += t.failures


# --- apt in a root tab ---------------------------------------------------------------------------------------------
def phase_apt():
    packages = 'gdb clang ninja-build openssh-server'
    with Live(tabs=[pane(ROOT_PROFILE['name'])], exe=args.exe, monitor=args.monitor, start_wait=6,
              settings=lambda s: {'profiles': s.get('profiles', []) + [ROOT_PROFILE]}) as t:
        done, done_wsl = marker('wsl-apt-done')
        t.run('clear', wait=1)
        # dpkg --configure -a first, finishing an install cut short before (apt refuses to start otherwise). Installed
        # already, they are installed again from apt's cache, for its progress bar to show through the resizes.
        rc, out = wsl('dpkg-query', '-W', '-f=${db:Status-Abbrev}\\n', *packages.split())
        again = '--reinstall ' if out.split().count('ii') == len(packages.split()) else ''
        t.run('dpkg --configure -a && apt update && apt install -y %s%s; r=$?; '
              'systemctl disable --now ssh.service ssh.socket; echo $r > "%s"' % (again, packages, done_wsl), wait=1)
        steps = [(3, 'bigger-3'), (-5, 'smaller-2'), (2, 'normal')]
        count = [0]

        def during(elapsed):
            # A screenshot every few seconds while apt works, and the text made bigger or smaller, again and again, so
            # that some of the resizes come while its progress bar shows at the bottom.
            n = int(elapsed)
            t.shot('wsl-apt-%03ds' % n)
            step = steps[count[0] % len(steps)]
            count[0] += 1
            zoom(t, step[0])
            t.shot('wsl-apt-%03ds-%s' % (n, step[1]))

        code = wait_for(done, 1200, (3, during))
        t.shot('wsl-apt-end')
        t.check(code == '0', 'apt installed %s' % packages, 'exit code %s' % code)
    finish(t)
    rc, out = wsl('dpkg-query', '-W', '-f=${Package} ${db:Status-Abbrev}\\n', *packages.split())
    installed = [line.split()[0] for line in out.splitlines() if line.split()[1:2] == ['ii']]
    print('installed: %s' % ' '.join(installed))
    rc, state = wsl('systemctl', 'is-enabled', 'ssh.socket')
    print('ssh.socket: %s' % state.strip())
    return set(packages.split()) <= set(installed)


# --- The Windows settings rows -------------------------------------------------------------------------------------
MENUS = [  # section, F key (from the order below), the title of the window it opens
    ('WSL', 0, r'^(Windows Subsystem for Linux|WSL) Settings$'),
    ('SSH', 1, r'^Settings$'),
    ('Serial', 2, r'^Device Manager$'),
    ('RDP', 3, r'^Settings$'),
]


def phase_menu():
    order = ['WSL', 'SSH', 'Serial', 'RDP', 'Telnet']

    def settings(s):
        rest = [x for x in s.get('sectionOrder', []) if x not in order]
        return {'sectionOrder': order + rest, 'hiddenSections': [], 'tabSwitchFKeys': True,
                'tabSwitchModifier': 'ctrl+alt'}

    with Live(tabs=[pane(PROFILE)], exe=args.exe, monitor=args.monitor, start_wait=5, settings=settings) as t:
        for section, key, title in MENUS:
            already = windows_titled(title)
            if already:
                # One open before (the user's): its row can't be told to have worked, so it is left alone.
                print('skip   %s: "%s" was open already' % (section, list(already.values())[0]))
                continue
            opened = {}
            for attempt in (1, 2):
                # Posted keys don't let Termi-nous take the foreground as a real hotkey does, and now and then the
                # menu closes again at once; so a second try, said as such.
                if attempt == 2:
                    print('       %s: nothing opened, trying again' % section)
                t.press(VK_F1 + key, CTRL_ALT, 1.0)
                bar = t.bar()
                t.press_many(VK_DOWN, [], 20, 0.5, to=bar)  # the last row: Windows' settings
                t.shot('wsl-menu-%s' % section, whole_monitor=True)
                t.press(VK_RETURN, wait=0, to=bar)
                for _ in range(30):
                    time.sleep(0.5)
                    opened = windows_titled(title)
                    if opened:
                        break
                if opened:
                    break
            time.sleep(2.0)
            t.shot('wsl-menu-%s-opened' % section, whole_monitor=True)
            t.check(bool(opened), '%s menu opened "%s"' % (section, list(opened.values())[0] if opened else title))
            for hwnd in opened:
                if not user32.PostMessageW(hwnd, WM_CLOSE, 0, 0):
                    # Device Manager runs as administrator, out of reach of a program that isn't.
                    print('       could not close "%s" (it runs as administrator?): close it by hand' %
                          window_title(hwnd))
            time.sleep(2.0)
    finish(t)


def phase_install():
    def settings(s):
        hidden = [{'name': n + ' (WSL)', 'hidden': True} for n in distros()]
        return {'sectionOrder': ['WSL'], 'hiddenSections': [], 'tabSwitchFKeys': True, 'tabSwitchModifier': 'ctrl+alt',
                'profiles': hidden}

    with Live(tabs=[pane('Command Prompt')], exe=args.exe, monitor=args.monitor, start_wait=3, settings=settings) as t:
        t.press(VK_F1, CTRL_ALT, 1.0)
        t.shot('wsl-menu-install', whole_monitor=True)
        t.press(VK_ESCAPE, to=t.bar())
        print('look at wsl-menu-install: no distributions, Install WSL..., then the Windows row')
    finish(t)


def distros():
    out = subprocess.run(['wsl.exe', '--list', '--quiet'], capture_output=True, timeout=30).stdout.decode('utf-16-le')
    return [n.strip() for n in out.splitlines() if n.strip()]


# --- vim, the C++ tools, SSH and telnet ----------------------------------------------------------------------------
def phase_tools():
    rc, user = wsl('whoami')
    user = user.strip()
    key = os.path.join(OUT, 'wsl-ssh-key')
    for f in (key, key + '.pub'):
        if os.path.exists(f):
            os.remove(f)
    subprocess.run(['ssh-keygen.exe', '-q', '-t', 'ed25519', '-N', '', '-C', 'termi-nous live test', '-f', key],
                   check=True)
    keep_alive = subprocess.Popen(['wsl.exe', '-d', args.distro, '--', 'sleep', '3600'])  # the servers' VM
    servers = wsl_path(os.path.join(HERE, 'wsl_test_servers.sh'))
    try:
        rc, out = wsl('bash', servers, 'start', wsl_path(key + '.pub'))
        print(out.strip())
        if rc != 0:
            raise SystemExit('the servers did not start')

        def settings(s):
            hosts = [h for h in s.get('hosts', []) if h.get('name') != TEST_HOST]
            telnet = [h for h in s.get('telnetHosts', []) if h.get('name') != TEST_HOST]
            return {'hosts': hosts + [{'name': TEST_HOST, 'host': '127.0.0.1', 'port': 2222, 'user': user,
                                       'identityFile': key}],
                    'telnetHosts': telnet + [{'name': TEST_HOST, 'host': '127.0.0.1', 'port': 2323}]}

        # The test server's host key known beforehand, so that ssh asks nothing (known_hosts is put back afterwards).
        rc, host_key = wsl('bash', '-c', 'cat ~/.cache/tn-live-servers/host_key.pub')  # wsl_test_servers.sh's
        if rc != 0 or not host_key.startswith('ssh-'):
            raise SystemExit("the test server's host key wasn't found")
        known_before = open(KNOWN_HOSTS, 'rb').read() if os.path.exists(KNOWN_HOSTS) else None
        try:
            os.makedirs(os.path.dirname(KNOWN_HOSTS), exist_ok=True)
            with open(KNOWN_HOSTS, 'ab') as f:
                f.write(b'\n[127.0.0.1]:2222 ' + ' '.join(host_key.split()[:2]).encode() + b'\n')
            # One run with the three tabs: a Termi-nous started straight after another closed comes up in front,
            # taking the focus from whatever the user is doing.
            tabs = [pane(PROFILE), pane('SSH: ' + TEST_HOST), pane('Telnet: ' + TEST_HOST)]
            with Live(tabs=tabs, exe=args.exe, monitor=args.monitor, start_wait=6, settings=settings) as t:
                if go_to_tab(t, 'wsl'):
                    tools_wsl_tab(t)
                if go_to_tab(t, 'ssh'):
                    tools_remote_tab(t, 'ssh')
                if go_to_tab(t, 'telnet'):
                    tools_remote_tab(t, 'telnet')
            finish(t)  # after the run, so that an error ending it is counted too
        finally:
            if known_before is None:
                os.remove(KNOWN_HOSTS)
            else:
                with open(KNOWN_HOSTS, 'wb') as f:
                    f.write(known_before)
    finally:
        rc, out = wsl('bash', servers, 'stop')
        print(out.strip())
        keep_alive.kill()
        for f in (key, key + '.pub'):
            if os.path.exists(f):
                os.remove(f)


TAB_COLOURS = {'wsl': 0xE95420, 'ssh': 0xC0392B, 'telnet': 0x0E7490}  # the label in each pane's header


def shown_tab(t):
    """Which of the test's tabs is shown, told by the colour of the label at the left of the pane's header."""
    w, h, data = t.screenshot()
    best, best_distance = None, None
    for x in range(6, 60, 2):
        for y in range(4, 22, 2):
            i = (y * w + x) * 4
            b, g, r = data[i], data[i + 1], data[i + 2]
            for name, c in TAB_COLOURS.items():
                d = abs(r - (c >> 16)) + abs(g - (c >> 8 & 0xFF)) + abs(b - (c & 0xFF))
                if best_distance is None or d < best_distance:
                    best, best_distance = name, d
    return best if best_distance is not None and best_distance < 60 else None


def go_to_tab(t, name):
    """Ctrl+Tab until the tab is shown (the order Termi-nous goes through them in isn't the test's)."""
    for _ in range(len(TAB_COLOURS) + 1):
        if shown_tab(t) == name:
            return True
        t.press(VK_TAB, CTRL, 1.5)
    return t.check(False, '%s tab shown' % name, 'showing %s' % shown_tab(t))


def tools_wsl_tab(t):
    # vim: a long line typed and saved, through bigger and smaller text while it shows.
    t.run('clear; rm -f /tmp/tn-vim.txt; vim /tmp/tn-vim.txt', wait=2)
    line = ' '.join('word%d' % i for i in range(1, 61))
    t.send_text('i' + line)
    t.press(VK_ESCAPE, wait=0.5)
    t.shot('wsl-vim-normal')
    zoom(t, 6)
    t.shot('wsl-vim-bigger-6')
    zoom(t, -9)
    t.shot('wsl-vim-smaller-3')
    t.press(VK_0, CTRL, 1.0)
    t.send_text(':wq')
    t.press(VK_RETURN, wait=1.5)
    t.shot('wsl-vim-after')
    rc, saved = wsl('cat', '/tmp/tn-vim.txt')
    t.check(saved.strip() == line, 'vim saved the line typed', repr(saved[:80]))

    # The C++ tools: a program built with g++ and clang++ and run, gdb and ninja there.
    done, done_wsl = marker('wsl-cpp-done')
    t.run("clear; printf '#include <iostream>\\nint main() { std::cout << \"built\" << std::endl; }\\n' > /tmp/tn.cpp"
          " && g++ -o /tmp/tn-gcc /tmp/tn.cpp && clang++ -o /tmp/tn-clang /tmp/tn.cpp"
          " && echo \"$(/tmp/tn-gcc) $(/tmp/tn-clang) $(gdb --version | head -1 | cut -c1-7) $(ninja --version)\""
          " > \"%s\"" % done_wsl, wait=1)
    result = wait_for(done, 120)
    t.shot('wsl-cpp')
    t.check(bool(result) and result.startswith('built built GNU gdb'), 'g++, clang++, gdb and ninja work',
            repr(result))


def tools_remote_tab(t, kind):
    t.shot('wsl-%s-connected' % kind)
    done, done_wsl = marker('wsl-%s-done' % kind)
    t.run('clear; echo "%s $SSH_CONNECTION $TERM $(tput cols)x$(tput lines)" > "%s"; seq -s " " 1 400' %
          (kind, done_wsl), wait=2)
    result = wait_for(done, 20)
    t.check(bool(result) and result.startswith(kind), '%s session runs commands in Ubuntu' % kind, repr(result))
    print('       %s' % result)
    t.shot('wsl-%s-output' % kind)
    zoom(t, 5)
    t.shot('wsl-%s-bigger-5' % kind)
    # The new size reaches the server (SSH's window-change, telnet's NAWS).
    size, size_wsl = marker('wsl-%s-size' % kind)
    t.run('echo "$(tput cols)x$(tput lines)" > "%s"' % size_wsl, wait=1.5)
    bigger = wait_for(size, 10)
    first = result.split()[-1] if result else ''
    t.check(bool(bigger) and bigger != first, '%s session told of the new size' % kind,
            'before %s, after %s' % (first, bigger))
    t.run('vim -R /etc/services', wait=2)
    zoom(t, -8)
    t.shot('wsl-%s-vim-smaller-3' % kind)
    t.send_text(':q')
    t.press(VK_RETURN, wait=1)
    t.press(VK_0, CTRL, 1.0)
    t.shot('wsl-%s-after-vim' % kind)


ok = True
if 'apt' in args.phases:
    ok = phase_apt() and ok
if 'menu' in args.phases:
    phase_menu()
if 'install' in args.phases:
    phase_install()
if 'tools' in args.phases:
    phase_tools()
print('all phases: %d failed' % failures)
sys.exit(1 if failures or not ok else 0)
