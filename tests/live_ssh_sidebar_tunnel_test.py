# Live test of an SSH host's own options on its tunnels and in the files sidebar, of files dropped on the sidebar, and of
# agent forwarding, in the running program (see live_harness.py), against the test sshd in WSL's Ubuntu
# (wsl_test_servers.sh). The host has a RemoteCommand and RequestTTY, which the terminal needs and the others must
# leave out, and a known_hosts file of the test's own:
#
#   - the session runs the RemoteCommand, once;
#   - a tunnel to the test's telnet server, started with Termi-nous, carries data, and doesn't run it;
#   - the files sidebar lists the terminal's folder, and doesn't run it either; a file and a folder dropped on it
#     (WM_DROPFILES, as Explorer's drop arrives) are uploaded there;
#   - the Output Inspector takes the sidebar's place, and the sidebar comes back when it is closed;
#   - the agent (Windows' ssh-agent service, if it is running), forwarded, offers a throwaway key on the host;
#   - all in the light theme, with screenshots of the sidebar to look at.
#
# The key is taken out of the agent, and the servers and files taken away, afterwards.
#
#   python tests\live_ssh_sidebar_tunnel_test.py
import ctypes
import os
import shutil
import socket
import struct
import subprocess
import time

from live_dialogs import children, class_of, click_button, dialogs_of, shot_window, wait_until
from live_harness import Live, VK_CONTROL, VK_SHIFT, kernel32, pane, user32

T = os.path.join(os.environ['TEMP'], 'tn-live', 'ssh-sidebar')
KEY, KNOWN = os.path.join(T, 'key'), os.path.join(T, 'known')
RAN, REMOTE, LOCAL = os.path.join(T, 'ran.txt'), os.path.join(T, 'remote'), os.path.join(T, 'local')
SSH_ADD = os.path.join(os.environ['SystemRoot'], 'System32', 'OpenSSH', 'ssh-add.exe')
# Windows' own ssh.exe, which uses that agent: Git's, first on a Git Bash PATH, doesn't.
os.environ['PATH'] = os.path.dirname(SSH_ADD) + ';' + os.environ['PATH']
VK_L, VK_I = 0x4C, 0x49
WM_COMMAND, IDCANCEL = 0x0111, 2


def wsl_path(path):
    path = os.path.abspath(path).replace('\\', '/')
    return '/mnt/' + path[0].lower() + path[2:]


SERVERS = wsl_path(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'wsl_test_servers.sh'))


def wsl(*command):
    r = subprocess.run(['wsl.exe', '-d', 'Ubuntu', '-e'] + list(command), capture_output=True, text=True, timeout=60)
    return r.returncode, r.stdout


def write(path, text):
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)


def read(path):
    return open(path, encoding='utf-8', errors='replace').read() if os.path.exists(path) else ''


def panel(main, cls):
    return next((h for h in children(main) if class_of(h) == cls and user32.IsWindowVisible(h)), None)


def drop(hwnd, paths):
    data = struct.pack('<IiiII', 20, 5, 5, 0, 1) + ('\0'.join(paths) + '\0\0').encode('utf-16le')
    handle = kernel32.GlobalAlloc(0x0042, len(data))  # GMEM_MOVEABLE | GMEM_ZEROINIT
    ctypes.memmove(kernel32.GlobalLock(handle), data, len(data))
    kernel32.GlobalUnlock(handle)
    user32.PostMessageW(hwnd, 0x0233, handle, 0)


def main():
    shutil.rmtree(T, ignore_errors=True)
    for folder in (T, REMOTE, LOCAL, os.path.join(LOCAL, 'a folder')):
        os.makedirs(folder)
    write(os.path.join(REMOTE, 'already-there.txt'), 'x')
    write(os.path.join(LOCAL, 'dropped file.txt'), 'dropped')
    write(os.path.join(LOCAL, 'a folder', 'inside.txt'), 'inside')
    # What the host's RemoteCommand runs: a line in ran.txt, then a shell in the test's folder.
    script = os.path.join(T, 'remote.sh')
    write(script, '#!/bin/bash\necho ran >> %s\ncd %s\nexec bash -i\n' % (wsl_path(RAN), wsl_path(REMOTE)))
    subprocess.run(['ssh-keygen.exe', '-q', '-t', 'ed25519', '-N', '', '-C', 'tn-live-agent', '-f', KEY], check=True)
    keep = subprocess.Popen(['wsl.exe', '-d', 'Ubuntu', '--', 'sleep', '600'], stdin=subprocess.DEVNULL,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    in_agent = False
    try:
        rc, out = wsl('bash', SERVERS, 'start', wsl_path(KEY + '.pub'))
        if rc != 0:
            raise SystemExit('the test servers did not start: ' + out)
        hk = wsl('bash', '-c', 'cat ~/.cache/tn-live-servers/host_key.pub')[1].split()
        write(KNOWN, '[127.0.0.1]:2222 %s %s\n' % (hk[0], hk[1]))
        in_agent = subprocess.run([SSH_ADD, KEY], capture_output=True).returncode == 0
        with socket.socket() as s:
            s.bind(('127.0.0.1', 0))
            port = s.getsockname()[1]
        host = {'name': 'Sidebar (live test)', 'host': '127.0.0.1', 'port': 2222, 'user': wsl('whoami')[1].strip(),
                'identityFile': KEY, 'forwardAgent': True,
                'options': ['RemoteCommand=' + wsl_path(script), 'RequestTTY=force',
                            'UserKnownHostsFile=' + KNOWN.replace('\\', '/'), 'StrictHostKeyChecking=yes']}
        tunnel = {'name': 'Live test', 'host': host['name'], 'type': 'local', 'listenPort': port,
                  'targetHost': '127.0.0.1', 'targetPort': 2323, 'autoStart': True}
        with Live(tabs=[pane('SSH: ' + host['name'])], start_wait=8,
                  settings={'hosts': [host], 'tunnels': [tunnel], 'theme': 'light'}) as t:
            t.check(wait_until(lambda: read(RAN), 10.0) == 'ran\n', 'the session ran the host\'s RemoteCommand',
                    repr(read(RAN)))

            def through():
                try:
                    with socket.create_connection(('127.0.0.1', port), 2) as s:
                        s.settimeout(3)
                        return s.recv(200)
                except OSError:
                    return b''
            t.check(wait_until(through, 15.0), 'the tunnel carries data from the server behind it')
            t.check(read(RAN) == 'ran\n', 'and did not run the RemoteCommand', repr(read(RAN)))

            if in_agent:
                listed = os.path.join(T, 'agent.txt')
                t.run('ssh-add -l > %s 2>&1' % wsl_path(listed), wait=2.0)
                t.check('tn-live-agent' in read(listed), 'the agent, forwarded, offers the key on the host',
                        '%d keys listed; %s' % (read(listed).count('SHA256'), ascii(read(listed)[:200])) if 'SHA256' not in read(listed)
                        else '%d keys listed' % read(listed).count('SHA256'))
            else:
                print('SKIPPED agent forwarding: no ssh-agent service', flush=True)

            t.press(VK_L, [VK_CONTROL, VK_SHIFT], 1.0)
            files = wait_until(lambda: panel(t.hwnd, 'TermiNousFilesPanel'), 6.0)
            t.check(bool(files), 'the files sidebar opened')
            if files:
                time.sleep(4.0)
                shot_window('ssh-sidebar-light', files)
                t.check(read(RAN) == 'ran\n', 'and did not run the RemoteCommand', repr(read(RAN)))
                drop(files, [os.path.join(LOCAL, 'dropped file.txt')])
                got = wait_until(lambda: read(os.path.join(REMOTE, 'dropped file.txt')), 10.0)
                t.check(got == 'dropped', 'a file dropped on it is uploaded to the terminal\'s folder', repr(got))
                drop(files, [os.path.join(LOCAL, 'a folder')])
                box = wait_until(lambda: dialogs_of(t.proc.pid), 6.0)
                t.check(bool(box), 'a dropped folder is asked about')
                if box:
                    print('       buttons: %r' % box[0][2], flush=True)
                    shot_window('ssh-sidebar-folder', box[0][0])
                    click_button(box[0][0], 'Yes') or click_button(box[0][0], 'OK') or click_button(box[0][0], 'Upload')
                got = wait_until(lambda: read(os.path.join(REMOTE, 'a folder', 'inside.txt')), 10.0)
                t.check(got == 'inside', 'and uploaded with what is in it', repr(got))
                time.sleep(1.0)
                shot_window('ssh-sidebar-uploaded', files)

                t.give_back_foreground()
                t.press(VK_I, [VK_CONTROL, VK_SHIFT], 2.0)
                inspector = panel(t.hwnd, 'TermiNousInspectorPanel')
                t.check(bool(inspector) and not user32.IsWindowVisible(files), 'the Output Inspector takes its place')
                if inspector:
                    user32.PostMessageW(inspector, WM_COMMAND, IDCANCEL, 0)
                    t.check(wait_until(lambda: user32.IsWindowVisible(files), 4.0), 'closed, the sidebar comes back')
            return_code = t.failures
        return return_code
    finally:
        if in_agent:
            subprocess.run([SSH_ADD, '-d', KEY + '.pub'], capture_output=True)
        wsl('bash', SERVERS, 'stop')
        keep.kill()
        shutil.rmtree(T, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
