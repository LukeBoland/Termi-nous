# Live test of file transfers' settings and endings, in the running program (see live_harness.py), over telnet to a
# test peer on loopback (tests\xfer_peer.cpp, built with the release build):
#
#   - `folder` set: a large file (30 MB) sent by the peer with ZMODEM arrives there whole; its speed is printed, and
#     the progress line screenshotted;
#   - `autoZmodem` off: the peer's ZMODEM send isn't taken by itself, and is by *Telnet: Receive Files with ZMODEM*;
#   - the tab closed, and the Telnet plugin unloaded, with a transfer under way: the peer sees the connection go, no
#     file is left that looks complete, and Termi-nous carries on.
#
#   python tests\live_transfers_test.py
import filecmp
import os
import shutil
import socket
import subprocess
import time

from live_dialogs import close_dialog, dismiss_box, message_boxes, open_settings, wait_until
from live_harness import CTRL, DEFAULT_EXE, SHIFT, VK_RETURN, Live, pane
from live_plugins_reload_test import set_loaded, state_of

PEER = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'out', 'build', 'windows-x64-release', 'xfer_peer.exe')
T = os.path.join(os.environ['TEMP'], 'tn-live', 'transfers')
VK_P, VK_W = 0x50, 0x57
HOST = 'Transfer (live test)'


def main():
    shutil.rmtree(T, ignore_errors=True)
    os.makedirs(T)
    big, small = os.path.join(T, 'big.bin'), os.path.join(T, 'small.bin')
    with open(big, 'wb') as f:
        f.write(os.urandom(30 << 20))
    with open(small, 'wb') as f:
        f.write(bytes(range(256)) * 200)
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        port = s.getsockname()[1]
    peers = []

    def peer(path):
        p = subprocess.Popen([PEER, str(port), 'send-z', path], stdout=subprocess.PIPE, text=True)
        p.stdout.readline()  # "listening"
        peers.append(p)
        return p

    def run(auto, body):
        folder = os.path.join(T, 'received-%s' % ('auto' if auto else 'asked'))
        os.makedirs(folder, exist_ok=True)
        with Live(tabs=[pane('Command Prompt')], start_wait=5,
                  settings={'telnetHosts': [{'name': HOST, 'host': '127.0.0.1', 'port': port}],
                            'fileTransfers': {'folder': folder, 'autoZmodem': auto}}) as t:
            body(t, folder, lambda: subprocess.run(
                [os.path.abspath(DEFAULT_EXE), '--profile', 'Telnet: ' + HOST], timeout=15, check=False))
        return t.failures

    def with_auto(t, folder, connect):
        p = peer(big)
        connect()
        began = time.time()
        got = os.path.join(folder, 'big.bin')
        t.check(wait_until(lambda: os.listdir(folder), 10.0), 'a ZMODEM send is received by itself, into the folder set')
        t.shot('transfer-progress')
        try:
            code = p.wait(110)
        except subprocess.TimeoutExpired:
            code = None
        took = time.time() - began
        t.check(code == 0 and os.path.exists(got) and filecmp.cmp(big, got, False),
                '30 MB arrived whole, in %.1f s' % took, 'peer %r, %r' % (code, os.listdir(folder)))
        t.give_back_foreground()

        def interrupted(what, end):
            before = set(os.listdir(folder))
            p = peer(big)
            connect()
            t.check(wait_until(lambda: set(os.listdir(folder)) - before, 10.0), what + ': a transfer is under way')
            t.give_back_foreground()
            end()
            try:
                code = p.wait(15)
            except subprocess.TimeoutExpired:
                code = None
            t.check(code not in (0, None), what + ': the peer saw the connection go', repr(code))
            left = [n for n in os.listdir(folder) if n not in before]
            t.check(not any(os.path.getsize(os.path.join(folder, n)) >= 30 << 20 for n in left),
                    what + ': no file that looks complete', repr(left))
            print('       left in the folder: %r' % [(n, os.path.getsize(os.path.join(folder, n))) for n in left], flush=True)
            t.check(t.proc.poll() is None, what + ': Termi-nous carries on')

        def close_tab():
            t.press(VK_W, CTRL + SHIFT, 1.0)
            for box, _ in message_boxes(t.proc.pid):
                dismiss_box(box)

        def unload():
            dialog = open_settings(t)
            set_loaded(t, dialog, 'Telnet', False)
            boxes = message_boxes(t.proc.pid)
            t.check(bool(boxes) and 'open, which will close' in boxes[0][1], 'unloading asks first', repr(boxes))
            for box, _ in boxes:
                dismiss_box(box)  # its first button, Yes
            t.check(wait_until(lambda: state_of(dialog, t.proc.pid, 'Telnet')[1] == 'Not loaded', 10.0),
                    'and unloads with the transfer under way')
            close_dialog(dialog)

        interrupted('tab closed', close_tab)
        interrupted('plugin unloaded', unload)

    def without_auto(t, folder, connect):
        p = peer(small)
        connect()
        time.sleep(4.0)
        t.check(not os.listdir(folder), 'autoZmodem off: nothing is received by itself', repr(os.listdir(folder)))
        t.give_back_foreground()
        t.press(VK_P, CTRL + SHIFT, 0.6)
        t.send_text('Telnet: Receive Files with ZMODEM')
        time.sleep(0.4)
        t.press(VK_RETURN, wait=1.0)
        try:
            code = p.wait(60)
        except subprocess.TimeoutExpired:
            code = None
        got = os.path.join(folder, 'small.bin')
        t.check(code == 0 and os.path.exists(got) and filecmp.cmp(small, got, False), 'and is when asked for',
                'peer %r, %r' % (code, os.listdir(folder)))

    try:
        return run(True, with_auto) + run(False, without_auto)
    finally:
        for p in peers:
            if p.poll() is None:
                p.kill()
        time.sleep(0.5)
        shutil.rmtree(T, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
