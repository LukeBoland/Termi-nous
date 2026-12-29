# Live test of the AI Assistant working interactive programs over SSH with send_keys and read_screen, in the running
# program (see live_harness.py). Needs Docker running.
#
# A throwaway Debian container runs sshd with nano, vim and less, and takes a key made for the run (no password). A
# fake local model server plays a model that, in a granted Command Prompt:
#
#   1. starts ssh (approved, as all the keys after it are): ssh asks about the new host key;
#   2. answers yes: the shell prompt comes;
#   3. opens nano, types a line, saves it (Ctrl+O, Enter) and leaves (Ctrl+X);
#   4. opens vim on the same file, adds a line (G, o, text, Esc, :wq, Enter);
#   5. cats the file: both lines;
#   6. pages `seq 1 1000` with less: PageDown moves on, G goes to the end, Up (application cursor keys) moves back
#      one line, q leaves;
#   7. logs out, and reads the screen.
#
# Each tool's result is read from the request that follows it; the file is also read in the container. The container
# is removed afterwards (the image, tn-live-sshd, is kept to make the next run faster).
#
#   python tests\live_assistant_keys_ssh_test.py
import ctypes
import json
import os
import re
import shutil
import subprocess
import threading
import time
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import live_dialogs as dlg
from live_harness import Live, VK_CONTROL, VK_SHIFT, pane, user32

BASE = os.path.join(os.environ['TEMP'], 'tn-live', 'ai-keys-ssh')
KEY = os.path.join(BASE, 'id_test')
KNOWN = os.path.join(BASE, 'known_hosts')
IMAGE = CONTAINER = 'tn-live-sshd'
PORT = 2299
DOCKERFILE = '''FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends openssh-server nano vim less procps \\
    && rm -rf /var/lib/apt/lists/* && useradd -m -s /bin/bash tester && mkdir -p /run/sshd
CMD sh -c 'mkdir -p /home/tester/.ssh && echo "$PUBKEY" > /home/tester/.ssh/authorized_keys \\
    && chown -R tester:tester /home/tester/.ssh && chmod 700 /home/tester/.ssh \\
    && chmod 600 /home/tester/.ssh/authorized_keys && exec /usr/sbin/sshd -D -e'
'''

VK_X = 0x58
WM_COMMAND, WM_SETTEXT, BM_CLICK, BM_GETCHECK = 0x0111, 0x000C, 0x00F5, 0x00F0
TDM_CLICK_BUTTON, TDM_CLICK_VERIFICATION = 0x0400 + 102, 0x0400 + 113
BN_CLICKED = 0
ID_INPUT, ID_SEND, ID_GRANT = 101, 102, 111
PRESS = 100

user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.IsWindowEnabled.restype = wintypes.BOOL
user32.IsWindowEnabled.argtypes = [wintypes.HWND]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
EnumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)


def keys(*items, why='Next step.', wait=None):
    out = []
    for i in items:
        out.append({'key': i[1:-1]} if i.startswith('[') and i.endswith(']') else {'text': i})
    args = {'keys': out, 'why': why}
    if wait:
        args['wait'] = wait
    return 'send_keys', args


SSH = 'ssh -p %d -i "%s" -o UserKnownHostsFile="%s" -o StrictHostKeyChecking=ask tester@127.0.0.1' % (PORT, KEY, KNOWN)
STEPS = [
    keys(SSH, '[Enter]', why='Log in.', wait=15),                                            # call_1
    keys('yes', '[Enter]', why='Accept the new host key.', wait=15),                         # call_2
    keys('nano notes.txt', '[Enter]', why='Open nano.'),                                     # call_3
    keys('hello from nano', '[Ctrl+O]', '[Enter]', '[Ctrl+X]', why='Write a line, save, leave.'),  # call_4
    keys('vim notes.txt', '[Enter]', why='Open vim.'),                                       # call_5
    keys('Go', 'added by vim', '[Esc]', ':wq', '[Enter]', why='Add a line and save.'),       # call_6
    keys('cat notes.txt', '[Enter]', why='Show the file.'),                                  # call_7
    keys('seq 1 1000 | less', '[Enter]', why='Page through numbers.'),                       # call_8
    keys('[PageDown]', why='Next page.'),                                                    # call_9
    keys('G', why='To the end.'),                                                            # call_10
    keys('[Up]', why='Back one line.'),                                                      # call_11
    keys('q', why='Leave less.'),                                                            # call_12
    keys('exit', '[Enter]', why='Log out.'),                                                 # call_13
    ('read_screen', {}),                                                                     # call_14
]

# --- The fake model server ---------------------------------------------------------------------------------------------
posts = []
lock = threading.Lock()


def sse(handler, events):
    handler.send_response(200)
    handler.send_header('Content-Type', 'text/event-stream')
    handler.send_header('Cache-Control', 'no-cache')
    handler.end_headers()
    for e in events:
        handler.wfile.write(('data: ' + (e if isinstance(e, str) else json.dumps(e)) + '\n\n').encode('utf-8'))
        handler.wfile.flush()


class Fake(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        body = json.dumps({'object': 'list', 'data': [{'id': 'fake-model', 'object': 'model'}]}).encode('utf-8')
        self.send_response(200)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        n = int(self.headers.get('Content-Length') or 0)
        try:
            body = json.loads(self.rfile.read(n).decode('utf-8', 'replace'))
        except ValueError:
            body = {}
        with lock:
            posts.append(body)
        messages = body.get('messages') or []
        started = any(m.get('role') == 'user' and 'SSH-TEST' in str(m.get('content')) for m in messages)
        done = sum(1 for m in messages if m.get('role') == 'tool')
        if started and body.get('tools') and done < len(STEPS):
            name, args = STEPS[done]
            call = {'index': 0, 'id': 'call_%d' % (done + 1), 'type': 'function',
                    'function': {'name': name, 'arguments': json.dumps(args)}}
            sse(self, [{'choices': [{'index': 0, 'delta': {'role': 'assistant', 'tool_calls': [call]}}]},
                       {'choices': [{'index': 0, 'delta': {}, 'finish_reason': 'tool_calls'}]}, '[DONE]'])
            return
        sse(self, [{'choices': [{'index': 0, 'delta': {'role': 'assistant', 'content': 'All done.'}}]},
                   {'choices': [{'index': 0, 'delta': {}, 'finish_reason': 'stop'}]}, '[DONE]'])


def results():
    with lock:
        last = posts[-1] if posts else {}
    return {m.get('tool_call_id'): str(m.get('content')) for m in last.get('messages') or [] if m.get('role') == 'tool'}


def wait_until(cond, seconds=20.0, step=0.2):
    deadline = time.time() + seconds
    while time.time() < deadline:
        v = cond()
        if v:
            return v
        time.sleep(step)
    return cond()


def find_panel(parent):
    found = []

    def each(h, _):
        name = ctypes.create_unicode_buffer(64)
        ctypes.windll.user32.GetClassNameW(ctypes.c_void_p(h), name, 64)
        if name.value == 'TermiNousAssistantPanel':
            found.append(h)
        return True

    ctypes.windll.user32.EnumChildWindows(ctypes.c_void_p(parent), EnumProc(each), None)
    return found[0] if found else 0


def numbers(screen):
    """The lines of the screen that are only a number."""
    return [int(l.strip()) for l in screen.splitlines() if re.fullmatch(r'\s*\d+\s*', l)]


def docker(*args, **kw):
    return subprocess.run(['docker'] + list(args), capture_output=True, text=True, **kw)


def press_when_asked(t):
    """Keys are asked about every time: presses "Press them" if it is asking now."""
    for box in [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant']:
        time.sleep(1.2)  # it can't be chosen for the first moment
        user32.SendMessageW(box[0], TDM_CLICK_BUTTON, PRESS, None)


def main():
    shutil.rmtree(BASE, ignore_errors=True)
    os.makedirs(BASE)
    subprocess.run(['ssh-keygen', '-q', '-t', 'ed25519', '-N', '', '-C', 'tn-live', '-f', KEY], check=True)
    with open(KEY + '.pub') as f:
        pub = f.read().strip()
    built = docker('build', '-t', IMAGE, '-', input=DOCKERFILE, timeout=900)
    if built.returncode:
        print(built.stderr[-2000:])
        return 1
    docker('rm', '-f', CONTAINER)
    ran = docker('run', '-d', '--name', CONTAINER, '-p', '127.0.0.1:%d:22' % PORT, '-e', 'PUBKEY=' + pub, IMAGE)
    if ran.returncode:
        print(ran.stderr)
        return 1
    server = ThreadingHTTPServer(('127.0.0.1', 0), Fake)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = 'http://127.0.0.1:%d' % server.server_address[1]
    settings = {'assistant': {'provider': 'local', 'localServer': url, 'localModel': 'fake-model'}}
    failures = 0
    try:
        time.sleep(2)
        with Live(tabs=[pane('Command Prompt', cwd=BASE)], start_wait=5, settings=settings) as t:
            t.press(VK_X, [VK_CONTROL, VK_SHIFT], 1.5)
            panel = wait_until(lambda: find_panel(t.hwnd), 6.0)
            t.check(bool(panel), 'the AI Assistant panel opened')
            if not panel:
                return t.failures + 1
            item = lambda i: user32.GetDlgItem(panel, i)
            user32.PostMessageW(item(ID_GRANT), BM_CLICK, 0, 0)
            t.check(wait_until(lambda: user32.SendMessageW(item(ID_GRANT), BM_GETCHECK, 0, None) == 1, 4.0),
                    'the session was granted')
            user32.SendMessageW(item(ID_INPUT), WM_SETTEXT, 0, ctypes.create_unicode_buffer('SSH-TEST please'))
            user32.PostMessageW(panel, WM_COMMAND, (BN_CLICKED << 16) | ID_SEND, item(ID_SEND))

            box = wait_until(lambda: [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant'], 20.0)
            t.check(bool(box), 'asked before the first keys')
            if box:
                time.sleep(1.2)
                user32.SendMessageW(box[0][0], TDM_CLICK_BUTTON, PRESS, None)

            def result(n, seconds=40.0):
                return wait_until(lambda: results().get('call_%d' % n) or press_when_asked(t), seconds) or ''

            got = result(1)
            t.check('continue connecting' in got, '1: ssh asks about the new host key', ascii(got[-300:]))
            got = result(2)
            t.check('tester@' in got, '2: answered yes, the shell prompt came', ascii(got[-300:]))
            got = result(3)
            t.check('GNU nano' in got, '3: nano opened', ascii(got[-300:]))
            t.shot('assistant-ssh-nano')
            got = result(4)
            t.check('GNU nano' not in got and 'tester@' in got, '4: saved and left nano', ascii(got[-300:]))
            got = result(5)
            t.check('"notes.txt"' in got or 'notes.txt' in got.splitlines()[-1] if got else False, '5: vim opened',
                    ascii(got[-300:]))
            t.shot('assistant-ssh-vim')
            got = result(6)
            t.check('tester@' in got.splitlines()[-1] if got else False, '6: vim saved and left', ascii(got[-300:]))
            got = result(7)
            t.check('hello from nano' in got and 'added by vim' in got, '7: the file has both lines', ascii(got[-300:]))
            got = result(8)
            first = numbers(got)
            t.check(first and first[0] == 1, '8: less shows the start', ascii(got[:200]))
            got = result(9)
            paged = numbers(got)
            t.check(paged and paged[0] > 1, '9: PageDown moved on', 'first line %r' % (paged[:1],))
            got = result(10)
            end = numbers(got)
            t.check(end and end[-1] == 1000 and '(END)' in got, '10: G went to the end', ascii(got[-200:]))
            t.shot('assistant-ssh-less')
            got = result(11)
            up = numbers(got)
            t.check(up and end and up[-1] == 999, '11: Up moved back one line', 'last line %r' % (up[-1:],))
            got = result(12)
            t.check('tester@' in got.splitlines()[-1] if got else False, '12: q left less', ascii(got[-200:]))
            got = result(13)
            t.check('closed' in got, '13: logged out', ascii(got[-200:]))
            got = result(14)
            t.check('tn-live' in got or 'ai-keys-ssh' in got, '14: read_screen shows Command Prompt again',
                    ascii(got[-200:]))
            t.check(wait_until(lambda: user32.IsWindowEnabled(item(ID_SEND)), 20.0), 'it answered at the end')
            t.shot('assistant-ssh-done')
            asked = [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant']
            t.check(not asked, 'nothing else was asked')

            content = docker('exec', CONTAINER, 'cat', '/home/tester/notes.txt').stdout
            t.check(content == 'hello from nano\nadded by vim\n', 'the file in the container is right', ascii(content))
            failures = t.failures
    finally:
        server.shutdown()
        docker('rm', '-f', CONTAINER)
        shutil.rmtree(BASE, ignore_errors=True)
    return failures


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
