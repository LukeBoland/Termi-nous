# A small RFB 3.8 server with VNC authentication, for live tests of saved passwords: it records 'ok' or 'refused' for
# each sign-in, then holds the connection with a blank screen.
import os
import socket
import struct
import threading
import warnings


def vnc_response(challenge, password):
    from cryptography.hazmat.decrepit.ciphers.algorithms import TripleDES
    from cryptography.hazmat.primitives.ciphers import Cipher, modes
    key = bytes(int('{:08b}'.format(b)[::-1], 2) for b in password.encode()[:8].ljust(8, b'\0'))
    with warnings.catch_warnings():
        warnings.simplefilter('ignore')
        enc = Cipher(TripleDES(key * 3), modes.ECB()).encryptor()
    return enc.update(challenge) + enc.finalize()


class VncServer:
    """RFB 3.8, VNC authentication only; records 'ok' or 'refused' for each sign-in, then holds the connection."""

    def __init__(self, password):
        self.password = password
        self.results = []
        self.sock = socket.socket()
        self.sock.bind(('127.0.0.1', 0))
        self.sock.listen(5)
        self.port = self.sock.getsockname()[1]
        self.conns = []
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            self.conns.append(c)
            threading.Thread(target=self.serve, args=(c,), daemon=True).start()

    @staticmethod
    def read(c, n):
        data = b''
        while len(data) < n:
            part = c.recv(n - len(data))
            if not part:
                raise OSError('closed')
            data += part
        return data

    def serve(self, c):
        try:
            c.sendall(b'RFB 003.008\n')
            self.read(c, 12)
            c.sendall(bytes([1, 2]))
            if self.read(c, 1) != b'\x02':
                return
            challenge = os.urandom(16)
            c.sendall(challenge)
            if self.read(c, 16) != vnc_response(challenge, self.password):
                self.results.append('refused')
                reason = b'Authentication failed'
                c.sendall(struct.pack('>II', 1, len(reason)) + reason)
                return
            self.results.append('ok')
            c.sendall(struct.pack('>I', 0))
            self.read(c, 1)  # ClientInit
            name = b'tn-live'
            pixel = struct.pack('>BBBBHHHBBB3x', 32, 24, 0, 1, 255, 255, 255, 16, 8, 0)
            c.sendall(struct.pack('>HH', 64, 48) + pixel + struct.pack('>I', len(name)) + name)
            while c.recv(4096):
                pass  # the client's requests, unanswered: the screen stays blank
        except OSError:
            pass
        finally:
            c.close()

    def close(self):
        self.sock.close()
        for c in self.conns:
            try:
                c.close()
            except OSError:
                pass
