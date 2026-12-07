# Live test of SSH sessions closed under load, in the running program (see live_harness.py). A small SSH server here
# (paramiko, in out\pydeps) lets anyone in without a password and floods every shell with text as fast as ssh takes
# it. An SSH tab of it is opened, and its pane duplicated and closed ROUNDS times:
#
#   - closed while ssh is still connecting, while the flood has just begun, and after seconds of it;
#   - each time, that pane's ssh.exe ends and the server sees its connection go;
#   - the first session floods on throughout, and Termi-nous still answers;
#   - Termi-nous's GDI and USER objects, kernel handles and windows don't grow (after two rounds to warm up).
#
# The server's key is added to ~/.ssh/known_hosts for the test, and the file put back afterwards; settings.json and
# workspace.json are put back by the harness. Keys are posted to the panel; nothing is typed for real.
#
#   python tests\live_ssh_flood_test.py [rounds]
import logging
import os
import socket
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'out', 'pydeps'))

import paramiko  # noqa: E402

logging.getLogger('paramiko').setLevel(logging.CRITICAL)  # each closed pane's connection dropped is expected

from handle_types import Counts, children, wait_until  # noqa: E402
from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane, user32  # noqa: E402

ROUNDS = int(sys.argv[1]) if len(sys.argv) > 1 else 12
VK_P = 0x50
KNOWN = os.path.join(os.path.expanduser('~'), '.ssh', 'known_hosts')
HOST = 'Flood test host'
LINE = b'flood %07d the quick brown fox jumps over the lazy dog 0123456789 ABCDEFGHIJKLMNOPQRSTUVWXYZ\r\n'


class Server(paramiko.ServerInterface):
    def __init__(self, owner):
        self.owner = owner

    def get_allowed_auths(self, username):
        return 'none'

    def check_auth_none(self, username):
        return paramiko.AUTH_SUCCESSFUL

    def check_channel_request(self, kind, chanid):
        return paramiko.OPEN_SUCCEEDED if kind == 'session' else paramiko.OPEN_FAILED_ADMINISTRATIVELY_PROHIBITED

    def check_channel_pty_request(self, *args):
        return True

    def check_channel_env_request(self, *args):
        return True

    def check_channel_window_change_request(self, *args):
        return True

    def check_channel_shell_request(self, channel):
        threading.Thread(target=self.owner.flood, args=(channel,), daemon=True).start()
        return True


class FloodServer:
    def __init__(self):
        self.key = paramiko.RSAKey.generate(2048)
        self.sock = socket.socket()
        self.sock.bind(('127.0.0.1', 0))
        self.sock.listen(16)
        self.port = self.sock.getsockname()[1]
        self.lock = threading.Lock()
        self.transports = []
        self.shells = {}  # channel -> bytes sent
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            t = paramiko.Transport(c)
            t.add_server_key(self.key)
            with self.lock:
                self.transports.append(t)
            try:
                t.start_server(server=Server(self))
            except Exception:  # a client that went away while connecting
                pass

    def flood(self, channel):
        with self.lock:
            self.shells[channel] = 0
        n = 0
        try:
            while not channel.closed:
                chunk = b''.join(LINE % (n + i) for i in range(64))
                channel.sendall(chunk)
                n += 64
                with self.lock:
                    self.shells[channel] += len(chunk)
        except Exception:  # the client went away
            pass
        with self.lock:
            self.shells.pop(channel, None)

    def open_shells(self):
        with self.lock:
            return [c for c in self.shells if not c.closed and c.get_transport() and c.get_transport().is_active()]

    def sent(self, channel):
        with self.lock:
            return self.shells.get(channel, 0)

    def close(self):
        self.sock.close()
        with self.lock:
            for t in self.transports:
                t.close()


def palette(t, action, wait=1.0):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.45)
    t.send_text(action)
    time.sleep(0.35)
    t.press(VK_RETURN, wait=wait)


def main():
    server = FloodServer()
    known = open(KNOWN, 'rb').read() if os.path.exists(KNOWN) else None
    os.makedirs(os.path.dirname(KNOWN), exist_ok=True)
    with open(KNOWN, 'ab') as f:
        f.write(('\n[127.0.0.1]:%d %s %s\n' % (server.port, server.key.get_name(), server.key.get_base64())).encode())
    failures = 1
    try:
        settings = lambda s: {
            'hosts': list(s.get('hosts', [])) + [{'name': HOST, 'host': '127.0.0.1', 'port': server.port,
                                                  'user': 'tester'}],
            'tunnels': [],
        }
        with Live(tabs=[pane('SSH: ' + HOST)], start_wait=6, settings=settings) as t:
            pid = t.proc.pid
            first = wait_until(lambda: server.open_shells(), 20.0)
            t.check(bool(first), 'the SSH tab signs in and its flood begins', '%d connections' % len(server.transports))
            if not first:
                return 1
            first = first[0]
            ssh_count = len(children(pid, 'ssh.exe'))
            t.check(ssh_count == 1, 'one ssh.exe runs for it', str(ssh_count))
            counts = Counts(pid)
            problems = []
            ways = ['while connecting', 'as the flood begins', 'after seconds of it']

            def one_round(i):
                way = ways[i % 3]
                palette(t, 'Duplicate Active Pane', 0.1)
                if way == 'while connecting':
                    time.sleep(0.3)
                else:
                    if not wait_until(lambda: len(server.open_shells()) >= 2, 20.0):
                        problems.append('round %d: the duplicate never signed in' % i)
                    time.sleep(0.2 if way == 'as the flood begins' else 4.0)
                palette(t, 'Close Active Pane', 0.3)
                if not wait_until(lambda: len(children(pid, 'ssh.exe')) == 1, 15.0):
                    problems.append('round %d, closed %s: %d ssh.exe left' % (i, way, len(children(pid, 'ssh.exe'))))
                if not wait_until(lambda: len(server.open_shells()) == 1, 15.0):
                    problems.append('round %d, closed %s: the server still has %d shells'
                                    % (i, way, len(server.open_shells())))

            for i in range(2):
                one_round(i)
            time.sleep(2.0)
            before = counts.take(detail=True)
            sent_before = server.sent(first)
            print('after two rounds: %s' % counts.brief(before), flush=True)
            for i in range(ROUNDS):
                one_round(i)
            time.sleep(3.0)
            after = counts.take(detail=True)
            print('after %d more: %s' % (ROUNDS, counts.brief(after)), flush=True)
            counts.explain(before, after)
            counts.close()
            t.check(not problems, 'each closed pane\'s ssh.exe ends, and the server sees it go', '; '.join(problems[:4]))
            t.check(first in server.open_shells() and server.sent(first) > sent_before,
                    'the first session floods on throughout', '%d -> %d bytes' % (sent_before, server.sent(first)))
            t.check(after['windows'] <= before['windows'], 'top-level windows don\'t grow')
            t.check(after['gdi'] <= before['gdi'] + 10 and after['user'] <= before['user'] + 10,
                    'GDI and USER objects don\'t grow', '%s -> %s' % (counts.brief(before), counts.brief(after)))
            t.check(after['handles'] <= before['handles'] + 30, 'kernel handles don\'t grow',
                    '%d -> %d' % (before['handles'], after['handles']))
            t.check(bool(user32.IsHungAppWindow(t.hwnd)) is False and bool(user32.IsWindow(t.hwnd)),
                    'and Termi-nous still answers')
            failures = t.failures
    finally:
        server.close()
        if known is None:
            if os.path.exists(KNOWN):
                os.remove(KNOWN)
        else:
            with open(KNOWN, 'wb') as f:
                f.write(known)
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
