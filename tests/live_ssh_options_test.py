# Live test of an SSH host's extra options (-o), in the running program (see live_harness.py), against the test sshd
# in WSL's Ubuntu (wsl_test_servers.sh, which accepts TN_LIVE_* variables):
#   - dialog:  SSH Hosts and Tunnels > Add, a host with ProxyCommand among its SSH options refused with a message saying
#              why, then saved with allowed ones (a pasted "-o" before one dropped), and listed in settings.json
#   - session: the saved host opened: the server gets SetEnv's variable, ssh.exe has each option as one -o word, and
#              UserKnownHostsFile (a throwaway file, so ~/.ssh/known_hosts is left alone) with
#              StrictHostKeyChecking=yes lets it in without asking
#   - refused: a host written into settings.json by hand with ProxyCommand (as a shared host file could bring) is
#              skipped: no ssh is started with it
# Each part runs Termi-nous in a process of its own; a throwaway key and the servers are taken away afterwards.
#
#   python tests\live_ssh_options_test.py
import ctypes
import json
import os
import subprocess
import sys
import time

from live_harness import DEFAULT_EXE, VK_CONTROL, VK_RETURN, VK_SHIFT, Live, hosts_of, pane, user32

T = os.path.join(os.environ['TEMP'], 'tn-live')
os.makedirs(T, exist_ok=True)
KEY = os.path.join(T, 'options-key')
KNOWN = os.path.join(T, 'options-known-hosts')
SAVED = os.path.join(T, 'options-saved-host.json')
MARKER = os.path.join(T, 'options-marker')
NAME = 'Options (live test)'
VK_P = 0x50


def wsl_path(path):
    path = os.path.abspath(path).replace('\\', '/')
    return '/mnt/' + path[0].lower() + path[2:]


SERVERS = wsl_path(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'wsl_test_servers.sh'))


def wsl(*command):
    r = subprocess.run(['wsl.exe', '-d', 'Ubuntu', '-e'] + list(command), capture_output=True, text=True, timeout=60)
    return r.returncode, r.stdout


def ssh_command_lines():
    """The command lines of the ssh.exe processes running now."""
    r = subprocess.run(['powershell.exe', '-NoProfile', '-Command',
                        "Get-CimInstance Win32_Process -Filter \"Name='ssh.exe'\" | ForEach-Object { $_.CommandLine }"],
                       capture_output=True, text=True, timeout=60)
    return [l.strip() for l in r.stdout.splitlines() if l.strip()]


def options():
    known = KNOWN.replace('\\', '/')
    return ['SetEnv=TN_LIVE_OPT=hello42', 'UserKnownHostsFile=' + known, 'StrictHostKeyChecking=yes',
            'MACs=hmac-sha2-256-etm@openssh.com']


# --- dialog ---------------------------------------------------------------------------------------------------------
ID_NAME, ID_HOST, ID_PORT, ID_USER, ID_KEY, ID_OPTIONS = 140, 141, 142, 144, 146, 155
WM_SETTEXT = 0x000C


def set_text(dialog, ctrl_id, text):
    buffer = ctypes.create_unicode_buffer(text)  # WM_SETTEXT's text is copied across to Termi-nous by Windows
    user32.SendMessageW(user32.GetDlgItem(dialog, ctrl_id), WM_SETTEXT, 0, ctypes.addressof(buffer))


def part_dialog(user):
    from live_dialogs import click_button, dialogs_of, dismiss_box, message_boxes, shot_window, wait_until
    with Live(tabs=[pane('Command Prompt')], start_wait=6, settings={'hosts': []}) as t:
        t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.45)
        t.send_text('SSH Hosts and Tunnels')
        time.sleep(0.35)
        t.press(VK_RETURN, wait=1.5)
        window = wait_until(lambda: next((d for d in dialogs_of(t.proc.pid) if 'Add...' in d[2]), None), 6)
        t.check(bool(window), 'the SSH Hosts and Tunnels window opened', repr(dialogs_of(t.proc.pid)))
        if not window:
            return t.failures
        hosts_window = window[0]
        click_button(hosts_window, 'Add...')
        add = wait_until(lambda: next((d[0] for d in dialogs_of(t.proc.pid) if d[1] == 'Add Host'), None), 6)
        t.check(bool(add), 'the Add Host dialog opened')
        if not add:
            return t.failures
        set_text(add, ID_NAME, NAME)
        set_text(add, ID_HOST, '127.0.0.1')
        set_text(add, ID_PORT, '2222')
        set_text(add, ID_USER, user)
        set_text(add, ID_KEY, KEY)
        set_text(add, ID_OPTIONS, ' '.join(options()) + ' ProxyCommand=C:/Windows/System32/whoami.exe')
        time.sleep(0.6)  # past the window's fade-in
        shot_window('ssh-options-dialog', add)
        click_button(add, 'OK')
        box = wait_until(lambda: message_boxes(t.proc.pid), 5)
        t.check(bool(box) and 'ProxyCommand' in box[0][1] and 'runs a program' in box[0][1],
                'a host with ProxyCommand among its options is refused, saying why', repr(box))
        if box:
            dismiss_box(box[0][0])
        t.check(user32.IsWindow(add), 'the dialog stays open to correct it')
        # Allowed ones, with a pasted "-o" before the first, as ssh's command line has it.
        set_text(add, ID_OPTIONS, '-o ' + ' '.join(options()))
        click_button(add, 'OK')
        t.check(bool(wait_until(lambda: not user32.IsWindow(add), 5)), 'saved with allowed options')
        time.sleep(0.5)
        click_button(hosts_window, 'OK') or click_button(hosts_window, 'Close')
        wait_until(lambda: not user32.IsWindow(hosts_window), 5)
        time.sleep(1.0)
        settings = json.load(open(os.path.join(os.environ['APPDATA'], 'Termi-nous', 'settings.json'), encoding='utf-8'))
        saved = [h for h in hosts_of(settings, 'ssh') if h.get('name') == NAME]
        t.check(len(saved) == 1 and saved[0].get('options') == options(),
                'settings.json lists it with its options, one per item, without the "-o"', repr(saved))
        if saved:
            json.dump(saved[0], open(SAVED, 'w', encoding='utf-8'))
        return t.failures


# --- session --------------------------------------------------------------------------------------------------------
def part_session():
    host = json.load(open(SAVED, encoding='utf-8'))
    if os.path.exists(MARKER):
        os.remove(MARKER)
    with Live(tabs=[pane('SSH: ' + NAME)], exe=DEFAULT_EXE, start_wait=8, settings={'hosts': [host]}) as t:
        lines = [l for l in ssh_command_lines() if '2222' in l]
        print('       ssh: %r' % lines)
        t.check(len(lines) == 1 and all((' -o ' + o + ' ') in lines[0] or lines[0].endswith(' -o ' + o)
                                        for o in options()),
                'ssh.exe was started with each option as one -o word', repr(lines))
        t.run('echo "$TN_LIVE_OPT|$SSH_CONNECTION" > %s' % wsl_path(MARKER), wait=2.0)
        got = open(MARKER).read().strip() if os.path.exists(MARKER) else None
        t.check(got is not None and got.startswith('hello42|127.0.0.1 '),
                'logged in without a question (UserKnownHostsFile), and SetEnv reached the server', repr(got))
        t.shot('ssh-options-session')
        t.run('exit', wait=1.5)
        return t.failures


# --- refused --------------------------------------------------------------------------------------------------------
def part_refused(user):
    evil = {'name': 'Refused (live test)', 'host': '127.0.0.1', 'port': 2222, 'user': user, 'identityFile': KEY,
            'options': ['ProxyCommand=C:/Windows/System32/whoami.exe', 'UserKnownHostsFile=' + KNOWN.replace('\\', '/')]}
    with Live(tabs=[pane('Command Prompt')], start_wait=6, settings={'hosts': [evil]}) as t:
        subprocess.run([os.path.abspath(DEFAULT_EXE), '--profile', 'SSH: ' + evil['name']], timeout=15, check=False)
        seen = []
        for _ in range(10):
            seen += [l for l in ssh_command_lines() if 'ProxyCommand' in l or '2222' in l]
            time.sleep(0.4)
        t.check(not seen, 'no ssh was started for a host with ProxyCommand in settings.json', repr(seen))
        t.check(t.proc.poll() is None, 'Termi-nous still running')
        t.shot('ssh-options-refused')
        return t.failures


def main():
    for p in (KEY, KEY + '.pub', KNOWN, SAVED):
        if os.path.exists(p):
            os.remove(p)
    subprocess.run(['ssh-keygen.exe', '-q', '-t', 'ed25519', '-N', '', '-f', KEY], check=True)
    # Keeps WSL up between parts; its output not ours, so a pipe reading this test isn't held open by it.
    keep = subprocess.Popen(['wsl.exe', '-d', 'Ubuntu', '--', 'sleep', '900'], stdin=subprocess.DEVNULL,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    failures = 0
    try:
        rc, out = wsl('bash', SERVERS, 'start', wsl_path(KEY + '.pub'))
        if rc != 0:
            raise SystemExit('the test servers did not start: ' + out)
        hk = wsl('bash', '-c', 'cat ~/.cache/tn-live-servers/host_key.pub')[1].split()
        with open(KNOWN, 'w', encoding='ascii') as f:
            f.write('[127.0.0.1]:2222 %s %s\n' % (hk[0], hk[1]))
        user = wsl('whoami')[1].strip()
        here = os.path.abspath(__file__)
        for part in (['dialog', user], ['session'], ['refused', user]):
            print('== ' + part[0], flush=True)
            code = subprocess.call([sys.executable, here] + part)
            failures += code != 0
            if part[0] == 'dialog' and not os.path.exists(SAVED):
                print('skip   session: the dialog part saved no host')
                break
    finally:
        wsl('bash', SERVERS, 'stop')
        keep.kill()
        for p in (KEY, KEY + '.pub', KNOWN, SAVED, MARKER):
            if os.path.exists(p):
                os.remove(p)
    print('parts failed: %d' % failures)
    return failures


if __name__ == '__main__':
    if sys.argv[1:2] == ['dialog']:
        raise SystemExit(1 if part_dialog(sys.argv[2]) else 0)
    if sys.argv[1:2] == ['session']:
        raise SystemExit(1 if part_session() else 0)
    if sys.argv[1:2] == ['refused']:
        raise SystemExit(1 if part_refused(sys.argv[2]) else 0)
    raise SystemExit(1 if main() else 0)
