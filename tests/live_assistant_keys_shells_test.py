# Live test of the AI Assistant pressing keys (send_keys, read_screen) in PowerShell and WSL, and of Stop while it
# waits for the screen, in the running program (see live_harness.py). A fake local model server plays the model.
#
#   PowerShell: python's prompt (python, print(6*7), exit()), then `ping -t` with a 30-second wait that Stop ends at
#               once: the model is told so with the next message, and nothing more is run.
#   WSL bash:   python3's prompt left with Ctrl+D, then `top` left with q, then the screen read.
#
# Ubuntu is stopped afterwards if it wasn't running before. Keys to Termi-nous are posted; nothing is typed for real.
#
#   python tests\live_assistant_keys_shells_test.py
import ctypes
import json
import os
import subprocess
import threading
import time
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import live_dialogs as dlg
from live_harness import Live, VK_CONTROL, VK_SHIFT, pane, user32

VK_X = 0x58
WM_COMMAND, WM_SETTEXT, BM_CLICK, BM_GETCHECK = 0x0111, 0x000C, 0x00F5, 0x00F0
TDM_CLICK_BUTTON, TDM_CLICK_VERIFICATION = 0x0400 + 102, 0x0400 + 113
BN_CLICKED = 0
ID_TRANSCRIPT, ID_INPUT, ID_SEND, ID_STOP, ID_GRANT = 100, 101, 102, 103, 111
PRESS = 100

user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.IsWindowEnabled.restype = wintypes.BOOL
user32.IsWindowEnabled.argtypes = [wintypes.HWND]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
EnumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)


def keys(*items, why='Next step.', wait=None):
    out = [{'key': i[1:-1]} if i.startswith('[') and i.endswith(']') else {'text': i} for i in items]
    args = {'keys': out, 'why': why}
    if wait:
        args['wait'] = wait
    return 'send_keys', args


PHASES = {
    'PS-TEST': [
        keys('python', '[Enter]', why='Start python.', wait=15),
        keys('print(6*7)', '[Enter]', why='Work something out.'),
        keys('exit()', '[Enter]', why='Leave python.'),
        keys('ping -t 127.0.0.1', '[Enter]', why='A ping that runs on.', wait=30),
    ],
    'WSL-TEST': [
        keys('python3', '[Enter]', why='Start python.', wait=15),
        keys('print(6*7)', '[Enter]', why='Work something out.'),
        keys('[Ctrl+D]', why='Leave python.'),
        keys('top', '[Enter]', why='See what runs.', wait=4),
        keys('q', why='Leave top.'),
        ('read_screen', {}),
    ],
}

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
        said = ' '.join(str(m.get('content')) for m in messages if m.get('role') == 'user')
        steps = next((s for word, s in PHASES.items() if word in said), [])
        done = sum(1 for m in messages if m.get('role') == 'tool')
        if steps and body.get('tools') and done < len(steps) and 'AFTER-STOP' not in said:
            name, args = steps[done]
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


def transcript(panel):
    h = user32.GetDlgItem(panel, ID_TRANSCRIPT)
    n = user32.SendMessageW(h, 0x000E, 0, None)  # WM_GETTEXTLENGTH
    buf = ctypes.create_unicode_buffer(n + 1)
    user32.SendMessageW(h, 0x000D, n + 1, ctypes.cast(buf, ctypes.c_void_p))  # WM_GETTEXT
    return buf.value


def start(t, word):
    """Opens the panel, grants the session, and sends `word`: the first keys are approved here, the others in result()."""
    global running
    running = t
    t.press(VK_X, [VK_CONTROL, VK_SHIFT], 1.5)
    panel = wait_until(lambda: find_panel(t.hwnd), 6.0)
    t.check(bool(panel), word + ': the AI Assistant panel opened')
    if not panel:
        return 0
    item = lambda i: user32.GetDlgItem(panel, i)
    user32.PostMessageW(item(ID_GRANT), BM_CLICK, 0, 0)
    t.check(wait_until(lambda: user32.SendMessageW(item(ID_GRANT), BM_GETCHECK, 0, None) == 1, 4.0),
            word + ': the session was granted')
    send(panel, word + ' please')
    box = wait_until(lambda: [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant'], 20.0)
    t.check(bool(box), word + ': asked before the first keys')
    if box:
        time.sleep(1.2)
        user32.SendMessageW(box[0][0], TDM_CLICK_BUTTON, PRESS, None)
    return panel


def send(panel, text):
    item = lambda i: user32.GetDlgItem(panel, i)
    user32.SendMessageW(item(ID_INPUT), WM_SETTEXT, 0, ctypes.create_unicode_buffer(text))
    user32.PostMessageW(panel, WM_COMMAND, (BN_CLICKED << 16) | ID_SEND, item(ID_SEND))


def press_when_asked(t):
    """Keys are asked about every time: presses "Press them" if it is asking now."""
    for box in [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant']:
        time.sleep(1.2)  # it can't be chosen for the first moment
        user32.SendMessageW(box[0], TDM_CLICK_BUTTON, PRESS, None)


def result(n, seconds=40.0):
    return wait_until(lambda: results().get('call_%d' % n) or press_when_asked(running), seconds) or ''


def main():
    server = ThreadingHTTPServer(('127.0.0.1', 0), Fake)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = 'http://127.0.0.1:%d' % server.server_address[1]
    settings = {'assistant': {'provider': 'local', 'localServer': url, 'localModel': 'fake-model'}}
    running = subprocess.run(['wsl.exe', '-l', '--running', '-q'], capture_output=True).stdout.decode('utf-16le', 'replace')
    ubuntu_was_running = 'Ubuntu' in running.split()
    failures = 0
    try:
        with Live(tabs=[pane('Windows PowerShell')], start_wait=6, settings=settings) as t:
            panel = start(t, 'PS-TEST')
            if panel:
                got = result(1)
                t.check('>>>' in got, 'PowerShell: python\'s prompt came', ascii(got[-200:]))
                got = result(2)
                t.check('42' in got.splitlines()[-2:][0] if len(got.splitlines()) > 1 else False,
                        'PowerShell: print(6*7) gave 42', ascii(got[-200:]))
                got = result(3)
                t.check(got.rstrip().splitlines()[-1].startswith('PS ') if got else False,
                        'PowerShell: exit() left python', ascii(got[-200:]))
                # 4: ping -t with a 30-second wait: Stop ends it at once.
                stop = user32.GetDlgItem(panel, ID_STOP)
                wait_until(lambda: [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant'], 20.0)
                press_when_asked(t)
                t.check(wait_until(lambda: 'Pressed keys in' in transcript(panel) or user32.IsWindowEnabled(stop), 20.0)
                        and wait_until(lambda: 'ping -t' in transcript(panel), 20.0), 'PowerShell: the ping started')
                time.sleep(3)
                began = time.time()
                user32.PostMessageW(panel, WM_COMMAND, (BN_CLICKED << 16) | ID_STOP, stop)
                ended = wait_until(lambda: user32.IsWindowEnabled(user32.GetDlgItem(panel, ID_SEND)), 10.0)
                t.check(ended and time.time() - began < 5, 'Stop ended the wait at once',
                        'after %.1f s' % (time.time() - began))
                t.check('Stopped. Say what to do next' in transcript(panel), 'the chat says it stopped')
                before = len(posts)
                send(panel, 'AFTER-STOP what happened?')
                t.check(wait_until(lambda: len(posts) > before, 20.0), 'the next message went')
                got = results().get('call_4', '')
                t.check('stopped waiting' in got and 'Reply from' in got,
                        'the model was told it was stopped, with the screen so far', ascii(got[:200]))
                t.check(wait_until(lambda: user32.IsWindowEnabled(user32.GetDlgItem(panel, ID_SEND)), 20.0),
                        'and answered')
                t.shot('assistant-keys-ps')
                failures += t.failures

        with Live(tabs=[pane('Ubuntu (WSL)')], start_wait=10, settings=settings) as t:
            panel = start(t, 'WSL-TEST')
            if panel:
                got = result(1)
                t.check('>>>' in got, 'WSL: python3\'s prompt came', ascii(got[-200:]))
                got = result(2)
                t.check('\n42' in got.replace('\r', ''), 'WSL: print(6*7) gave 42', ascii(got[-200:]))
                got = result(3)
                last = got.rstrip().splitlines()[-1] if got.strip() else ''
                t.check(last.endswith('$'), 'WSL: Ctrl+D left python', ascii(last))
                got = result(4)
                t.check('load average' in got, 'WSL: top is showing', ascii(got[:200]))
                t.shot('assistant-keys-top')
                got = result(5)
                last = got.rstrip().splitlines()[-1] if got.strip() else ''
                t.check(last.endswith('$') and 'load average' not in got.splitlines()[0],
                        'WSL: q left top', ascii(got[-200:]))
                got = result(6)
                t.check(got.rstrip().endswith('$'), 'WSL: read_screen shows the prompt', ascii(got[-100:]))
                t.check(wait_until(lambda: user32.IsWindowEnabled(user32.GetDlgItem(panel, ID_SEND)), 20.0),
                        'WSL: answered at the end')
                failures += t.failures
    finally:
        server.shutdown()
        if not ubuntu_was_running:
            subprocess.run(['wsl.exe', '-t', 'Ubuntu'], capture_output=True)
    return failures


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
