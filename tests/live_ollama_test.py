# Live test of Ollama with Termi-nous's AI Assistant. Needs an Ollama server on 127.0.0.1:11434 with qwen2.5:0.5b and
# qwen3:0.6b pulled, run in Docker as container tnlive-ollama (the "stopped" part stops and restarts it):
#
#   docker run -d --name tnlive-ollama -p 127.0.0.1:11434:11434 ollama/ollama
#   docker exec tnlive-ollama ollama pull qwen2.5:0.5b
#   docker exec tnlive-ollama ollama pull qwen3:0.6b
#
# Parts (all by default):
#   chat     provider "local" with no server or model: finds Ollama by itself, two turns in the panel
#   list     AI Assistant Settings: List models fills in the server and lists both models
#   suggest  AI: Suggest a Command... answers with a command
#   think    qwen3:0.6b, a model that thinks: none of its thinking is shown
#   missing  a model Ollama hasn't pulled: the error says so and how to fetch it
#   stopped  the server stopped mid-answer, then a question while it is down, then started again
#   address  the server set by address: the first answer after the model is unloaded, then that address down
#
#   python tests\live_ollama_test.py [part ...]
import ctypes
import json
import subprocess
import sys
import time
import urllib.request
from ctypes import wintypes

import live_dialogs as dlg
from live_harness import Live, VK_CONTROL, VK_SHIFT, pane, user32

VK_X = 0x58
VK_P = 0x50
VK_RETURN = 0x0D
WM_COMMAND = 0x0111
WM_GETTEXT = 0x000D
WM_GETTEXTLENGTH = 0x000E
WM_SETTEXT = 0x000C
CB_GETCOUNT = 0x0146
CB_GETLBTEXT = 0x0148
CB_GETLBTEXTLEN = 0x0149
CB_GETCURSEL = 0x0147
BN_CLICKED = 0

ID_TRANSCRIPT, ID_INPUT, ID_SEND, ID_STATUS, ID_MODEL = 100, 101, 102, 109, 110
ID_PROVIDER, ID_MODEL_BOX, ID_LIST, ID_SERVER = 200, 201, 202, 206

CONTAINER = 'tnlive-ollama'
BASE = 'http://127.0.0.1:11434'

user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.IsWindowEnabled.restype = wintypes.BOOL
user32.IsWindowEnabled.argtypes = [wintypes.HWND]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]

EnumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)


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


def get_text(hwnd):
    n = user32.SendMessageW(hwnd, WM_GETTEXTLENGTH, 0, None)
    if n <= 0:
        return ''
    buf = ctypes.create_unicode_buffer(n + 1)
    user32.SendMessageW(hwnd, WM_GETTEXT, n + 1, buf)
    return buf.value


def set_text(hwnd, text):
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, ctypes.create_unicode_buffer(text))


def combo_items(box):
    items = []
    for i in range(user32.SendMessageW(box, CB_GETCOUNT, 0, None)):
        n = user32.SendMessageW(box, CB_GETLBTEXTLEN, i, None)
        buf = ctypes.create_unicode_buffer(max(n, 0) + 1)
        user32.SendMessageW(box, CB_GETLBTEXT, i, buf)
        items.append(buf.value)
    return items


def wait_until(cond, seconds=30.0, step=0.2):
    deadline = time.time() + seconds
    while time.time() < deadline:
        val = cond()
        if val:
            return val
        time.sleep(step)
    return cond()


def ollama_up():
    try:
        with urllib.request.urlopen(BASE + '/api/tags', timeout=3) as r:
            return [m['name'] for m in json.loads(r.read().decode('utf-8')).get('models', [])]
    except Exception:
        return None


def docker(*args):
    return subprocess.run(['docker'] + list(args), capture_output=True, text=True, timeout=120)


def palette(t, words):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.6)
    t.send_text(words)
    time.sleep(0.5)
    t.press(VK_RETURN, wait=1.0)


class Panel:
    def __init__(self, t):
        self.t = t
        t.press(VK_X, [VK_CONTROL, VK_SHIFT], 1.5)
        self.hwnd = wait_until(lambda: find_panel(t.hwnd), 5.0)
        t.check(bool(self.hwnd), 'the AI Assistant panel opened')
        if not self.hwnd:
            raise SystemExit(1)
        g = lambda i: user32.GetDlgItem(self.hwnd, i)
        self.transcript, self.input, self.send = g(ID_TRANSCRIPT), g(ID_INPUT), g(ID_SEND)
        self.status, self.model = g(ID_STATUS), g(ID_MODEL)

    def busy(self):
        return not user32.IsWindowEnabled(self.send)

    def ask(self, prompt, tag, seconds=180.0, during=None):
        """Sends `prompt`; `during(added)` is called while the answer comes. Returns (done, status, added text)."""
        before = len(get_text(self.transcript))
        set_text(self.input, prompt)
        user32.PostMessageW(self.hwnd, WM_COMMAND, (BN_CLICKED << 16) | ID_SEND, self.send)
        wait_until(self.busy, 5.0, 0.05)
        deadline = time.time() + seconds
        while self.busy() and time.time() < deadline:
            if during:
                during(get_text(self.transcript)[before:])
            time.sleep(0.25)
        time.sleep(0.4)
        self.t.shot(tag)
        return not self.busy(), get_text(self.status), get_text(self.transcript)[before:]


def answer_of(added):
    i = added.find('Local model')
    return added[i + len('Local model'):].strip() if i != -1 else ''


def part_chat():
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'assistant': {'provider': 'local'}}) as t:
        p = Panel(t)
        done, st, added = p.ask('Reply with just the single word: PONG', 'ollama-chat1')
        ans = answer_of(added)
        print('  status=%r model=%r answer=%r' % (st, get_text(p.model), ans[:200]))
        t.check(done and 'Not answered' not in st and ' - ' in st, 'turn 1 finished cleanly', 'status=%r' % st)
        t.check(any(m in get_text(p.model) or m in st for m in ('qwen2.5:0.5b', 'qwen3:0.6b')),
                'a model Ollama has was chosen by itself', 'model=%r status=%r' % (get_text(p.model), st))
        t.check('PONG' in ans.upper(), 'turn 1 answered', 'answer=%r' % ans[:200])
        done, st, added = p.ask('Now reply with just the word: OK', 'ollama-chat2')
        ans = answer_of(added)
        print('  status=%r answer=%r' % (st, ans[:200]))
        t.check(done and ' - ' in st and bool(ans), 'turn 2 answered in the same chat', 'status=%r' % st)
        return t.failures


def part_list():
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'assistant': {'provider': 'local'}}) as t:
        palette(t, 'AI Assistant Settings')
        found = wait_until(lambda: [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant Settings'], 6.0)
        t.check(bool(found), 'AI Assistant Settings opened')
        if not found:
            return t.failures + 1
        box = found[0][0]
        provider = user32.GetDlgItem(box, ID_PROVIDER)
        t.check(user32.SendMessageW(provider, CB_GETCURSEL, 0, None) == 2, 'the provider shown is Local')
        t.check(get_text(user32.GetDlgItem(box, ID_SERVER)) == '', 'no server is set yet')
        user32.PostMessageW(box, WM_COMMAND, (BN_CLICKED << 16) | ID_LIST, user32.GetDlgItem(box, ID_LIST))
        server = wait_until(lambda: get_text(user32.GetDlgItem(box, ID_SERVER)), 20.0)
        items = combo_items(user32.GetDlgItem(box, ID_MODEL_BOX))
        dlg.shot_window('ollama-list', box)
        boxes = dlg.message_boxes(t.proc.pid)
        print('  server=%r models=%r boxes=%r' % (server, items, [dlg.text_of(b) for b in boxes]))
        for b in boxes:
            dlg.dismiss_box(b)
        t.check('11434' in server, 'List models filled in Ollama\'s address', 'server=%r' % server)
        t.check('qwen2.5:0.5b' in items and 'qwen3:0.6b' in items, 'both pulled models are listed', repr(items))
        dlg.click_button(box, 'Cancel')
        t.check(wait_until(lambda: not user32.IsWindow(box), 5.0), 'the settings closed')
        return t.failures


def part_suggest():
    settings = {'assistant': {'provider': 'local', 'localModel': 'qwen2.5:0.5b'}}
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=settings) as t:
        palette(t, 'AI: Suggest a Command')
        found = wait_until(lambda: [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'Suggest a Command'], 6.0)
        t.check(bool(found), 'Suggest a Command opened')
        if not found:
            return t.failures + 1
        box = found[0][0]
        set_text(user32.GetDlgItem(box, 300), 'list the files in the current folder, newest first')
        dlg.click_button(box, 'Suggest')
        panel = wait_until(lambda: find_panel(t.hwnd), 6.0)
        t.check(bool(panel), 'the panel opened for the answer')
        if not panel:
            return t.failures
        send = user32.GetDlgItem(panel, ID_SEND)
        wait_until(lambda: not user32.IsWindowEnabled(send), 5.0, 0.05)
        wait_until(lambda: user32.IsWindowEnabled(send), 180.0, 0.25)
        time.sleep(0.5)
        t.shot('ollama-suggest')
        st = get_text(user32.GetDlgItem(panel, ID_STATUS))
        tr = get_text(user32.GetDlgItem(panel, ID_TRANSCRIPT))
        print('  status=%r\n  transcript=%r' % (st, tr[-600:]))
        t.check('Command for: list the files' in tr, 'the request is shown')
        t.check('Not answered' not in st and ' - ' in st, 'the suggestion finished cleanly', 'status=%r' % st)
        t.check('dir' in tr.lower() or 'get-childitem' in tr.lower() or 'ls' in tr.lower(),
                'a command to list files was suggested', tr[-300:])
        t.check('"command"' not in tr and '{' not in tr.split('Command for:')[-1],
                'the answer is shown as a command, not raw JSON', tr[-300:])
        return t.failures


def part_think():
    settings = {'assistant': {'provider': 'local', 'localModel': 'qwen3:0.6b'}}
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=settings) as t:
        p = Panel(t)
        seen = []
        done, st, added = p.ask('Reply with just the single word: PONG', 'ollama-think',
                                during=lambda a: seen.append(a))
        ans = answer_of(added)
        shown = ' '.join(seen) + added
        print('  status=%r answer=%r' % (st, ans[:300]))
        t.check(done and 'Not answered' not in st and 'qwen3:0.6b' in st, 'qwen3 answered', 'status=%r' % st)
        # (A sum is no good: with the chat's system prompt qwen3:0.6b often answers a sum as a PowerShell block.)
        t.check('PONG' in ans.upper(), 'the answer is shown', ans[:300])
        t.check('<think' not in shown and '</think' not in shown, 'no think tags were ever shown')
        t.check(len(ans) < 200, 'the thinking itself isn\'t shown (the answer is short)', '%d chars' % len(ans))
        return t.failures


def part_missing():
    settings = {'assistant': {'provider': 'local', 'localModel': 'tn-not-pulled:1b'}}
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=settings) as t:
        p = Panel(t)
        done, st, added = p.ask('hello', 'ollama-missing', seconds=30.0)
        print('  status=%r\n  added=%r' % (st, added[-500:]))
        both = st + ' ' + added
        t.check(done, 'the question ended')
        t.check('doesn\'t have that model' in both and 'ollama pull' in both,
                'the error says Ollama hasn\'t got the model and how to fetch it', both[-300:])
        t.check('404' in both, 'the HTTP status is shown')
        return t.failures


def part_stopped():
    settings = {'assistant': {'provider': 'local', 'localModel': 'qwen2.5:0.5b'}}
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=settings) as t:
            p = Panel(t)
            stopped = []

            def stop_when_streaming(added):
                if not stopped and len(answer_of(added)) > 40:
                    stopped.append(docker('stop', '-t', '0', CONTAINER).returncode)

            done, st, added = p.ask('Write 600 words about the history of the terminal emulator.', 'ollama-stopped',
                                    seconds=120.0, during=stop_when_streaming)
            print('  stopped=%r status=%r\n  tail=%r' % (stopped, st, added[-400:]))
            t.check(stopped == [0], 'the server was stopped while the answer streamed')
            t.check(done, 'the panel is usable again after the server went away', 'status=%r' % st)
            t.check('Not answered' in st and 'The server stopped answering partway' in added,
                    'the cut-off answer is reported in words', 'status=%r tail=%r' % (st, added[-200:]))
            t.check(user32.IsWindow(t.hwnd), 'Termi-nous is still running')

            done, st, added = p.ask('Are you there?', 'ollama-down', seconds=30.0)
            both = st + ' ' + added
            print('  status=%r\n  added=%r' % (st, added[-400:]))
            # No server is set, so all three local servers were tried.
            t.check(done and 'None of Ollama (127.0.0.1:11434), LM Studio' in both and 'Not answered' in st,
                    'a question while it is down says none of the local servers answered', both[-300:])

            docker('start', CONTAINER)
            t.check(bool(wait_until(ollama_up, 60.0, 1.0)), 'the server started again')
            done, st, added = p.ask('Reply with just the word: BACK', 'ollama-back')
            print('  status=%r answer=%r' % (st, answer_of(added)[:200]))
            t.check(done and ' - ' in st and 'BACK' in answer_of(added).upper(),
                    'the same chat works once it is back', 'status=%r' % st)
            return t.failures
    finally:
        if not ollama_up():
            docker('start', CONTAINER)
            wait_until(ollama_up, 60.0, 1.0)


def part_address():
    """The server set by its address, the model unloaded first so the first answer waits for it to load, then that
    address not answering."""
    settings = {'assistant': {'provider': 'local', 'localModel': 'qwen2.5:0.5b', 'localServer': BASE}}
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=settings) as t:
            r = docker('exec', CONTAINER, 'ollama', 'stop', 'qwen2.5:0.5b')
            ps = docker('exec', CONTAINER, 'ollama', 'ps').stdout
            t.check(r.returncode == 0 and 'qwen2.5' not in ps, 'the model was unloaded first', ps.strip())
            p = Panel(t)
            began = time.time()
            done, st, added = p.ask('Reply with just the single word: PONG', 'ollama-cold')
            print('  %.1f s status=%r answer=%r' % (time.time() - began, st, answer_of(added)[:200]))
            t.check(done and ' - ' in st and 'PONG' in answer_of(added).upper(),
                    'the first answer came once the model had loaded', 'status=%r' % st)
            t.check('qwen2.5' in docker('exec', CONTAINER, 'ollama', 'ps').stdout, 'Ollama loaded the model for it')

            t.check(docker('stop', '-t', '0', CONTAINER).returncode == 0, 'the server was stopped')
            done, st, added = p.ask('Are you there?', 'ollama-address-down', seconds=30.0)
            both = st + ' ' + added
            print('  status=%r\n  added=%r' % (st, added[-400:]))
            t.check(done and 'Nothing answered at http://127.0.0.1:11434' in both and 'None of Ollama' not in both,
                    'with an address set, it says nothing answered at that address', both[-300:])
            return t.failures
    finally:
        if not ollama_up():
            docker('start', CONTAINER)
            wait_until(ollama_up, 60.0, 1.0)


PARTS = {'chat': part_chat, 'list': part_list, 'suggest': part_suggest, 'think': part_think,
         'missing': part_missing, 'stopped': part_stopped, 'address': part_address}


def main():
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    models = ollama_up()
    if models is None or 'qwen2.5:0.5b' not in models or 'qwen3:0.6b' not in models:
        print('Needs Ollama on %s with qwen2.5:0.5b and qwen3:0.6b (has %r)' % (BASE, models))
        return 2
    failures = 0
    for name in sys.argv[1:] or list(PARTS):
        print('== ' + name, flush=True)
        failures += PARTS[name]() or 0
    print('TOTAL FAILURES: %d' % failures)
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
