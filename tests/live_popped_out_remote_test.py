# Live test of VNC and Remote Desktop windows popped out of their pane and closed there (see live_harness.py), against
# two throw-away Docker containers that delete themselves when stopped:
#
#   docker run -d --rm --name tn-popout-vnc -p 127.0.0.1:35901:5900 alpine:latest sh -c 'apk add --no-cache tigervnc
#       xeyes; Xvnc :0 -SecurityTypes None -geometry 1024x768 & sleep 20; DISPLAY=:0 xeyes & wait'
#   docker run -d --rm --name tn-popout-rdp --shm-size 1g -p 127.0.0.1:33891:3389 \
#       scottyhardy/docker-remote-desktop:latest
#   docker stop tn-popout-vnc tn-popout-rdp       (afterwards)
#
# For each: in its pane, the screen is left where it is, under the host's clock; popped out and closed, the connection
# ends at the server, the window goes, Termi-nous goes on with the tab still there, and the host can be opened again. With "rdp", nobody signs in: it stays at xrdp's own sign-in screen. With "signed-in", the
# container's "ubuntu" user gets a random password for the run, saved in Windows Credential Manager under a throw-away
# name (deleted afterwards), and the remote session has to go on after the window closes, and be the same one when the
# host is opened again.
#
#   python tests\live_popped_out_remote_test.py [vnc] [rdp] [signed-in]     (all by default)
import ctypes
import secrets
import subprocess
import sys
import time

from live_dialogs import children, class_of, click_button, dialogs_of, wait_until
from live_harness import CTRL, DEFAULT_EXE, SHIFT, Live, pane, user32
from live_editors_test import CREDENTIAL, advapi32, palette
from live_embedded_still_test import check_clock_above, check_still

HOSTS = {
    'vnc': ('vncHosts', 'TermiNousVncSession', 'tn-popout-vnc', 5900, {'name': 'popout vnc', 'host': '127.0.0.1', 'port': 35901,
                                                                              'timezone': 'Asia/Tokyo'}),
    'rdp': ('rdpHosts', 'TermiNousRdpSession', 'tn-popout-rdp', 3389,
            {'name': 'popout rdp', 'host': '127.0.0.1', 'port': 33891, 'user': 'ubuntu', 'nla': False, 'timezone': 'Asia/Tokyo'}),
}
TARGET = 'TermiNousLivePopout-' + secrets.token_hex(4)
HOSTS['signed-in'] = HOSTS['rdp'][:4] + (dict(HOSTS['rdp'][4], passwordFrom='cred:' + TARGET),)
VK_W = 0x57


def in_container(command, given=None):
    return subprocess.run(['docker', 'exec', '-i', 'tn-popout-rdp', 'sh', '-c', command], input=given, capture_output=True,
                          timeout=30, check=False).stdout.decode().split()


def desktop():
    """The remote session's X server and session, by their process ids: none until somebody has signed in."""
    return in_container('pgrep -u ubuntu "Xorg|xfce4-session"')


def save_password():
    password = secrets.token_urlsafe(18)
    in_container('chpasswd', ('ubuntu:%s\n' % password).encode())
    blob = ctypes.create_string_buffer(password.encode('utf-16-le'), 2 * len(password))
    entry = CREDENTIAL(Type=1, TargetName=TARGET, CredentialBlobSize=2 * len(password), CredentialBlob=ctypes.cast(blob, ctypes.c_void_p),
                       Persist=1, UserName='ubuntu')
    if not advapi32.CredWriteW(ctypes.byref(entry), 0):
        raise SystemExit('CredWrite failed (%d)' % ctypes.get_last_error())


def connections(container, port):
    """How many connections the server in the container has."""
    out = subprocess.run(['docker', 'exec', container, 'sh', '-c', 'cat /proc/net/tcp /proc/net/tcp6'], capture_output=True, text=True,
                         timeout=20, check=True).stdout
    rows = [line.split() for line in out.splitlines() if ':' in line]
    return sum(1 for r in rows if r[1].endswith(':%04X' % port) and r[3] == '01')


def run(kind):
    key, cls, container, port, host = HOSTS[kind]
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={key: [host], 'disabledPlugins': []}) as t:
        def screen():
            return next((h for h in children(t.hwnd) if class_of(h) == cls), None)

        def questions():
            return [d for d in dialogs_of(t.proc.pid) if 'Yes' in d[2]]

        def connect(what):
            subprocess.run([DEFAULT_EXE, '--profile', host['name']], timeout=15, check=False)
            if kind != 'vnc':  # the certificate, which is xrdp's own
                for box, _, _ in wait_until(questions, 15.0) or []:
                    click_button(box, 'Yes')
                    wait_until(lambda b=box: not user32.IsWindow(b), 5.0)
            ok = wait_until(lambda: screen() and connections(container, port) == 1, 20.0, 0.5)
            t.check(bool(ok), kind + what, '%d connections' % connections(container, port))
            if kind == 'signed-in':
                t.check(wait_until(lambda: len(desktop()) >= 2, 40.0, 1.0), 'and signs in', repr(desktop()))
                time.sleep(3.0)  # its desktop is drawn
            time.sleep(3.0)
            t.give_back_foreground()
            return screen()

        session = None
        for again in (False, True):
            window = connect(' connects' + (' again' if again else ''))
            if not window:
                return t.failures
            if not again:
                check_still(t, window, 'its screen')
                check_clock_above(t, window, 'it')
            palette(t, 'Pop Out or Put Back')
            if not t.check(wait_until(lambda: not user32.IsChild(t.hwnd, window), 5.0), 'and is popped out'):
                return t.failures
            time.sleep(1.0)
            t.shot('popout-' + kind, whole_monitor=True)
            if kind == 'signed-in':
                if again:
                    t.check(desktop() == session, 'it is the same remote session', repr((session, desktop())))
                session = desktop()
            user32.PostMessageW(window, 0x0112, 0xF060, 0)  # WM_SYSCOMMAND, SC_CLOSE: its X
            t.check(wait_until(lambda: connections(container, port) == 0, 15.0, 0.5), 'closing it ends the connection',
                    '%d left' % connections(container, port))
            t.check(wait_until(lambda: not user32.IsWindow(window) or not user32.IsWindowVisible(window), 5.0), 'its window goes')
            time.sleep(1.5)
            t.check(t.proc.poll() is None and not [d for d in dialogs_of(t.proc.pid)], 'Termi-nous goes on, without a question left',
                    repr((t.proc.poll(), dialogs_of(t.proc.pid))))
            if kind == 'signed-in':
                t.check(session and desktop() == session, 'the remote session goes on without it', repr((session, desktop())))
            t.give_back_foreground()
            t.shot('popout-%s-closed' % kind, whole_monitor=True)
        # Both sessions' tabs are there still, and the Command Prompt's: the third closed is the last.
        for left in (2, 1):
            t.give_back_foreground()
            t.press(VK_W, CTRL + SHIFT, 1.5)
            t.check(t.proc.poll() is None, 'a tab closes, and %d more %s there' % (left, 'are' if left > 1 else 'is'), repr(t.proc.poll()))
        t.give_back_foreground()
        try:
            t.press(VK_W, CTRL + SHIFT, 1.5)
        except RuntimeError:  # it has ended before answering: its exit code tells how
            pass
        t.check(wait_until(lambda: t.proc.poll() == 0, 8.0), 'then Termi-nous ends well', repr(t.proc.poll()))
    return t.failures


if __name__ == '__main__':
    failures = 0
    for part in sys.argv[1:] or list(HOSTS):
        print('--- ' + part, flush=True)
        try:
            if part == 'signed-in':
                save_password()
            failures += run(part)
        finally:
            if part == 'signed-in':
                advapi32.CredDeleteW(ctypes.c_wchar_p(TARGET), 1, 0)
                in_container('pkill -KILL -u ubuntu')
    sys.exit(1 if failures else 0)
