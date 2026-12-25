# Live test of the AI Assistant keeping a chat for each terminal, in the running program (see live_harness.py).
#
# Two Command Prompt tabs and a fake local model server (OpenAI-style, on 127.0.0.1):
#   1. In tab 1 the panel opens (Ctrl+Shift+X); a question there (CHAT-ONE) gets a slow answer, and before it ends the
#      user switches to tab 2 (Ctrl+Tab): the panel goes away with tab 1, as tab 2 has no chat yet.
#   2. In tab 2 the panel opens empty (none of tab 1's chat); a question there (CHAT-TWO) is answered there.
#   3. Back in tab 1: the panel is there again with tab 1's chat, and its slow answer finished while tab 2 was shown.
#   4. Back in tab 2: its own chat; and text typed in tab 1's question box is still there in tab 1.
#   5. Closing tab 2's panel (Esc) and going to tab 1 and back: tab 1's panel shows, tab 2's stays closed.
#   6. A command the model runs in tab 1 waits, while tab 2 is shown, without asking there; going to tab 1 asks.
# Keys and messages are posted to Termi-nous's windows on DISPLAY1; nothing is typed for real.
#
#   python tests\live_assistant_per_terminal_test.py
import ctypes
import json
import threading
import time
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import live_dialogs as dlg
from live_harness import Live, VK_CONTROL, VK_SHIFT, VK_TAB, pane, user32

VK_X, VK_ESCAPE = 0x58, 0x1B
WM_COMMAND, WM_SETTEXT, WM_GETTEXT, WM_GETTEXTLENGTH, BM_CLICK, BM_GETCHECK = 0x0111, 0x000C, 0x000D, 0x000E, 0x00F5, 0x00F0
TDM_CLICK_BUTTON = 0x0400 + 102
ID_INPUT, ID_SEND, ID_TRANSCRIPT, ID_GRANT = 101, 102, 100, 111
RUN, DONT = 100, 101

user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.IsWindowEnabled.argtypes = [wintypes.HWND]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
EnumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)

posts = []
lock = threading.Lock()


def sse(handler, events, delay=0.0):
    handler.send_response(200)
    handler.send_header('Content-Type', 'text/event-stream')
    handler.send_header('Cache-Control', 'no-cache')
    handler.end_headers()
    for e in events:
        handler.wfile.write(('data: ' + (e if isinstance(e, str) else json.dumps(e)) + '\n\n').encode('utf-8'))
        handler.wfile.flush()
        time.sleep(delay)


def say(text):
    return [{'choices': [{'index': 0, 'delta': {'role': 'assistant', 'content': text}}]},
            {'choices': [{'index': 0, 'delta': {}, 'finish_reason': 'stop'}]}, '[DONE]']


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
        last_user = next((str(m.get('content')) for m in reversed(messages) if m.get('role') == 'user'), '')
        if messages and messages[-1].get('role') == 'tool':
            sse(self, say('RUN-DONE.'))
        elif 'CHAT-ONE' in last_user:
            # Slow: a word every half second, for about 6 seconds.
            words = ('Answer for ONE: ' + 'slowly ' * 10 + 'ONE-END').split(' ')
            events = [{'choices': [{'index': 0, 'delta': {'role': 'assistant', 'content': w + ' '}}]} for w in words]
            sse(self, events + [{'choices': [{'index': 0, 'delta': {}, 'finish_reason': 'stop'}]}, '[DONE]'], 0.5)
        elif 'CHAT-TWO' in last_user:
            sse(self, say('Answer for TWO: TWO-END'))
        elif 'RUN-ONE' in last_user and body.get('tools'):
            call = {'index': 0, 'id': 'call_1', 'type': 'function',
                    'function': {'name': 'run_command', 'arguments': json.dumps({'command': 'echo ran-in-one', 'why': 'test'})}}
            time.sleep(1.5)  # time to switch to tab 2 before the question would come
            sse(self, [{'choices': [{'index': 0, 'delta': {'role': 'assistant', 'tool_calls': [call]}}]},
                       {'choices': [{'index': 0, 'delta': {}, 'finish_reason': 'tool_calls'}]}, '[DONE]'])
        else:
            sse(self, say('Something else.'))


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
        user32.GetClassNameW(ctypes.c_void_p(h), name, 64)
        if name.value == 'TermiNousAssistantPanel':
            found.append(h)
        return True

    user32.EnumChildWindows(ctypes.c_void_p(parent), EnumProc(each), None)
    return found[0] if found else 0


def text_of(h):
    n = user32.SendMessageW(h, WM_GETTEXTLENGTH, 0, None)
    buf = ctypes.create_unicode_buffer(n + 2)
    user32.SendMessageW(h, WM_GETTEXT, n + 1, ctypes.cast(buf, ctypes.c_void_p).value)
    return buf.value


def main():
    server = ThreadingHTTPServer(('127.0.0.1', 0), Fake)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = 'http://127.0.0.1:%d' % server.server_address[1]
    settings = {'assistant': {'provider': 'local', 'localServer': url, 'localModel': 'fake-model'}}
    try:
        with Live(tabs=[pane('Command Prompt'), pane('Command Prompt')], start_wait=5, settings=settings) as t:
            shown = lambda: panel and user32.IsWindowVisible(panel)
            item = lambda i: user32.GetDlgItem(panel, i)
            chat = lambda: text_of(item(ID_TRANSCRIPT))

            def ask(text):
                user32.SendMessageW(item(ID_INPUT), WM_SETTEXT, 0, ctypes.cast(ctypes.create_unicode_buffer(text), ctypes.c_void_p).value)
                user32.PostMessageW(panel, WM_COMMAND, ID_SEND, item(ID_SEND))

            def go_to_other_tab():
                t.press(VK_TAB, [VK_CONTROL], 1.0)
                time.sleep(0.5)  # the panel follows within 150 ms

            # 1. Tab 1: open, ask, switch away while the answer comes.
            t.press(VK_X, [VK_CONTROL, VK_SHIFT], 1.5)
            panel = wait_until(lambda: find_panel(t.hwnd), 6.0)
            t.check(bool(panel) and shown(), '1: the panel opened in tab 1')
            if not panel:
                return t.failures
            ask('CHAT-ONE please')
            t.check(wait_until(lambda: 'Answer for ONE' in chat(), 10.0), '1: tab 1\'s answer started', ascii(chat()[-200:]))
            go_to_other_tab()
            t.check(not shown(), '1: in tab 2 (no chat yet) the panel is hidden')

            # 2. Tab 2: its own, empty chat.
            t.press(VK_X, [VK_CONTROL, VK_SHIFT], 1.5)
            t.check(shown() and 'CHAT-ONE' not in chat() and 'ONE' not in chat(), '2: tab 2\'s panel opens with an empty chat',
                    ascii(chat()[-200:]))
            ask('CHAT-TWO please')
            t.check(wait_until(lambda: 'TWO-END' in chat(), 10.0), '2: tab 2 answered in its own chat', ascii(chat()[-200:]))
            t.check('ONE' not in chat(), '2: nothing of tab 1\'s answer arrived in tab 2\'s chat', ascii(chat()[-300:]))
            t.shot('assistant-per-terminal-two')
            time.sleep(4.0)  # tab 1's slow answer ends meanwhile

            # 3. Back in tab 1: its chat, finished while hidden.
            go_to_other_tab()
            t.check(shown() and 'CHAT-ONE' in chat() and 'TWO' not in chat(), '3: back in tab 1, its own chat',
                    ascii(chat()[-300:]))
            t.check(wait_until(lambda: 'ONE-END' in chat(), 6.0), '3: its answer finished while tab 2 was shown', ascii(chat()[-200:]))
            t.check(wait_until(lambda: user32.IsWindowEnabled(item(ID_SEND)), 4.0), '3: tab 1 is ready for the next question')
            t.shot('assistant-per-terminal-one')

            # 4. A draft in tab 1 stays with tab 1.
            user32.SendMessageW(item(ID_INPUT), WM_SETTEXT, 0, ctypes.cast(ctypes.create_unicode_buffer('draft for one'), ctypes.c_void_p).value)
            go_to_other_tab()
            t.check(shown() and 'TWO-END' in chat() and 'ONE' not in chat() and text_of(item(ID_INPUT)) == '',
                    '4: tab 2 has its chat and an empty question box', repr(text_of(item(ID_INPUT))))
            go_to_other_tab()
            t.check(text_of(item(ID_INPUT)) == 'draft for one', '4: tab 1\'s typed question is still there', repr(text_of(item(ID_INPUT))))

            # 5. Closing tab 2's panel leaves tab 1's open.
            go_to_other_tab()
            user32.PostMessageW(panel, WM_COMMAND, 2, 0)  # IDCANCEL, as Esc in the panel
            time.sleep(0.6)
            t.check(not shown(), '5: tab 2\'s panel closed')
            go_to_other_tab()
            t.check(shown(), '5: tab 1\'s panel is still open')
            go_to_other_tab()
            t.check(not shown(), '5: tab 2\'s stays closed')

            # 6. A command in tab 1 waits while tab 2 is shown, and asks in tab 1.
            go_to_other_tab()
            user32.PostMessageW(item(ID_GRANT), BM_CLICK, 0, 0)
            t.check(wait_until(lambda: user32.SendMessageW(item(ID_GRANT), BM_GETCHECK, 0, None) == 1, 4.0), '6: tab 1 granted')
            ask('RUN-ONE please')
            time.sleep(0.3)
            go_to_other_tab()
            time.sleep(3.0)
            asked = [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant']
            t.check(not asked, '6: while tab 2 is shown, nothing asks', repr(asked))
            t.shot('assistant-per-terminal-waiting')  # the banner names tab 1's session
            go_to_other_tab()
            box = wait_until(lambda: [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant'], 6.0)
            t.check(bool(box), '6: back in tab 1, the question comes')
            if box:
                time.sleep(1.2)
                user32.SendMessageW(box[0][0], TDM_CLICK_BUTTON, DONT, None)
            t.check(wait_until(lambda: 'RUN-DONE' in chat(), 10.0), '6: declined, and the model answered after', ascii(chat()[-200:]))
            return t.failures
    finally:
        server.shutdown()


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
