# Live test of the AI Assistant keeping a chat for each pane of a split tab, in the running program (see
# live_harness.py). One tab split side by side into two Command Prompt panes, and the stand-in model of
# live_assistant_per_terminal_test.py:
#   1. In the left pane the panel opens (Ctrl+Shift+X); a question (CHAT-ONE) gets a slow answer, and before it ends the
#      right pane is chosen (Ctrl+Shift+O): the panel goes away, as the right pane has no chat yet.
#   2. In the right pane the panel opens empty; a question (CHAT-TWO) is answered there.
#   3. Back in the left pane: its own chat, its answer finished meanwhile.
#   4. A command the model runs in the left pane waits while the right pane has the focus, and asks back in the left.
#   5. The right pane, with its chat, is closed (Ctrl+Shift+W): the left pane's chat is shown and still answers.
# Keys and messages are posted to Termi-nous's windows on DISPLAY1; nothing is typed for real.
#
#   python tests\live_assistant_split_panes_test.py
import ctypes
import threading
import time
from http.server import ThreadingHTTPServer

import live_dialogs as dlg
from live_assistant_per_terminal_test import (BM_CLICK, BM_GETCHECK, DONT, ID_GRANT, ID_INPUT, ID_SEND, ID_TRANSCRIPT,
                                              WM_COMMAND, WM_SETTEXT, TDM_CLICK_BUTTON, Fake, find_panel, text_of,
                                              wait_until)
from live_harness import HERE, Live, VK_CONTROL, VK_SHIFT, user32

VK_X, VK_O, VK_W = 0x58, 0x4F, 0x57


def split_tab():
    leaf = {'type': 'pane', 'profile': 'Command Prompt', 'cwd': HERE}
    return {'title': '', 'category': 'local', 'broadcast': False,
            'tree': {'type': 'split', 'axis': 'horizontal', 'ratio': 0.5, 'first': leaf, 'second': dict(leaf)}}


def main():
    server = ThreadingHTTPServer(('127.0.0.1', 0), Fake)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = 'http://127.0.0.1:%d' % server.server_address[1]
    settings = {'assistant': {'provider': 'local', 'localServer': url, 'localModel': 'fake-model'}}
    try:
        with Live(tabs=[split_tab()], start_wait=5, settings=settings) as t:
            panel = 0
            shown = lambda: bool(panel) and bool(user32.IsWindowVisible(panel))
            item = lambda i: user32.GetDlgItem(panel, i)
            chat = lambda: text_of(item(ID_TRANSCRIPT))

            def ask(text):
                user32.SendMessageW(item(ID_INPUT), WM_SETTEXT, 0, ctypes.cast(ctypes.create_unicode_buffer(text), ctypes.c_void_p).value)
                user32.PostMessageW(panel, WM_COMMAND, ID_SEND, item(ID_SEND))

            def other_pane():
                t.press(VK_O, [VK_CONTROL, VK_SHIFT], 1.0)
                time.sleep(0.5)  # the panel follows within 150 ms

            def asking():
                return [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant']

            # 1. The left pane (focused at start): open, ask, go to the right pane while the answer comes.
            t.press(VK_X, [VK_CONTROL, VK_SHIFT], 1.5)
            panel = wait_until(lambda: find_panel(t.hwnd), 6.0)
            t.check(shown(), '1: the panel opened beside the left pane')
            if not panel:
                return t.failures
            ask('CHAT-ONE please')
            t.check(wait_until(lambda: 'Answer for ONE' in chat(), 10.0), '1: the left pane\'s answer started', ascii(chat()[-200:]))
            other_pane()
            t.check(not shown(), '1: in the right pane (no chat yet) the panel is hidden')

            # 2. The right pane: its own, empty chat.
            t.press(VK_X, [VK_CONTROL, VK_SHIFT], 1.5)
            t.check(shown() and 'ONE' not in chat(), '2: the right pane\'s panel opens with an empty chat', ascii(chat()[-200:]))
            ask('CHAT-TWO please')
            t.check(wait_until(lambda: 'TWO-END' in chat(), 10.0), '2: the right pane answered in its own chat', ascii(chat()[-200:]))
            t.check('ONE' not in chat(), '2: nothing of the left pane\'s answer arrived here', ascii(chat()[-300:]))
            t.shot('assistant-split-right')
            time.sleep(4.0)  # the left pane's slow answer ends meanwhile

            # 3. Back in the left pane: its chat, finished while hidden.
            other_pane()
            t.check(shown() and 'CHAT-ONE' in chat() and 'TWO' not in chat(), '3: back in the left pane, its own chat',
                    ascii(chat()[-300:]))
            t.check(wait_until(lambda: 'ONE-END' in chat(), 6.0), '3: its answer finished while the right pane had the focus',
                    ascii(chat()[-200:]))
            t.check(wait_until(lambda: user32.IsWindowEnabled(item(ID_SEND)), 4.0), '3: ready for the next question')
            t.shot('assistant-split-left')

            # 4. A command in the left pane waits while the right pane has the focus, and asks back in the left.
            user32.PostMessageW(item(ID_GRANT), BM_CLICK, 0, 0)
            t.check(wait_until(lambda: user32.SendMessageW(item(ID_GRANT), BM_GETCHECK, 0, None) == 1, 4.0), '4: the left pane granted')
            ask('RUN-ONE please')
            time.sleep(0.3)
            other_pane()
            time.sleep(3.0)
            t.check(not asking() and shown() and 'TWO-END' in chat(), '4: in the right pane its chat shows and nothing asks',
                    repr(asking()))
            t.shot('assistant-split-waiting')
            other_pane()
            box = wait_until(asking, 6.0)
            t.check(bool(box), '4: back in the left pane, the question comes')
            if box:
                time.sleep(1.2)
                user32.SendMessageW(box[0][0], TDM_CLICK_BUTTON, DONT, None)
            t.check(wait_until(lambda: 'RUN-DONE' in chat(), 10.0), '4: declined, and the model answered after', ascii(chat()[-200:]))

            # 5. Closing the right pane, with its chat: the left pane's chat stays and still works.
            other_pane()
            t.check(shown() and 'TWO-END' in chat(), '5: the right pane\'s chat is shown before closing it')
            t.press(VK_W, [VK_CONTROL, VK_SHIFT], 2.0)
            time.sleep(1.0)
            closing = asking() or [d for d in dlg.dialogs_of(t.proc.pid)]
            t.check(not closing, '5: the pane closed without a question', repr(closing))
            t.check(wait_until(lambda: shown() and 'CHAT-ONE' in chat() and 'TWO' not in chat(), 4.0),
                    '5: the left pane, now alone, shows its own chat', ascii(chat()[-300:]))
            user32.PostMessageW(item(ID_GRANT), BM_CLICK, 0, 0)  # take the grant back, so the next answer is plain
            time.sleep(0.5)
            ask('CHAT-TWO again')
            t.check(wait_until(lambda: chat().count('TWO-END') == 1, 10.0), '5: the left pane\'s chat still answers',
                    ascii(chat()[-200:]))
            t.shot('assistant-split-closed')
            return t.failures
    finally:
        server.shutdown()


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
