# Live test that no secret from a shared terminal reaches the AI Assistant's provider (see live_harness.py).
#
# A fake local model server (OpenAI-style, on 127.0.0.1) records every request Termi-nous makes to it. A Command Prompt
# whose folder has a GitHub token in its name prints secrets of each kind the "save as text with secrets masked"
# command masks (a GitHub token, a GitLab token, a --password option, a PASSWORD= setting, a password in a URL and a
# private key block), then the assistant is given the session in each way it can be:
#
#   chat     a question with "Include the session's output" ticked (the screen)
#   explain  AI: Explain the Last Command's Output (the last command and its output)
#   run      the session granted, the model asks to run a command that prints the secrets, approved: its output goes
#            back as the tool's result
#
# Every request body is then checked: none of the secrets is in it (the folder's token goes with each request's
# instructions), and [REDACTED] is, where terminal text was sent. Keys are posted; nothing is typed for real.
#
#   python tests\live_assistant_secrets_test.py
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

TOKEN = 'ghp_0123456789abcdefghijABCDEFGHIJ0123'
FOLDER_TOKEN = 'ghp_9876543210ZYXWVUTSRQzyxwvutsrq9876'
SECRETS = [TOKEN, FOLDER_TOKEN, 'glpat-abcdefghij0123456789', 'hunter2', 's3cr3t', 'pa55word', 'b3BlbnNzaC1rZXkt']
BASE = os.path.join(os.environ['TEMP'], 'tn-live', 'ai-secrets')
FOLDER = os.path.join(BASE, 'work-' + FOLDER_TOKEN)
SECRETS_FILE = 'secrets.txt'
SECRETS_TEXT = (TOKEN + '\n'
                'GITLAB=glpat-abcdefghij0123456789\n'
                'mysql -u root --password=hunter2 shop\n'
                'DB_PASSWORD=s3cr3t!\n'
                'git clone https://me:pa55word@example.com/r.git\n'
                '-----BEGIN OPENSSH PRIVATE KEY-----\nb3BlbnNzaC1rZXktdjEAAAAABG5vbmU\n-----END OPENSSH PRIVATE KEY-----\n'
                'Done, nothing secret here\n')

VK_X, VK_P, VK_RETURN = 0x58, 0x50, 0x0D
WM_COMMAND, WM_SETTEXT, BM_SETCHECK, BM_CLICK = 0x0111, 0x000C, 0x00F1, 0x00F5
TDM_CLICK_BUTTON = 0x0400 + 102
BN_CLICKED = 0
ID_TRANSCRIPT, ID_INPUT, ID_SEND, ID_CONTEXT, ID_GRANT = 100, 101, 102, 108, 111
RUN_IT = 100  # the approval's "Run it" button

user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.IsWindowEnabled.restype = wintypes.BOOL
user32.IsWindowEnabled.argtypes = [wintypes.HWND]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
EnumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)

# --- The fake model server ---------------------------------------------------------------------------------------------
requests = []  # (path, body text) of each request, in order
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
        with lock:
            requests.append((self.path, ''))
        body = json.dumps({'object': 'list', 'data': [{'id': 'fake-model', 'object': 'model'}]}).encode('utf-8')
        self.send_response(200)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        n = int(self.headers.get('Content-Length') or 0)
        text = self.rfile.read(n).decode('utf-8', 'replace')
        with lock:
            requests.append((self.path, text))
        try:
            body = json.loads(text)
        except ValueError:
            body = {}
        messages = body.get('messages') or []
        last = messages[-1] if messages else {}
        content = last.get('content') if isinstance(last.get('content'), str) else ''
        wants_run = body.get('tools') and last.get('role') == 'user' and 'RUN-IT' in content
        if wants_run:
            args = json.dumps({'command': 'type ' + SECRETS_FILE, 'why': 'To read the file.'})
            sse(self, [{'choices': [{'index': 0, 'delta': {'role': 'assistant', 'tool_calls': [
                {'index': 0, 'id': 'call_1', 'type': 'function', 'function': {'name': 'run_command', 'arguments': args}}]}}]},
                {'choices': [{'index': 0, 'delta': {}, 'finish_reason': 'tool_calls'}]}, '[DONE]'])
            return
        sse(self, [{'choices': [{'index': 0, 'delta': {'role': 'assistant', 'content': 'OK, noted.'}}]},
                   {'choices': [{'index': 0, 'delta': {}, 'finish_reason': 'stop'}]}, '[DONE]'])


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


def posts():
    with lock:
        return [b for p, b in requests if p.endswith('/chat/completions')]


def wait_posts(count, seconds=30.0):
    return wait_until(lambda: len(posts()) >= count, seconds)


def idle(panel):
    return user32.IsWindowEnabled(user32.GetDlgItem(panel, ID_SEND))


def leaks(body):
    return [s for s in SECRETS if s in body]


def main():
    shutil.rmtree(BASE, ignore_errors=True)
    os.makedirs(FOLDER)
    with open(os.path.join(FOLDER, SECRETS_FILE), 'w', newline='\r\n') as f:
        f.write(SECRETS_TEXT)
    server = ThreadingHTTPServer(('127.0.0.1', 0), Fake)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = 'http://127.0.0.1:%d' % server.server_address[1]
    settings = {'assistant': {'provider': 'local', 'localServer': url, 'localModel': 'fake-model'}}
    failures = 0
    try:
        with Live(tabs=[pane('Command Prompt', cwd=FOLDER)], start_wait=5, settings=settings) as t:
            t.run('type ' + SECRETS_FILE, wait=2.0)
            t.press(VK_X, [VK_CONTROL, VK_SHIFT], 1.5)
            panel = wait_until(lambda: find_panel(t.hwnd), 6.0)
            t.check(bool(panel), 'the AI Assistant panel opened')
            if not panel:
                return t.failures + 1
            item = lambda i: user32.GetDlgItem(panel, i)

            # chat: a question with the session's output ticked.
            user32.SendMessageW(item(ID_CONTEXT), BM_SETCHECK, 1, None)
            user32.SendMessageW(item(ID_INPUT), WM_SETTEXT, 0, ctypes.create_unicode_buffer('What is on my screen?'))
            user32.PostMessageW(panel, WM_COMMAND, (BN_CLICKED << 16) | ID_SEND, item(ID_SEND))
            t.check(wait_posts(1) and wait_until(lambda: idle(panel), 20.0), 'chat: the question was sent and answered')
            user32.SendMessageW(item(ID_CONTEXT), BM_SETCHECK, 0, None)
            chat = posts()[0] if posts() else ''
            t.check('[REDACTED' in chat and 'Done, nothing secret here' in chat,
                    'chat: the screen went, with its secrets masked')
            t.check(not leaks(chat), 'chat: no secret in the request', repr(leaks(chat)))
            t.check('work-' in chat, 'chat: the session\'s folder is named in the instructions')

            # explain: the last command and its output.
            t.run('type ' + SECRETS_FILE, wait=2.0)
            before = len(posts())
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.6)
            t.send_text("AI: Explain the Last Command's Output")
            time.sleep(0.5)
            t.press(VK_RETURN, wait=1.0)
            t.check(wait_posts(before + 1) and wait_until(lambda: idle(panel), 20.0), 'explain: it was sent and answered')
            explain = posts()[before] if len(posts()) > before else ''
            t.check('[REDACTED' in explain and 'Done, nothing secret here' in explain,
                    'explain: the output went, with its secrets masked')
            t.check(not leaks(explain), 'explain: no secret in the request', repr(leaks(explain)))

            # run: the session granted; the model runs a command that prints the secrets.
            user32.PostMessageW(item(ID_GRANT), BM_CLICK, 0, 0)
            t.check(wait_until(lambda: user32.SendMessageW(item(ID_GRANT), 0x00F0, 0, None) == 1, 4.0),
                    'run: the session was granted')
            before = len(posts())
            user32.SendMessageW(item(ID_INPUT), WM_SETTEXT, 0, ctypes.create_unicode_buffer('RUN-IT please'))
            user32.PostMessageW(panel, WM_COMMAND, (BN_CLICKED << 16) | ID_SEND, item(ID_SEND))
            ask = wait_until(lambda: [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant'], 20.0)
            t.check(bool(ask), 'run: the approval came up')
            if ask:
                time.sleep(1.2)  # "Run it" can't be chosen for the first moment
                user32.SendMessageW(ask[0][0], TDM_CLICK_BUTTON, RUN_IT, None)
            t.check(wait_posts(before + 2, 40.0) and wait_until(lambda: idle(panel), 30.0),
                    'run: the result went back and was answered')
            result = posts()[before + 1] if len(posts()) > before + 1 else ''
            t.check('"role":"tool"' in result.replace(' ', '') and '[REDACTED' in result and
                    'Done, nothing secret here' in result, 'run: the output went back, with its secrets masked')
            t.check(not leaks(result), 'run: no secret in the tool\'s result', repr(leaks(result)))
            t.shot('assistant-secrets')

            everything = posts()
            bad = [i for i, b in enumerate(everything) if leaks(b)]
            t.check(everything and not bad, 'no secret in any of the %d requests' % len(everything),
                    'requests with secrets: %r' % bad)
            failures = t.failures
    finally:
        server.shutdown()
        shutil.rmtree(BASE, ignore_errors=True)
    return failures


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
