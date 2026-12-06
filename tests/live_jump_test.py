# Live test of an SSH host with "Jump via" (ssh -J) and agent forwarding, in the running program (see live_harness.py),
# against the test sshd in WSL's Ubuntu (wsl_test_servers.sh): the tab goes through 127.0.0.1:2222 to localhost:2222,
# and the server's log shows two logins, the jump's and the host's.
#
# The jump step uses ssh's default key files and ~/.ssh/known_hosts (ssh applies -i and -o to the destination only),
# so for the test a throwaway key is put at ~/.ssh/id_ed25519 (only if there is none) and the server's host key in
# known_hosts; both are taken away afterwards, as are the servers.
#
#   python tests\live_jump_test.py
import os
import shutil
import subprocess
import time

from live_harness import DEFAULT_EXE, Live, pane

T = os.path.join(os.environ['TEMP'], 'tn-live')
os.makedirs(T, exist_ok=True)


def wsl_path(path):
    path = os.path.abspath(path).replace('\\', '/')
    return '/mnt/' + path[0].lower() + path[2:]


SERVERS = wsl_path(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'wsl_test_servers.sh'))
KEY = os.path.join(T, 'jump-key')
SSH_DIR = os.path.join(os.environ['USERPROFILE'], '.ssh')
DEFAULT_KEY = os.path.join(SSH_DIR, 'id_ed25519')
KNOWN = os.path.join(SSH_DIR, 'known_hosts')


def wsl(*command):
    r = subprocess.run(['wsl.exe', '-d', 'Ubuntu', '-e'] + list(command), capture_output=True, text=True, timeout=60)
    return r.returncode, r.stdout


if os.path.exists(DEFAULT_KEY) or os.path.exists(DEFAULT_KEY + '.pub'):
    raise SystemExit('~/.ssh/id_ed25519 exists: the test would have to replace it, so it stops here.')
for p in (KEY, KEY + '.pub'):
    if os.path.exists(p):
        os.remove(p)
subprocess.run(['ssh-keygen.exe', '-q', '-t', 'ed25519', '-N', '', '-f', KEY], check=True)
known_before = open(KNOWN, 'rb').read() if os.path.exists(KNOWN) else None
keep = subprocess.Popen(['wsl.exe', '-d', 'Ubuntu', '--', 'sleep', '900'])
failures = 1
try:
    rc, out = wsl('bash', SERVERS, 'start', wsl_path(KEY + '.pub'))
    if rc != 0:
        raise SystemExit('the test servers did not start: ' + out)
    hk = wsl('bash', '-c', 'cat ~/.cache/tn-live-servers/host_key.pub')[1].split()
    with open(KNOWN, 'ab') as f:
        f.write(('\n[127.0.0.1]:2222 %s %s\n[localhost]:2222 %s %s\n' % (hk[0], hk[1], hk[0], hk[1])).encode())
    shutil.copyfile(KEY, DEFAULT_KEY)
    shutil.copyfile(KEY + '.pub', DEFAULT_KEY + '.pub')
    user = wsl('whoami')[1].strip()
    host = {'name': 'Jumped (live test)', 'host': 'localhost', 'port': 2222, 'user': user, 'identityFile': KEY,
            'jumpHost': '%s@127.0.0.1:2222' % user, 'forwardAgent': True}
    marker = os.path.join(T, 'jump-marker')
    if os.path.exists(marker):
        os.remove(marker)
    with Live(tabs=[pane('SSH: ' + host['name'])], exe=DEFAULT_EXE, start_wait=8, settings={'hosts': [host]}) as t:
        t.run('echo "$SSH_CONNECTION|$(hostname)" > %s' % wsl_path(marker), wait=2.0)
        got = open(marker).read().strip() if os.path.exists(marker) else None
        t.check(got is not None and got.startswith('127.0.0.1 '), 'the tab logged in through the jump host', repr(got))
        logins = wsl('bash', '-c', 'grep -c "Accepted publickey" ~/.cache/tn-live-servers/sshd.log')[1].strip()
        t.check(logins == '2', 'two logins: the jump host, then the host', 'logins %s' % logins)
        t.shot('jump-tab')
        t.run('exit', wait=1.5)
        failures = t.failures
finally:
    for p in (DEFAULT_KEY, DEFAULT_KEY + '.pub'):
        if os.path.exists(p):
            os.remove(p)
    if known_before is not None:
        open(KNOWN, 'wb').write(known_before)
    wsl('bash', SERVERS, 'stop')
    keep.kill()
print('put back: %s' % (not os.path.exists(DEFAULT_KEY) and
                        (known_before is None or open(KNOWN, 'rb').read() == known_before)))
raise SystemExit(1 if failures else 0)
