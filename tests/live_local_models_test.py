# Live test of local models in the AI Agents tab and the AI Assistant (see live_harness.py):
#
#   ollama     a stand-in Ollama (fake_ollama.exe as ollama.exe, first on the PATH) with three models in a manifests
#              folder (OLLAMA_MODELS): the AI Agents page in Settings lists each, and opening one runs `ollama run
#              <model>` in a terminal, which takes what is typed. In the Command Lines and Flags window, flags for
#              Ollama's models go on each of their command lines, one model's own command line replaces its own, and
#              "Use default" puts it back; what is saved is used when a model is opened.
#   webpage    an ordinary web server on llama.cpp's port (8080), and no model server: the AI Assistant, looking for a
#              local server, says none answered rather than taking the web page for one.
#   server     llama.cpp's server for a real model (the first .gguf found, or the one whose name has TN_LLAMA_MODEL in
#              it), opened from the AI Agents tab: it starts on 127.0.0.1:8080, and the AI Assistant, with no server
#              address set, finds it and gets an answer.
#   chat       llama.cpp's chat (llama-cli) for the same model in a terminal: a question typed is answered (read from the
#              session's recording).
#
# Nothing is typed for real: keys are posted to Termi-nous. The real model needs llama.cpp (C:\llama.cpp or on the PATH)
# and a model, and takes a minute or more to load.
#
#   python tests\live_local_models_test.py [ollama] [webpage] [server] [chat]   (all four if none is named)
import ctypes
import glob
import json
import os
import socket
import shutil
import sys
import tempfile
import threading
import time
import urllib.request
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from live_dialogs import (BM_CLICK, close_dialog, listview_rows, listview_select, open_settings, show_page,
                          visible_child)
from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane, user32

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(HERE, '..', 'out', 'build', 'windows-x64-release')
WORK = os.path.join(tempfile.gettempdir(), 'tn_live_local_models')
FAKE_BIN = os.path.join(WORK, 'bin')
OLLAMA_MODELS = os.path.join(WORK, 'ollama-models')
OLLAMA_LOG = os.path.join(WORK, 'fake-ollama.log')
LOGS = os.path.join(WORK, 'logs')
MANIFESTS = ['registry.ollama.ai/library/qwen2.5/0.5b', 'registry.ollama.ai/someone/coder/7b',
             'hf.co/org/Model-GGUF/Q4_K_M']
EXPECTED = ['qwen2.5:0.5b', 'someone/coder:7b', 'hf.co/org/Model-GGUF:Q4_K_M']

ID_PLUG_LIST = 222
ID_CL_LIST, ID_CL_FLAGS_LABEL, ID_CL_FLAGS, ID_CL_OWN_LABEL, ID_CL_OWN, ID_CL_DEFAULT = 400, 401, 402, 403, 404, 405
ID_CL_ENTRY_FLAGS_LABEL, ID_CL_ENTRY_FLAGS, ID_CL_STATUS = 406, 407, 408
CL_TITLE = 'AI Agents: Command Lines'
OWN_CODER = '"C:\\x\\ollama.exe" run someone/coder:7b --keepalive 5m'
SETTINGS = os.path.join(os.environ['APPDATA'], 'Termi-nous', 'settings.json')
ID_TRANSCRIPT, ID_INPUT, ID_SEND = 100, 101, 102
VK_X, VK_P = 0x58, 0x50
WM_COMMAND, WM_SETTEXT, WM_GETTEXT, WM_GETTEXTLENGTH = 0x0111, 0x000C, 0x000D, 0x000E
EnumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.IsWindowEnabled.argtypes = [wintypes.HWND]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]


def wait_until(cond, seconds=20.0, step=0.25):
    deadline = time.time() + seconds
    while time.time() < deadline:
        v = cond()
        if v:
            return v
        time.sleep(step)
    return cond()


def read(path):
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            return f.read()
    except OSError:
        return ''


def agents_rows(t):
    """The AI Agents page's rows in Settings, as {name: value}."""
    dialog = open_settings(t)
    if not dialog or not show_page(dialog, 'AI Agents'):
        if dialog:
            close_dialog(dialog)
        return {}
    lv = visible_child(dialog, ctrl_id=ID_PLUG_LIST)
    rows = dict(listview_rows(lv, t.proc.pid)) if lv else {}
    close_dialog(dialog)
    return rows


# --- The AI Assistant's panel ----------------------------------------------------------------------------------------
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


def text_of(h):
    n = user32.SendMessageW(h, WM_GETTEXTLENGTH, 0, None)  # (a control in another process: WM_GETTEXT is marshalled)
    buf = ctypes.create_unicode_buffer(n + 1)
    user32.SendMessageW(h, WM_GETTEXT, n + 1, buf)
    return buf.value


def ask(t, question, seconds):
    """Opens the assistant, asks, and waits for it to finish: the transcript after the question, or None."""
    t.press(VK_X, [VK_CONTROL, VK_SHIFT], 1.5)
    panel = wait_until(lambda: find_panel(t.hwnd), 6.0)
    t.check(bool(panel), 'the AI Assistant panel opened')
    if not panel:
        return None
    send = user32.GetDlgItem(panel, ID_SEND)
    user32.SendMessageW(user32.GetDlgItem(panel, ID_INPUT), WM_SETTEXT, 0, ctypes.create_unicode_buffer(question))
    user32.PostMessageW(panel, WM_COMMAND, ID_SEND, send)
    time.sleep(1.0)
    wait_until(lambda: user32.IsWindowEnabled(send), seconds, 0.5)
    time.sleep(0.5)
    transcript = text_of(user32.GetDlgItem(panel, ID_TRANSCRIPT))
    at = transcript.rfind(question)
    return transcript[at + len(question):] if at >= 0 else transcript


# --- Ollama, a stand-in ----------------------------------------------------------------------------------------------
def setup_ollama():
    os.makedirs(FAKE_BIN, exist_ok=True)
    shutil.copyfile(os.path.join(BUILD, 'fake_ollama.exe'), os.path.join(FAKE_BIN, 'ollama.exe'))
    for m in MANIFESTS:
        path = os.path.join(OLLAMA_MODELS, 'manifests', *m.split('/'))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as f:
            f.write('{"schemaVersion":2}')
    # Not models: a vision part of nothing, a name with a space, a folder too shallow.
    bad = os.path.join(OLLAMA_MODELS, 'manifests', 'registry.ollama.ai', 'library', 'bad name')
    os.makedirs(bad, exist_ok=True)
    open(os.path.join(bad, 'latest'), 'w').close()
    open(os.path.join(OLLAMA_MODELS, 'manifests', 'registry.ollama.ai', 'stray'), 'w').close()
    os.environ['PATH'] = FAKE_BIN + ';' + os.environ.get('PATH', '')
    os.environ['OLLAMA_MODELS'] = OLLAMA_MODELS
    os.environ['TN_FAKE_OLLAMA_LOG'] = OLLAMA_LOG


def test_ollama():
    setup_ollama()
    failures = 0
    with Live(tabs=[pane('Command Prompt')], start_wait=6) as t:
        rows = agents_rows(t)
        print('       rows: %s' % ' | '.join('%s = %s' % kv for kv in rows.items()), flush=True)
        t.check(rows.get('Ollama') == '3 models', 'the AI Agents page: Ollama has 3 models', rows.get('Ollama', ''))
        for name in EXPECTED:
            line = rows.get('Agent: %s (Ollama)' % name, '')
            t.check(line.endswith('ollama.exe" run ' + name) and FAKE_BIN in line,
                    'the page lists %s, run as `ollama run %s`' % (name, name), line)
        t.check(not any('bad name' in k or 'stray' in k for k in rows), 'what isn\'t a model isn\'t listed')
        agents = [k for k in rows if k.startswith('Agent: ') and
                  not k.endswith(('(Ollama)', '(llama.cpp)', '(llama.cpp server)'))]
        t.check(rows.get('Detected agents') == str(len(agents)), 'models aren\'t counted as agents',
                '%s, %d agents' % (rows.get('Detected agents'), len(agents)))
        command_lines_test(t)
    failures += t.failures
    with Live(tabs=[pane('plugin:agents:ollama:qwen2.5:0.5b')], start_wait=6) as t:
        t.check(wait_until(lambda: 'fake-ollama: run qwen2.5:0.5b' in read(OLLAMA_LOG), 10.0),
                'opening qwen2.5:0.5b (Ollama) runs `ollama run qwen2.5:0.5b`', read(OLLAMA_LOG))
        t.check('fake-ollama: run qwen2.5:0.5b\n' in read(OLLAMA_LOG), 'with no flags of yours, just that')
        t.send_text('hello there\r')
        t.check(wait_until(lambda: 'fake-ollama reply: hello there' in read(OLLAMA_LOG), 10.0),
                'what is typed reaches it', read(OLLAMA_LOG))
        t.shot('local-models-ollama')
    failures += t.failures
    # Flags saved for Ollama's models: given to the one opened.
    open(OLLAMA_LOG, 'w').close()
    flags = {'aiAgents': {'flags': {'ollama': '--verbose'}}}
    with Live(tabs=[pane('plugin:agents:ollama:qwen2.5:0.5b')], start_wait=6, settings=flags) as t:
        t.check(wait_until(lambda: 'fake-ollama: run qwen2.5:0.5b --verbose' in read(OLLAMA_LOG), 10.0),
                'with flags saved for Ollama\'s models, it runs `ollama run qwen2.5:0.5b --verbose`', read(OLLAMA_LOG))
    failures += t.failures
    return failures


EM_REPLACESEL = 0x00C2
EM_GETSEL, EM_SETSEL, EM_GETLINECOUNT, EM_GETFIRSTVISIBLELINE, EM_LINESCROLL = 0x00B0, 0x00B1, 0x00BA, 0x00CE, 0x00B6
WM_LBUTTONDOWN, WM_LBUTTONUP, MK_LBUTTON = 0x0201, 0x0202, 0x0001
GWL_STYLE, WS_VSCROLL, ES_MULTILINE = -16, 0x00200000, 0x0004


def own_box_test(t, dialog, box, line):
    """The command line box: the line itself, as text that stays when clicked, can be selected in part and scrolled."""
    t.check(text_of(box) == line, 'the command line box holds the command line itself, not a hint', text_of(box))
    # A click in it (posted to the box: it takes the focus and puts the caret there, as a real click does).
    user32.PostMessageW(box, WM_LBUTTONDOWN, MK_LBUTTON, (8 << 16) | 20)
    user32.PostMessageW(box, WM_LBUTTONUP, 0, (8 << 16) | 20)
    time.sleep(0.4)
    t.check(text_of(box) == line, 'clicking in it leaves the command line there', text_of(box))
    user32.SendMessageW(box, EM_SETSEL, 5, 17)
    sel = user32.SendMessageW(box, EM_GETSEL, 0, 0)
    t.check((sel & 0xFFFF, sel >> 16) == (5, 17), 'part of it can be selected', '%d..%d' % (sel & 0xFFFF, sel >> 16))
    style = user32.GetWindowLongW(box, GWL_STYLE)
    lines = user32.SendMessageW(box, EM_GETLINECOUNT, 0, 0)
    t.check(bool(style & ES_MULTILINE) and bool(style & WS_VSCROLL) and (lines > 1 or len(line) < 120),
            'it wraps (%d characters on %d lines), with a scroll bar' % (len(line), lines))
    user32.SendMessageW(box, EM_LINESCROLL, 0, 1000)
    t.check(user32.SendMessageW(box, EM_GETFIRSTVISIBLELINE, 0, 0) > 0 or lines <= 3,
            'and scrolls to its end', 'first visible line %d of %d' % (user32.SendMessageW(box, EM_GETFIRSTVISIBLELINE, 0, 0), lines))
    user32.SendMessageW(box, EM_LINESCROLL, 0, -1000)
    t.check(text_of(box) == line, 'none of that changed it')


def command_lines_test(t):
    """The Command Lines and Flags window, opened from the command palette."""
    before = json.loads(read(SETTINGS)).get('aiAgents', {})  # with your own, which stay
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
    t.send_text('AI Agents: Command Lines')
    time.sleep(0.5)
    t.press(VK_RETURN, wait=1.0)
    dialog = wait_until(lambda: user32.FindWindowW('#32770', CL_TITLE), 6.0)
    t.check(bool(dialog), 'the command palette opens the Command Lines and Flags window')
    if not dialog:
        return
    item = lambda i: user32.GetDlgItem(dialog, i)
    lv = item(ID_CL_LIST)
    names = [r[0] for r in listview_rows(lv, t.proc.pid)]

    def line_of(name):
        rows = dict((a, b) for a, b in listview_rows(lv, t.proc.pid))
        return rows.get(name, '')

    def edit(i, text):
        # As pasting does: everything selected and replaced. (A multi-line box doesn't tell of WM_SETTEXT.)
        user32.SendMessageW(item(i), EM_SETSEL, 0, -1)
        user32.SendMessageW(item(i), EM_REPLACESEL, 1, ctypes.create_unicode_buffer(text))
        time.sleep(0.3)

    t.check(all('%s (Ollama)' % n in names for n in EXPECTED), 'it lists Ollama\'s models', ' | '.join(names))
    qwen, coder = names.index('qwen2.5:0.5b (Ollama)'), names.index('someone/coder:7b (Ollama)')
    listview_select(lv, t.proc.pid, qwen)
    time.sleep(0.4)
    t.check('Ollama models' in text_of(item(ID_CL_FLAGS_LABEL)), 'choosing one shows the flags for Ollama\'s models',
            text_of(item(ID_CL_FLAGS_LABEL)))
    own_box_test(t, dialog, item(ID_CL_OWN), line_of('qwen2.5:0.5b (Ollama)'))
    llama = [i for i, n in enumerate(names) if n.endswith('(llama.cpp server)')]
    if llama:  # the longest command lines there are: a model's whole path
        listview_select(lv, t.proc.pid, llama[0])
        time.sleep(0.4)
        own_box_test(t, dialog, item(ID_CL_OWN), line_of(names[llama[0]]))
        listview_select(lv, t.proc.pid, qwen)
        time.sleep(0.4)
    t.check(bool(user32.GetWindowLongW(item(ID_CL_FLAGS), GWL_STYLE) & ES_MULTILINE) and
            bool(user32.GetWindowLongW(item(ID_CL_ENTRY_FLAGS), GWL_STYLE) & ES_MULTILINE),
            'the group and per-entry flags boxes are multi-line so pasted line breaks are not truncated')
    t.check(not user32.IsWindowEnabled(item(ID_CL_DEFAULT)), '"Use default" is disabled while using the default')
    edit(ID_CL_FLAGS, '  --verbose\n--nowordwrap ')  # multi-line paste must not truncate at newline
    t.check(line_of('qwen2.5:0.5b (Ollama)').endswith('run qwen2.5:0.5b --verbose --nowordwrap') and
            line_of('someone/coder:7b (Ollama)').endswith('run someone/coder:7b --verbose --nowordwrap'),
            'flags typed (including pasted newlines) go on each of Ollama\'s models\' command lines, tidied',
            line_of('qwen2.5:0.5b (Ollama)'))
    t.check(text_of(item(ID_CL_OWN)) == line_of('qwen2.5:0.5b (Ollama)'),
            'the command line box follows the flags', text_of(item(ID_CL_OWN)))
    t.check(not any(line_of(n).endswith('--nowordwrap') for n in names if not n.endswith('(Ollama)')),
            'and on no other entry\'s')
    # Per-entry extra flags: added after group flags for this entry alone.
    edit(ID_CL_ENTRY_FLAGS, '--format\njson')
    t.check(line_of('qwen2.5:0.5b (Ollama)').endswith('run qwen2.5:0.5b --verbose --nowordwrap --format json'),
            'per-entry flags are added after the group flags for the chosen entry',
            line_of('qwen2.5:0.5b (Ollama)'))
    t.check('--format' not in line_of('someone/coder:7b (Ollama)'),
            'per-entry flags do not apply to other entries in the same group',
            line_of('someone/coder:7b (Ollama)'))
    listview_select(lv, t.proc.pid, coder)
    time.sleep(0.4)
    t.check('--verbose' in text_of(item(ID_CL_FLAGS)) and '--nowordwrap' in text_of(item(ID_CL_FLAGS)),
            'another of the same kind shows the same group flags')
    t.check(text_of(item(ID_CL_ENTRY_FLAGS)) == '', 'and does not show the first entry\'s per-entry flags')
    edit(ID_CL_OWN, OWN_CODER)
    t.check(line_of('someone/coder:7b (Ollama)') == OWN_CODER, 'a command line of its own replaces that one\'s',
            line_of('someone/coder:7b (Ollama)'))
    t.check(not user32.IsWindowEnabled(item(ID_CL_FLAGS)) and
            not user32.IsWindowEnabled(item(ID_CL_ENTRY_FLAGS)) and
            bool(user32.IsWindowEnabled(item(ID_CL_DEFAULT))),
            'a custom command line disables the flags boxes and enables "Use default"')
    t.check('ignored' in text_of(item(ID_CL_FLAGS_LABEL)).lower() and
            'ignored' in text_of(item(ID_CL_STATUS)).lower(),
            'labels and status warn that flags are ignored when a custom command line is active',
            text_of(item(ID_CL_STATUS)))
    # Another's own line, then "Use default": back to the default with the flags.
    hf = names.index('hf.co/org/Model-GGUF:Q4_K_M (Ollama)')
    listview_select(lv, t.proc.pid, hf)
    time.sleep(0.4)
    edit(ID_CL_OWN, 'something else')
    user32.SendMessageW(item(ID_CL_DEFAULT), BM_CLICK, 0, None)
    time.sleep(0.4)
    t.check(line_of('hf.co/org/Model-GGUF:Q4_K_M (Ollama)').endswith('run hf.co/org/Model-GGUF:Q4_K_M --verbose --nowordwrap'),
            '"Use default" puts the default back', line_of('hf.co/org/Model-GGUF:Q4_K_M (Ollama)'))
    t.check(bool(user32.IsWindowEnabled(item(ID_CL_FLAGS))) and
            bool(user32.IsWindowEnabled(item(ID_CL_ENTRY_FLAGS))) and
            not user32.IsWindowEnabled(item(ID_CL_DEFAULT)),
            '"Use default" re-enables the flags boxes and disables "Use default"')
    t.shot('local-models-command-lines')
    user32.PostMessageW(item(1), BM_CLICK, 0, 0)  # OK
    t.check(wait_until(lambda: not user32.IsWindow(dialog), 5.0), 'OK closed it')
    saved = {}
    try:
        saved = json.loads(read(SETTINGS)).get('aiAgents', {})
    except ValueError:
        pass
    t.check(saved.get('flags', {}).get('ollama') == '--verbose --nowordwrap', 'the flags were saved, tidied',
            json.dumps(saved.get('flags')))
    t.check(saved.get('entryFlags', {}) == {**before.get('entryFlags', {}), 'ollama:qwen2.5:0.5b': '--format json'},
            'the per-entry flags were saved, tidied', json.dumps(saved.get('entryFlags')))
    t.check(saved.get('commandLines', {}) == {**before.get('commandLines', {}), 'ollama:someone/coder:7b': OWN_CODER},
            'the one command line of its own was saved, and not the one put back to the default',
            json.dumps(saved.get('commandLines')))
    rows = agents_rows(t)
    t.check(rows.get('Agent: someone/coder:7b (Ollama)') == OWN_CODER and
            rows.get('Agent: qwen2.5:0.5b (Ollama)', '').endswith('--verbose --nowordwrap --format json'),
            'the AI Agents page in Settings shows them')


# --- An ordinary web server on llama.cpp's port -------------------------------------------------------------------------
class WebPage(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        body = b'<!DOCTYPE html><html><body>Some other web server</body></html>'
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def port_free(port):
    """Nothing listens on 127.0.0.1:port (a connection is refused)."""
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.settimeout(2.0)
        return sock.connect_ex(('127.0.0.1', port)) != 0


def test_webpage():
    for port in (11434, 1234, 5272, 8080):
        if not port_free(port):
            print('skip   webpage: something answers on %d' % port)
            return 0
    server = ThreadingHTTPServer(('127.0.0.1', 8080), WebPage)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        settings = {'assistant': {'provider': 'local', 'localServer': '', 'localModel': ''}}
        with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=settings) as t:
            answer = ask(t, 'Is anyone there?', 30.0) or ''
            print('       answer: %r' % answer[:300], flush=True)
            t.check('None of Ollama' in answer and 'llama.cpp (127.0.0.1:8080)' in answer,
                    'with a web page on 8080 and no model server, the assistant says none answered')
            t.check('Some other web server' not in answer, 'the web page isn\'t shown as an error')
            t.shot('local-models-webpage')
            return t.failures
    finally:
        server.shutdown()
        server.server_close()


# --- llama.cpp, for real -----------------------------------------------------------------------------------------------
def llama_profiles():
    """(chat id, server id, model name) from the AI Agents page, or None."""
    with Live(tabs=[pane('Command Prompt')], start_wait=6) as t:
        rows = agents_rows(t)
    want = os.environ.get('TN_LLAMA_MODEL', '').lower()
    for key in rows:
        if key.startswith('Agent: ') and key.endswith(' (llama.cpp server)'):
            name = key[len('Agent: '):-len(' (llama.cpp server)')]
            if want and want not in name.lower():
                continue
            print('       model: %s\n       server: %s\n       chat: %s' %
                  (name, rows[key], rows.get('Agent: %s (llama.cpp)' % name, '')), flush=True)
            return 'plugin:agents:llamacpp:' + name.lower(), 'plugin:agents:llamacpp-server:' + name.lower(), name
    print('FAILED no llama.cpp model is listed: %s' % ' | '.join(rows), flush=True)
    return None


def health():
    try:
        with urllib.request.urlopen('http://127.0.0.1:8080/health', timeout=3) as r:
            return r.status == 200 and b'ok' in r.read()
    except Exception:
        return False


def test_server(profiles):
    if not port_free(8080):
        print('skip   server: something already answers on 8080')
        return 0
    _, server_id, name = profiles
    settings = {'assistant': {'provider': 'local', 'localServer': '', 'localModel': ''}}
    with Live(tabs=[pane(server_id)], start_wait=6, settings=settings) as t:
        up = wait_until(health, 600.0, 2.0)
        t.check(up, 'llama-server started from the AI Agents tab answers on 127.0.0.1:8080 (%s)' % name)
        if up:
            answer = ask(t, 'Reply with just the word pong, in lower case.', 300.0) or ''
            print('       answer: %r' % answer[:300], flush=True)
            t.check('pong' in answer.lower(), 'the AI Assistant, with no address set, found it and was answered')
            t.shot('local-models-server')
        failures = t.failures
    t.check(wait_until(lambda: not health(), 20.0), 'closing Termi-nous ended the server')
    return failures + (0 if not health() else 1)


def toggle_recording(t):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
    t.send_text('Toggle Session Recording')
    time.sleep(0.4)
    t.press(VK_RETURN, wait=0.8)


def cast_text():
    out = ''
    for path in glob.glob(os.path.join(LOGS, '*.cast')):
        for line in read(path).splitlines()[1:]:
            try:
                event = json.loads(line)
                if event[1] == 'o':
                    out += event[2]
            except (ValueError, IndexError):
                pass
    return out


def test_chat(profiles):
    chat_id, _, name = profiles
    os.makedirs(LOGS, exist_ok=True)
    with Live(tabs=[pane(chat_id)], start_wait=6, settings={'logDirectory': LOGS}) as t:
        toggle_recording(t)
        # Loaded: llama-cli's prompt ("> ") after its banner.
        time.sleep(120.0)
        t.send_text('Reply with just the word pong, in lower case.\r')
        time.sleep(90.0)
        t.shot('local-models-chat')
        toggle_recording(t)
        time.sleep(1.5)
        text = cast_text()
        after = text[text.rfind('in lower case.'):] if 'in lower case.' in text else ''
        print('       chat output (end): %r' % text[-400:], flush=True)
        t.check('llama' in text.lower() or 'model' in text.lower(), 'llama-cli started with %s' % name)
        t.check('pong' in after.lower(), 'the question typed was answered')
        return t.failures


def main():
    parts = [a for a in sys.argv[1:]] or ['ollama', 'webpage', 'server', 'chat']
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK)
    failures = 0
    saved_path = os.environ.get('PATH', '')
    try:
        if 'ollama' in parts:
            failures += test_ollama()
            os.environ['PATH'] = saved_path
            for k in ('OLLAMA_MODELS', 'TN_FAKE_OLLAMA_LOG'):
                os.environ.pop(k, None)
        if 'webpage' in parts:
            failures += test_webpage()
        if 'server' in parts or 'chat' in parts:
            profiles = llama_profiles()
            if not profiles:
                return 1
            if 'server' in parts:
                failures += test_server(profiles)
            if 'chat' in parts:
                failures += test_chat(profiles)
    finally:
        shutil.rmtree(WORK, ignore_errors=True)
    print('local models: %d failed' % failures)
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
