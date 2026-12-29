# Live test of the AI Assistant pressing keys and reading the screen (send_keys, read_screen) in a session the user
# granted, in the running program (see live_harness.py).
#
# A fake local model server (OpenAI-style, on 127.0.0.1) plays a model that calls the tools in turn, in a Command
# Prompt:
#
#   1. types `set /p TNX=Your name? ` and Enter (approved): the screen it gets back shows the question waiting;
#   2. answers it (Ada) and echoes the variable (approved);
#   3. starts `ping -t 127.0.0.1` (approved), which runs on;
#   4. presses Ctrl+C (approved), which stops it;
#   5. reads the screen;
#   6. types a risky command: asked even so, and declined, so nothing is typed;
#   7. names a key that doesn't exist: refused without asking;
#   8. reads the screen again: nothing of the declined command is on it;
#   then answers in text.
#
# Each tool's result is read from the request that follows it. Keys to Termi-nous are posted; nothing is typed for real.
#
#   python tests\live_assistant_keys_test.py
import ctypes
import json
import os
import shutil
import threading
import time
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import live_dialogs as dlg
from live_harness import Live, VK_CONTROL, VK_SHIFT, pane, user32

BASE = os.path.join(os.environ['TEMP'], 'tn-live', 'ai-keys')
VK_X = 0x58
WM_COMMAND, WM_SETTEXT, BM_CLICK, BM_GETCHECK = 0x0111, 0x000C, 0x00F5, 0x00F0
TDM_CLICK_BUTTON, TDM_CLICK_VERIFICATION = 0x0400 + 102, 0x0400 + 113
BN_CLICKED = 0
ID_INPUT, ID_SEND, ID_GRANT = 101, 102, 111
PRESS, DONT = 100, 101  # the approval's buttons

user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.IsWindowEnabled.restype = wintypes.BOOL
user32.IsWindowEnabled.argtypes = [wintypes.HWND]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
EnumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)

RISKY = 'rmdir /s /q C:\\tn-live-nothing-here'
STEPS = [
    ('send_keys', {'keys': [{'text': 'set /p TNX=Your name? '}, {'key': 'Enter'}], 'why': 'Ask a question.', 'wait': 3}),
    ('send_keys', {'keys': [{'text': 'Ada'}, {'key': 'Enter'}, {'text': 'echo got-%TNX%-done'}, {'key': 'Enter'}],
                   'why': 'Answer it.'}),
    ('send_keys', {'keys': [{'text': 'ping -t 127.0.0.1'}, {'key': 'Enter'}], 'why': 'Start a ping.', 'wait': 3}),
    ('send_keys', {'keys': [{'key': 'Ctrl+C'}], 'why': 'Stop it.'}),
    ('read_screen', {}),
    ('send_keys', {'keys': [{'text': RISKY}], 'why': 'Tidy up.'}),
    ('send_keys', {'keys': [{'key': 'Hyper+Q'}], 'why': 'A key that does not exist.'}),
    ('read_screen', {}),
]

# --- The fake model server ---------------------------------------------------------------------------------------------
posts = []  # request bodies (parsed), in order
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
        started = any(m.get('role') == 'user' and 'KEYS-TEST' in str(m.get('content')) for m in messages)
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
    """The tools' results so far, from the latest request: {call id: content}."""
    with lock:
        last = posts[-1] if posts else {}
    return {m.get('tool_call_id'): str(m.get('content')) for m in last.get('messages') or [] if m.get('role') == 'tool'}


# --- The panel ---------------------------------------------------------------------------------------------------------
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


def main():
    shutil.rmtree(BASE, ignore_errors=True)
    os.makedirs(BASE)
    server = ThreadingHTTPServer(('127.0.0.1', 0), Fake)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = 'http://127.0.0.1:%d' % server.server_address[1]
    settings = {'assistant': {'provider': 'local', 'localServer': url, 'localModel': 'fake-model'}}
    log = os.path.join(os.environ['APPDATA'], 'Termi-nous', 'assistant.log')
    log_before = os.path.getsize(log) if os.path.exists(log) else 0
    failures = 0
    try:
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

            def approval(seconds=20.0):
                found = wait_until(lambda: [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant'], seconds)
                return found[0][0] if found else 0

            user32.SendMessageW(item(ID_INPUT), WM_SETTEXT, 0, ctypes.create_unicode_buffer('KEYS-TEST please'))
            user32.PostMessageW(panel, WM_COMMAND, (BN_CLICKED << 16) | ID_SEND, item(ID_SEND))

            # 1: asked, approved.
            box = approval()
            t.check(bool(box), '1: asked before pressing keys')
            if box:
                t.shot('assistant-keys-ask')
                time.sleep(1.2)  # "Press them" can't be chosen for the first moment
                user32.SendMessageW(box, TDM_CLICK_BUTTON, PRESS, None)
            got = wait_until(lambda: results().get('call_1'), 20.0) or ''
            t.check('Your name?' in got, '1: the screen sent back shows the question waiting', ascii(got[-200:]))

            # 2: asked again, approved.
            box = approval()
            t.check(bool(box), '2: asked again')
            if box:
                time.sleep(1.2)
                user32.SendMessageW(box, TDM_CLICK_BUTTON, PRESS, None)
            got = wait_until(lambda: results().get('call_2'), 20.0) or ''
            t.check('got-Ada-done' in got, '2: the answer was typed and echoed', ascii(got[-200:]))

            # 3 and 4: asked each time; the ping runs on, Ctrl+C stops it.
            def approve(what):
                box = approval()
                t.check(bool(box), what)
                if box:
                    time.sleep(1.2)
                    user32.SendMessageW(box, TDM_CLICK_BUTTON, PRESS, None)

            approve('3: asked again')
            got = wait_until(lambda: results().get('call_3'), 20.0) or ''
            t.check('Reply from 127.0.0.1' in got or 'Pinging' in got, '3: ping started',
                    ascii(got[-200:]))
            approve('4: asked even for Ctrl+C')
            got = wait_until(lambda: results().get('call_4'), 20.0) or ''
            t.check('Control-C' in got or 'Ping statistics' in got, '4: Ctrl+C stopped it',
                    ascii(got[-300:]))

            # 5: the screen read.
            got = wait_until(lambda: results().get('call_5'), 20.0) or ''
            t.check('got-Ada-done' in got and ('Control-C' in got or 'Ping statistics' in got),
                    '5: read_screen sent the screen back', ascii(got[-200:]))

            # 6: risky: asked, and declined.
            box = approval()
            t.check(bool(box), '6: a risky command is asked about')
            if box:
                t.shot('assistant-keys-risky')
                time.sleep(1.2)
                user32.SendMessageW(box, TDM_CLICK_BUTTON, DONT, None)
            got = wait_until(lambda: results().get('call_6'), 20.0) or ''
            t.check('declined' in got, '6: declined, and the model told so', ascii(got))

            # 7: a key that doesn't exist: refused, no question.
            got = wait_until(lambda: results().get('call_7'), 20.0) or ''
            t.check('Hyper+Q' in got and not [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant'],
                    '7: an unknown key is refused without asking', ascii(got))

            t.check(wait_until(lambda: user32.IsWindowEnabled(item(ID_SEND)), 20.0), 'it answered at the end')
            time.sleep(0.5)
            t.shot('assistant-keys-done')
            final = results().get('call_8', '')
            t.check('got-Ada-done' in final and 'rmdir' not in final, '8: the declined command was never typed',
                    ascii(final[-200:]))

            with open(log, 'rb') as f:
                f.seek(log_before)
                logged = f.read().decode('utf-8', 'replace')
            t.check('\tpressed\t' in logged and '\tpressed (not asked)\t' not in logged and '\tdeclined keys\t' in logged,
                    'assistant.log has the keys pressed and declined, none unasked', ascii(logged[-400:]))
            failures = t.failures
    finally:
        server.shutdown()
        shutil.rmtree(BASE, ignore_errors=True)
    return failures


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
