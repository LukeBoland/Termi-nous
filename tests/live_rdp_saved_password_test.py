# Live test of Remote Desktop's *Password from* and of RDP sessions closed under load, against xrdp in a Docker
# container (see live_harness.py):
#
#   docker run -d --name tnlive-xrdp --hostname tnlive-xrdp --shm-size 1g -p 127.0.0.1:33890:3389 \
#       scottyhardy/docker-remote-desktop:latest
#
# The container's "ubuntu" user is given a random password for the run, which is saved in Windows Credential Manager
# under a throwaway name (deleted afterwards). Two saved hosts point at the container, with Windows sign-in (NLA) off,
# as xrdp has none:
#
#   - "xrdp saved", passwordFrom cred:<that name>: it signs in by itself, without xrdp's sign-in screen; checked in the
#     container (processes of "ubuntu" start only once signed in);
#   - "xrdp missing", passwordFrom a name nobody saved: it says so and leaves the sign-in to xrdp's screen (no session
#     starts);
#   - closed under load: the saved host opened and its tab closed 10 times, at once (still connecting), after the
#     certificate question, and once signed in; Termi-nous still running and nothing of the sessions left behind.
#
# Windows' Remote Desktop control asks about xrdp's self-signed certificate; the test answers Yes.
#
#   python tests\live_rdp_saved_password_test.py [saved] [missing] [load]     (all three by default)
import ctypes
import os
import secrets
import subprocess
import sys
import time
from ctypes import wintypes

from live_dialogs import click_button, dialogs_of, shot_window, wait_until
from live_harness import DEFAULT_EXE, Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane

CONTAINER = 'tnlive-xrdp'
PORT = 33890
VK_P = 0x50
ORPHAN_ANSWER = os.environ.get('TN_RDP_ORPHAN_ANSWER') or 'No'

advapi32 = ctypes.WinDLL('advapi32', use_last_error=True)


class CREDENTIALW(ctypes.Structure):
    _fields_ = [('Flags', wintypes.DWORD), ('Type', wintypes.DWORD), ('TargetName', wintypes.LPWSTR),
                ('Comment', wintypes.LPWSTR), ('LastWritten', wintypes.FILETIME),
                ('CredentialBlobSize', wintypes.DWORD), ('CredentialBlob', ctypes.c_void_p),
                ('Persist', wintypes.DWORD), ('AttributeCount', wintypes.DWORD), ('Attributes', ctypes.c_void_p),
                ('TargetAlias', wintypes.LPWSTR), ('UserName', wintypes.LPWSTR)]


advapi32.CredWriteW.argtypes = [ctypes.POINTER(CREDENTIALW), wintypes.DWORD]
advapi32.CredDeleteW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD]


def save_credential(target, user, password):
    blob = password.encode('utf-16-le')
    buf = ctypes.create_string_buffer(blob, len(blob))
    cred = CREDENTIALW(Type=1, TargetName=target, CredentialBlobSize=len(blob),
                       CredentialBlob=ctypes.cast(buf, ctypes.c_void_p), Persist=2, UserName=user)  # GENERIC, LOCAL_MACHINE
    ok = advapi32.CredWriteW(ctypes.byref(cred), 0)
    ctypes.memset(buf, 0, len(blob))
    return bool(ok)


def delete_credential(target):
    return bool(advapi32.CredDeleteW(target, 1, 0))


def in_container(command, stdin=None):
    # As bytes: text mode on Windows would turn "\n" into "\r\n", and chpasswd would take the "\r" as part of the
    # password.
    r = subprocess.run(['docker', 'exec', '-i', CONTAINER, 'bash', '-c', command],
                       input=stdin.encode('utf-8') if stdin is not None else None, capture_output=True, timeout=30)
    return r.returncode, r.stdout.decode('utf-8', errors='replace').strip()


def ubuntu_processes():
    """How many processes the container's "ubuntu" user has: none until a session has signed in."""
    rc, out = in_container('pgrep -u ubuntu -c || true')
    return int(out) if out.isdigit() else 0


def end_sessions():
    in_container('pkill -KILL -u ubuntu || true')
    wait_until(lambda: ubuntu_processes() == 0, 10)


def palette(t, action, wait=1.0):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.45)
    t.send_text(action)
    time.sleep(0.35)
    t.press(VK_RETURN, wait=wait)


def open_host(name):
    subprocess.run([os.path.abspath(DEFAULT_EXE), '--profile', name], timeout=15, check=False)


def answer_certificate(t, seconds=15.0):
    """Answers Windows' question about the certificate with Yes; the dialog's title and buttons, or None."""
    def question():
        for box, title, buttons in dialogs_of(t.proc.pid):
            if 'Yes' in buttons and title != 'Termi-nous Settings':
                return box, title, buttons
        return None

    found = wait_until(question, seconds, 0.25)
    if found:
        box, title, buttons = found
        shot_window('rdp-certificate', box)
        click_button(box, 'Yes')
        wait_until(lambda: not ctypes.windll.user32.IsWindow(box), 5)
    return found


def saved_test(t):
    end_sessions()
    open_host('xrdp saved')
    found = answer_certificate(t)
    print('       certificate question: %r' % ((found[1:] if found else None),), flush=True)
    signed_in = wait_until(lambda: ubuntu_processes() > 0, 40, 1.0)
    time.sleep(3.0)
    t.shot('rdp-saved-signed-in', whole_monitor=True)
    t.check(bool(signed_in), 'the saved host signs in with the password from Credential Manager, without xrdp\'s '
            'sign-in screen', '%d ubuntu processes' % ubuntu_processes())
    palette(t, 'Close Active Pane', 2.0)
    t.check(t.proc.poll() is None, 'Termi-nous still running after the pane was closed')


def missing_test(t):
    end_sessions()
    open_host('xrdp missing')
    found = answer_certificate(t)
    print('       certificate question: %r' % ((found[1:] if found else None),), flush=True)
    time.sleep(8.0)
    t.shot('rdp-missing-entry', whole_monitor=True)
    t.check(ubuntu_processes() == 0, 'with the entry missing, no session signs in by itself (xrdp\'s sign-in screen)',
            '%d ubuntu processes' % ubuntu_processes())
    palette(t, 'Close Active Pane', 2.0)
    t.check(t.proc.poll() is None, 'Termi-nous still running after the pane was closed')


def load_test(t):
    end_sessions()
    for i in range(10):
        open_host('xrdp saved')
        stage = i % 3
        if stage >= 1:
            answer_certificate(t, 10)
        if stage == 2:
            wait_until(lambda: ubuntu_processes() > 0, 30, 1.0)
            time.sleep(1.0)
        if i == 0:
            print('       dialogs before the first close: %r' % [(d[1], d[2]) for d in dialogs_of(t.proc.pid)],
                  flush=True)
            t.shot('rdp-load-before-close-1', whole_monitor=True)
        palette(t, 'Close Active Pane', 1.0)
        # A question left from a connection that was closed before it was asked: answered No, and counted.
        time.sleep(1.5)
        left = [d for d in dialogs_of(t.proc.pid) if d[1] != 'Termi-nous Settings']
        for box, title, buttons in left:
            print('       round %d: left open after closing: %r %s' % (i + 1, title, buttons), flush=True)
            # TN_RDP_ORPHAN_ANSWER=Yes answers it Yes instead: the connection it belonged to is gone.
            click_button(box, ORPHAN_ANSWER) or click_button(box, 'Cancel') or click_button(box, 'OK')
        alive = t.proc.poll() is None
        t.check(alive, 'round %d (%s): Termi-nous still running' %
                (i + 1, ('closed while connecting', 'closed after the certificate', 'closed once signed in')[stage]),
                '' if alive else 'it exited with code %d (0x%08X)' % (t.proc.returncode, t.proc.returncode & 0xFFFFFFFF))
        if not alive:
            return
    time.sleep(2.0)
    t.shot('rdp-load-after', whole_monitor=True)
    t.check(not [d for d in dialogs_of(t.proc.pid) if d[1] != 'Termi-nous Settings'],
            'no dialog of a closed session left open')


def load2_test(t):
    """With another RDP session open (at xrdp's sign-in screen), a question left by a closed one can't be told from
    the other's, so it stays up: answered (Yes with TN_RDP_ORPHAN_ANSWER=Yes), and the closed one's control torn down
    only then."""
    end_sessions()
    open_host('xrdp missing')
    answer_certificate(t, 15)
    time.sleep(3.0)
    left_seen = 0
    for i in range(6):
        open_host('xrdp saved')
        palette(t, 'Close Active Pane', 1.0)  # while connecting
        time.sleep(1.5)
        left = [d for d in dialogs_of(t.proc.pid) if d[1] != 'Termi-nous Settings']
        left_seen += len(left)
        for box, title, buttons in left:
            click_button(box, ORPHAN_ANSWER) or click_button(box, 'Cancel') or click_button(box, 'OK')
        time.sleep(1.5)  # the closed control torn down once the question has gone
        alive = t.proc.poll() is None
        t.check(alive, 'round %d, another session open: Termi-nous still running' % (i + 1),
                '' if alive else 'it exited with code %d (0x%08X)' % (t.proc.returncode, t.proc.returncode & 0xFFFFFFFF))
        if not alive:
            return
    print('       questions left up by closed sessions and answered %s: %d' % (ORPHAN_ANSWER, left_seen), flush=True)
    t.shot('rdp-load2-after', whole_monitor=True)
    palette(t, 'Close Active Pane', 2.0)  # the other session
    t.check(t.proc.poll() is None, 'the other session closed too, Termi-nous still running')


parts = sys.argv[1:] or ['saved', 'missing', 'load', 'load2']
rc, _ = in_container('true')
if rc != 0:
    raise SystemExit('The %s container isn\'t running (see the top of this file).' % CONTAINER)
password = secrets.token_urlsafe(18)
in_container('chpasswd', stdin='ubuntu:%s\n' % password)
target = 'TermiNousLiveRdp-' + secrets.token_hex(4)
if not save_credential(target, 'ubuntu', password):
    raise SystemExit('Could not save the test credential (%d).' % ctypes.get_last_error())
password = None
hosts = [{'name': 'xrdp saved', 'host': '127.0.0.1', 'port': PORT, 'user': 'ubuntu', 'nla': False,
          'passwordFrom': 'cred:' + target},
         {'name': 'xrdp missing', 'host': '127.0.0.1', 'port': PORT, 'user': 'ubuntu', 'nla': False,
          'passwordFrom': 'cred:TermiNousLiveRdpMissing-' + secrets.token_hex(4)}]
failures = 1
try:
    with Live(tabs=[pane('Command Prompt')], start_wait=6, settings={'rdpHosts': hosts}) as t:
        for part, test in (('saved', saved_test), ('missing', missing_test), ('load', load_test), ('load2', load2_test)):
            if part in parts:
                test(t)
        failures = t.failures
finally:
    print('       test credential deleted: %s' % delete_credential(target), flush=True)
    end_sessions()
raise SystemExit(1 if failures else 0)
