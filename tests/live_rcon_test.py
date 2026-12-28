# Live test of the RCON plugin (see live_harness.py), against stand-in Source RCON servers run by this script:
#
#   ipv6       an "RCON Connection" tab to [::1]:<port>, restored from the workspace: the password box is answered and
#              the server signs it in. Then a command is typed with Home, Delete, F5 and Ctrl+Left pressed in it; none
#              of those keys' bytes may reach the server, which must get exactly the command.
#   silent     a server that takes the connection and never answers the sign-in: Termi-nous gives up and closes the
#              connection after about 15 seconds.
#   game       a server saved by hand with "game": "cs2" (not in the editor's list): opening it in the editor and
#              pressing OK keeps "cs2" in settings.json.
#
# Nothing is typed for real: keys are posted to Termi-nous. The passwords are made up for the test.
#
#   python tests\live_rcon_test.py
import json
import os
import socket
import struct
import sys
import threading
import time

from live_dialogs import listview_select, wait_until
from live_harness import Live, hosts_of, VK_CONTROL, VK_RETURN, VK_SHIFT, user32
from live_local_models_test import EM_REPLACESEL, EM_SETSEL, text_of

PASSWORD = 'live-rcon-test'
ID_GAME, ID_PASSWORD, ID_LIST, ID_EDIT = 143, 150, 300, 302
BM_CLICK = 0x00F5
VK_HOME, VK_DELETE, VK_F5, VK_LEFT, VK_P = 0x24, 0x2E, 0x74, 0x25, 0x50
SETTINGS = os.path.join(os.environ['APPDATA'], 'Termi-nous', 'settings.json')


def packet(pid, kind, body):
    data = struct.pack('<ii', pid, kind) + body.encode('latin-1') + b'\0\0'
    return struct.pack('<i', len(data)) + data


class Server:
    """A Source RCON server on one address: signs in PASSWORD (unless silent) and answers each command with
    "ran <command>". `commands` is what it was sent; `closed_after` how long a silent server's client stayed."""

    def __init__(self, family, host, silent=False):
        self.sock = socket.socket(family, socket.SOCK_STREAM)
        self.sock.bind((host, 0))
        self.sock.listen(4)
        self.port = self.sock.getsockname()[1]
        self.silent = silent
        self.commands = []
        self.signed_in = False
        self.closed_after = None
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        while True:
            try:
                conn, _ = self.sock.accept()
            except OSError:
                return
            threading.Thread(target=self.talk, args=(conn,), daemon=True).start()

    def talk(self, conn):
        start = time.time()
        buf = b''
        try:
            while True:
                data = conn.recv(4096)
                if not data:
                    break
                buf += data
                while len(buf) >= 4:
                    size = struct.unpack('<i', buf[:4])[0]
                    if len(buf) < 4 + size:
                        break
                    pid, kind = struct.unpack('<ii', buf[4:12])
                    body = buf[12:4 + size - 2].decode('latin-1')
                    buf = buf[4 + size:]
                    if self.silent:
                        continue
                    if kind == 3:
                        self.signed_in = body == PASSWORD
                        conn.sendall(packet(0, 0, '') + packet(pid if self.signed_in else -1, 2, ''))
                    elif kind == 2:
                        self.commands.append(body)
                        conn.sendall(packet(pid, 0, 'ran ' + body))
        except OSError:
            pass
        if self.silent:
            self.closed_after = time.time() - start
        conn.close()

    def close(self):
        self.sock.close()


def answer_password(t):
    box = wait_until(lambda: user32.FindWindowW('#32770', 'RCON Password'), 15.0)
    t.check(bool(box), 'the RCON password box was shown')
    if not box:
        return False
    edit = user32.GetDlgItem(box, ID_PASSWORD)
    user32.SendMessageW(edit, EM_SETSEL, 0, -1)
    user32.SendMessageW(edit, EM_REPLACESEL, 1, PASSWORD)
    user32.PostMessageW(user32.GetDlgItem(box, 1), BM_CLICK, 0, 0)
    wait_until(lambda: not user32.IsWindow(box), 4.0)
    t.give_back_foreground()
    return True


def rcon_tab(address):
    return {'title': '', 'category': 'local', 'broadcast': False,
            'tree': {'type': 'pane', 'profile': 'RCON Connection', 'variant': address}}


def test_ipv6():
    server = Server(socket.AF_INET6, '::1')
    with Live(tabs=[rcon_tab('[::1]:%d' % server.port)], start_wait=2.0) as t:
        if answer_password(t):
            t.check(bool(wait_until(lambda: server.signed_in, 8.0)), 'signed in to the IPv6 server [::1]')
            time.sleep(1.0)
            t.send_text('say')
            t.press(VK_HOME, wait=0.3)
            t.press(VK_DELETE, wait=0.3)
            t.press(VK_F5, wait=0.3)
            t.press(VK_LEFT, [VK_CONTROL], wait=0.3)
            t.send_text(' hi')
            t.press(VK_RETURN, wait=0.5)
            wait_until(lambda: server.commands, 5.0)
            t.check(server.commands == ['say hi'], 'the server got exactly "say hi" (no bytes of Home, Delete, '
                    'F5 or Ctrl+Left)', 'it got %r' % server.commands)
    server.close()
    return t.failures


def test_silent():
    server = Server(socket.AF_INET, '127.0.0.1', silent=True)
    with Live(tabs=[rcon_tab('127.0.0.1:%d' % server.port)], start_wait=2.0) as t:
        if answer_password(t):
            wait_until(lambda: server.closed_after is not None, 30.0, 0.5)
            t.check(server.closed_after is not None and 12 <= server.closed_after <= 22,
                    'a server that never answers the sign-in is given up after about 15 s',
                    'closed after %r s' % server.closed_after)
            t.shot('rcon_silent')
    server.close()
    return t.failures


def test_game():
    saved = [{'name': 'CS2 live test', 'host': '127.0.0.1', 'port': 27015, 'game': 'cs2'}]
    with Live(settings={'rconServers': saved}) as t:
        t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
        t.send_text('RCON Servers')
        time.sleep(0.5)
        t.press(VK_RETURN, wait=1.0)
        servers = wait_until(lambda: user32.FindWindowW('#32770', 'RCON Game Servers'), 6.0)
        t.check(bool(servers), 'the RCON Game Servers window opened from the palette')
        if servers:
            listview_select(user32.GetDlgItem(servers, ID_LIST), t.proc.pid, 0)
            user32.PostMessageW(user32.GetDlgItem(servers, ID_EDIT), BM_CLICK, 0, 0)
            editor = wait_until(lambda: user32.FindWindowW('#32770', 'Edit RCON Server'), 6.0)
            t.check(bool(editor), 'the editor opened')
            if editor:
                shown = text_of(user32.GetDlgItem(editor, ID_GAME))
                t.check(shown.startswith('cs2'), 'the editor shows the game as cs2', 'it shows %r' % shown)
                user32.PostMessageW(user32.GetDlgItem(editor, 1), BM_CLICK, 0, 0)
                wait_until(lambda: not user32.IsWindow(editor), 4.0)
            user32.PostMessageW(user32.GetDlgItem(servers, 1), BM_CLICK, 0, 0)
            wait_until(lambda: not user32.IsWindow(servers), 4.0)
            time.sleep(0.5)
            with open(SETTINGS, encoding='utf-8') as f:
                after = hosts_of(json.load(f), 'rcon')
            t.check(len(after) == 1 and after[0].get('game') == 'cs2', 'saved with "game": "cs2" kept',
                    'saved %r' % after)
    return t.failures


def main():
    failures = test_ipv6() + test_silent() + test_game()
    print('rcon: %d failed' % failures)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
