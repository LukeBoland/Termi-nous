#!/usr/bin/env python3
# A small telnet server for live_wsl_test.py, run in WSL by wsl_test_servers.sh: each connection gets bash in a
# pseudo-terminal, with no login, as the user running it. It speaks enough of the protocol for a terminal: it echoes
# and suppresses go-ahead itself, asks for the window size (NAWS, RFC 1073), passing a new size on to the shell as a
# terminal resize does, and for the terminal type (RFC 1091), though the shell is given xterm-256color whatever it is.
# Ubuntu's busybox is built without telnetd, hence this.
#
#   fake_telnetd.py <port>      listens on 127.0.0.1 only
import fcntl
import os
import pty
import select
import socket
import struct
import sys
import termios

IAC, DONT, DO, WONT, WILL, SB, SE = 255, 254, 253, 252, 251, 250, 240
ECHO, SGA, TTYPE, NAWS = 1, 3, 24, 31
SEND, IS = 1, 0


def serve(conn):
    pid, master = pty.fork()
    if pid == 0:
        os.environ['TERM'] = os.environ.get('TN_TERM', 'xterm-256color')
        os.execvp('bash', ['bash', '-l'])
    conn.sendall(bytes([IAC, WILL, ECHO, IAC, WILL, SGA, IAC, DO, NAWS, IAC, DO, TTYPE]))
    state, command, sub = 'data', 0, bytearray()
    while True:
        ready, _, _ = select.select([conn, master], [], [])
        if master in ready:
            try:
                out = os.read(master, 65536)
            except OSError:
                break
            if not out:
                break
            conn.sendall(out.replace(bytes([IAC]), bytes([IAC, IAC])))
        if conn in ready:
            data = conn.recv(65536)
            if not data:
                break
            text = bytearray()
            for b in data:
                if state == 'data':
                    if b == IAC:
                        state = 'iac'
                    else:
                        text.append(b)
                elif state == 'iac':
                    if b == IAC:
                        text.append(IAC)
                        state = 'data'
                    elif b in (DO, DONT, WILL, WONT):
                        command, state = b, 'option'
                    elif b == SB:
                        sub, state = bytearray(), 'sub'
                    else:
                        state = 'data'
                elif state == 'option':
                    if command == WILL and b == TTYPE:
                        conn.sendall(bytes([IAC, SB, TTYPE, SEND, IAC, SE]))
                    state = 'data'
                elif state == 'sub':
                    if b == IAC:
                        state = 'sub-iac'
                    else:
                        sub.append(b)
                elif state == 'sub-iac':
                    if b == SE:
                        if len(sub) >= 5 and sub[0] == NAWS:
                            cols, rows = struct.unpack('>HH', bytes(sub[1:5]))
                            fcntl.ioctl(master, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
                        state = 'data'
                    else:
                        sub.append(b)  # IAC IAC inside a subnegotiation
                        state = 'sub'
            # A telnet client ends a line with CR LF or CR NUL; the shell wants the CR alone, as a key press.
            text = bytes(text).replace(b'\r\n', b'\r').replace(b'\r\0', b'\r')
            if text:
                os.write(master, text)
    conn.close()
    try:
        os.kill(pid, 9)
        os.waitpid(pid, 0)
    except OSError:
        pass


def main():
    server = socket.socket()
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(('127.0.0.1', int(sys.argv[1])))
    server.listen(4)
    while True:
        conn, _ = server.accept()
        if os.fork() == 0:
            server.close()
            serve(conn)
            os._exit(0)
        conn.close()
        try:
            while os.waitpid(-1, os.WNOHANG)[0]:
                pass
        except ChildProcessError:
            pass


main()
