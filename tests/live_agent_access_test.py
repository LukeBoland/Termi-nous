# Live test of AI agents controlling Termi-nous, in the running program (see live_harness.py), through the command they
# run, termi-nous-agent.exe.
#
#   - the pipe isn't there while access is off; it is turned on, and off, in the AI Agent Access window;
#   - a code: refused when wrong, after three tries, when too old and when closed; not in a capture of the window, nor in
#     its texts; good once. The token isn't in settings.json, workspace.json or the error log;
#   - tabs opened, split, renamed, popped out, put back and closed, without moving what is in front; text typed and read,
#     waits, keys, actions, settings and hosts;
#   - a production session: asked about first, and neither a posted click or key, BM_CLICK nor SendInput can say yes;
#   - an agent disconnected, or access turned off, while it waits for something: cut off at once.
#
# Where Windows asks for administrator approval, say yes to it once.
#
# Needs a build with TERMINOUS_TEST_HOOKS (the AddressSanitizer one), which writes the codes and questions to a folder
# and takes the answers from it. With another build only what needs no code is checked, and that it writes none.
#
#   set TN_LIVE_EXE=out\build\windows-x64-asan\Termi-nous.exe
#   python tests\live_agent_access_test.py [quick]        quick: not the two minutes until a code is too old
import ctypes
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes

from live_dialogs import children, class_of, text_of, wait_until
from live_harness import (CTRL, DEFAULT_EXE, ERROR_LOG, INPUT, MOUSEINPUT, SHIFT, VK_RETURN, Live, _send, gdi32, get_clipboard, pane, screenshot_rect,
                          set_clipboard, user32)

HOOKS = 'asan' in os.path.abspath(DEFAULT_EXE)
CLIENT = os.path.join(os.path.dirname(os.path.abspath(DEFAULT_EXE)), 'termi-nous-agent.exe')
FOLDER = tempfile.mkdtemp(prefix='tn-agent-')
os.environ['TN_TEST_AGENT_FOLDER'] = FOLDER
os.environ.pop('TERMINOUS_AGENT_TOKEN', None)

WM_COMMAND, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_KEYDOWN, BM_CLICK = 0x0111, 0x0201, 0x0202, 0x0100, 0x00F5
TDM_CLICK_BUTTON = 0x0400 + 102
TURN_ON, TURN_OFF, COPY, FIRST = 100, 101, 102, 200
VK_P = 0x50
user32.PrintWindow.argtypes = [wintypes.HWND, wintypes.HDC, wintypes.UINT]
user32.GetWindowDisplayAffinity.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.WindowFromPoint.argtypes = [wintypes.POINT]
user32.WindowFromPoint.restype = wintypes.HWND
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]

token = ''


def start(*words, stdin=None):
    env = dict(os.environ)
    if token:
        env['TERMINOUS_AGENT_TOKEN'] = token
    p = subprocess.Popen([CLIENT] + list(words), stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env)
    if stdin is not None:
        p.stdin.write(stdin)
    p.stdin.close()
    p.stdin = None
    return p


def finish(p, seconds=90):
    out = p.communicate(timeout=seconds)[0].decode('utf-8')
    answer = json.loads(out)
    answer['rc'] = p.returncode
    return answer


def agent(op, /, **params):
    """One operation, as a command line; its result."""
    answer = finish(start(op, *['%s=%s' % (k.rstrip('_'), v if isinstance(v, str) else json.dumps(v)) for k, v in params.items()]))
    return answer['results'][0] if 'results' in answer else answer


def several(*ops, **more):
    return finish(start('-', stdin=json.dumps(dict(ops=list(ops), **more)).encode()))


def told(file, seconds=15):
    """What the test build wrote about the window it is showing; the file goes, for the next."""
    path = os.path.join(FOLDER, file)

    def read():
        try:
            with open(path, encoding='utf-8') as f:
                return f.read()
        except OSError:
            return None
    text = wait_until(read, seconds)
    if text is not None:
        time.sleep(0.1)
        text = read()
        os.remove(path)
    return text


def answer(button):
    part = os.path.join(FOLDER, 'part')
    with open(part, 'w') as f:
        f.write(str(button))
    os.replace(part, os.path.join(FOLDER, 'answer.txt'))


def box():
    h = user32.FindWindowW('TermiNousAgentBox', None)
    return h if h and user32.IsWindowVisible(h) else None


def window_picture(hwnd, flags):
    """The window's own picture, as PrintWindow gives it to any program: BGRA bytes."""
    r = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    w, h = r.right - r.left, r.bottom - r.top
    screen = user32.GetDC(None)
    mem = gdi32.CreateCompatibleDC(screen)
    bmp = gdi32.CreateCompatibleBitmap(screen, w, h)
    old = gdi32.SelectObject(mem, bmp)
    user32.PrintWindow(hwnd, mem, flags)
    gdi32.SelectObject(mem, old)
    info = ctypes.create_string_buffer(ctypes.string_at(ctypes.byref((ctypes.c_int32 * 10)(40, w, -h, 1 | 32 << 16)), 40), 56)
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mem, bmp, 0, h, buf, info, 0)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(None, screen)
    return buf.raw


def code_pixels(data):
    """Pixels of the code's own dark blue."""
    return data.count(bytes((90, 40, 20)))


with Live(tabs=[pane('Command Prompt')], start_wait=6 if HOOKS else 3,
          settings=lambda s: {'agentAccess': False, 'hostLookup': [], 'fontSize': 12,
                              'profiles': [p for p in s.get('profiles', []) if p.get('name') != 'Agent Live Server'] +
                                          [{'name': 'Agent Live Server', 'commandline': 'cmd.exe', 'production': True}]}) as t:
    check = t.check

    def is_error(result, word, what):
        check(result.get('error') == word, what, json.dumps(result)[:300])

    def fine(result, what):
        check(result.get('ok') is True, what, json.dumps(result)[:300])
        return result

    def access_window():
        """The AI Agent Access window, opened from the command palette."""
        find = lambda: next((h for h in [user32.FindWindowW('#32770', 'AI Agent Access')] if h and user32.IsWindowVisible(h)), None)
        t.give_back_foreground()
        t.press(VK_P, CTRL + SHIFT, 1.0)
        t.send_text('AI Agent Access')
        time.sleep(0.5)
        t.press(VK_RETURN)
        return wait_until(find, 10)

    def choose(window, button):
        time.sleep(0.5)
        user32.PostMessageW(window, TDM_CLICK_BUTTON, button, 0)
        gone = wait_until(lambda: not user32.IsWindow(window), 10)
        time.sleep(0.3)
        t.give_back_foreground()
        return gone

    # --- Off, and turned on
    off = finish(start('list'))
    check(off['error'] == 'off' and off['rc'] == 2, 'access off: there is nothing to connect to', str(off))
    window = access_window()
    check(window, 'the AI Agent Access window opens from the command palette')
    check(choose(window, TURN_ON), 'turned on')
    window = wait_until(lambda: user32.FindWindowW('#32770', 'AI Agent Access'), 5)
    before = get_clipboard()
    try:
        check(window and choose(window, COPY), 'the window comes back, to copy what to tell the agent')
        copied = get_clipboard() or ''
        check(CLIENT.lower() in copied.lower() and copied.endswith('help'), 'it names the command with its folder', copied)
    finally:
        set_clipboard(before)
    with open(t.settings_path, encoding='utf-8') as f:
        check(json.load(f).get('agentAccess') is True, 'saved in settings.json')
    is_error(agent('list'), 'not_paired', 'nothing without being let in')
    is_error(agent('format', pane=1), 'bad_request', 'an operation there is not')

    # --- A code
    asked = fine(agent('pair', name='Live test'), 'pair')
    code = told('code.txt') if HOOKS else None
    if not HOOKS:
        check(told('code.txt', 2) is None, 'this build writes the code nowhere')
    window = wait_until(box, 5)
    check(window, 'the code is shown in a window')
    affinity = wintypes.DWORD()
    user32.GetWindowDisplayAffinity(window, ctypes.byref(affinity))
    check(affinity.value == 0x11, 'it is kept out of captures', hex(affinity.value))
    time.sleep(1)
    r = wintypes.RECT()
    user32.GetWindowRect(window, ctypes.byref(r))
    w, h, data = screenshot_rect(r.left, r.top, r.right - r.left, r.bottom - r.top)
    check(code_pixels(data) == 0, 'a picture of the screen does not show the code')
    for flags in (0, 2, 3):
        check(code_pixels(window_picture(window, flags)) == 0, 'nor does PrintWindow(%d)' % flags)
    texts = ' '.join([text_of(window)] + [text_of(c) for c in children(window)])
    check('Live test' in texts, 'the window names who asks')
    check(not re.search(r'[2-9A-HJ-NP-Z]{4}-[2-9A-HJ-NP-Z]{4}', texts), 'its texts do not have the code')
    check(user32.GetForegroundWindow() != window, 'it does not take the keyboard')
    is_error(agent('pair', name='Second'), 'busy', 'one code at a time')

    # --- Copying it: the user's own click only, and the window stays
    copy = next((c for c in children(window) if text_of(c) == 'Copy Code'), None)
    before = get_clipboard()
    try:
        set_clipboard('as it was')
        user32.SendMessageW(copy, BM_CLICK, 0, 0)
        user32.PostMessageW(copy, WM_LBUTTONDOWN, 1, 5 | 5 << 16)
        user32.PostMessageW(copy, WM_LBUTTONUP, 0, 5 | 5 << 16)
        user32.PostMessageW(copy, WM_KEYDOWN, 0x0D, 1)
        time.sleep(0.5)
        check(copy and get_clipboard() == 'as it was', 'a program can not press "Copy Code"')
        if HOOKS:
            answer(1)
            check(wait_until(lambda: get_clipboard() == code, 5), 'Copy Code copies it')
            check(user32.IsClipboardFormatAvailable(user32.RegisterClipboardFormatW('ExcludeClipboardContentFromMonitorProcessing')),
                  "kept out of the clipboard's history")
            check(box() and text_of(copy) == 'Copied', 'the window stays, and says so')
    finally:
        set_clipboard(before)

    if not HOOKS:
        user32.PostMessageW(window, 0x0010, 0, 0)
        check(wait_until(lambda: not box(), 5), 'closed')
        is_error(agent('pair_code', request=asked['request'], code='AAAA-AAAA'), 'code_expired', 'a closed code is no use')
    else:
        check(code and code not in json.dumps(asked) and code.replace('-', '') not in json.dumps(asked), 'the answer does not have the code')
        for n in range(3):
            is_error(agent('pair_code', request=asked['request'], code='AAAA-AAAA'), 'wrong_code' if n < 2 else 'code_expired', 'wrong code, try %d' % (n + 1))
        is_error(agent('pair_code', request=asked['request'], code=code), 'code_expired', 'and then the right one is no use')
        check(wait_until(lambda: not box(), 5), 'the window has gone')
        is_error(agent('pair', name='Live test'), 'busy', 'another code only after half a minute')
        time.sleep(31)

        asked = fine(agent('pair', name='Live test'), 'pair again')
        code = told('code.txt')
        let_in = fine(agent('pair_code', request=asked['request'], code=code.lower().replace('-', ' ')), 'the code as someone types it')
        token = let_in.get('token', '')
        check(re.fullmatch('tnat_[0-9a-f]{64}', token), 'a token')
        check(wait_until(lambda: not box(), 5), 'the window has gone')
        time.sleep(1)
        t.shot('agent-connected')

        # --- Tabs and panes
        tabs = fine(agent('list'), 'list')['tabs']
        first = tabs[0]['panes'][0]['pane']
        front = lambda: agent('status').get('front_pane')
        check(front() == first and tabs[0].get('in_front'), 'the pane in front')
        names = [p['name'] for p in agent('profiles', filter='command prompt')['profiles']]
        check('Command Prompt' in names, 'profiles', str(names))
        mine = fine(agent('open', profile='Command Prompt', title='Agent tab', dir=FOLDER), 'open')
        check(front() == first, 'what was in front still is')
        fine(agent('wait', pane=mine['pane'], for_='prompt', timeout_ms=30000), 'wait for the first prompt')
        ran = fine(agent('run', pane=mine['pane'], command='echo hello "from" the agent'), 'run')
        check(ran.get('done') and '\nhello "from" the agent' in ran['text'], 'its output', json.dumps(ran))
        check(agent('read', pane=mine['pane'], since=ran['cursor']).get('unchanged'), 'nothing new since')
        ran = agent('run', pane=mine['pane'], command='cmd /c exit 3')
        check(ran.get('done'), 'a command that fails', json.dumps(ran))
        ran = agent('run', pane=mine['pane'], command='ping -n 20 127.0.0.1', timeout_ms=1500)
        check(ran.get('done') is False and ran.get('timed_out'), 'one that takes longer than was given', json.dumps(ran))
        is_error(agent('run', pane=mine['pane'], command='echo no'), 'not_at_prompt', 'nothing is typed while it runs')
        fine(agent('keys', pane=mine['pane'], keys='ctrl+c'), 'Ctrl+C')
        check(agent('wait', pane=mine['pane'], for_='prompt', timeout_ms=8000).get('done'), 'and it is at a prompt')
        fine(agent('type', pane=mine['pane'], text='rem half'), 'type')
        time.sleep(0.5)
        is_error(agent('type', pane=mine['pane'], text='x', at_prompt=True), 'not_at_prompt', 'type at_prompt, with something typed there')
        fine(agent('keys', pane=mine['pane'], keys='esc'), 'Esc')
        both = several({'op': 'type', 'pane': mine['pane'], 'text': 'echo one& ping -n 3 127.0.0.1 >nul& echo t^wo', 'enter': True},
                       {'op': 'wait', 'pane': mine['pane'], 'for': 'text', 'text': '\ntwo'}, {'op': 'read', 'pane': mine['pane'], 'since': 'last'})
        check(both['ok'] and both['results'][1]['done'] and '\ntwo' in both['results'][2]['text'], 'typed, waited for and read in one request', json.dumps(both)[:400])
        check(several({'op': 'read', 'pane': mine['pane'], 'what': 'last_output'})['results'][0].get('text', '').strip().endswith('two'), 'the last output')
        is_error(agent('keys', pane=mine['pane'], keys='win+r'), 'bad_request', 'the Windows key')
        is_error(agent('read', pane=999999), 'no_such_pane', 'a pane there is not')

        shell = fine(agent('open', profile='Windows PowerShell'), 'PowerShell')
        agent('wait', pane=shell['pane'], for_='prompt', timeout_ms=60000)
        ran = agent('run', pane=shell['pane'], command='cmd /c exit 3')
        check(ran.get('done') and ran.get('exit_code') == 3, 'the exit code of a command there', json.dumps(ran))
        ran = agent('run', pane=shell['pane'], command="'caf\u00e9 \u754c'")
        check('\ncaf\u00e9 \u754c' in ran.get('text', ''), 'characters of other languages', json.dumps(ran))
        fine(agent('close', pane=shell['pane']), 'closed')

        split = fine(agent('split', pane=mine['pane'], direction='down'), 'split')
        check(front() == first and split['tab'] == mine['tab'], 'in its own tab, with the front as it was')
        fine(agent('rename', tab=mine['tab'], title='Renamed'), 'rename')
        tab = next(x for x in agent('list')['tabs'] if x['tab'] == mine['tab'])
        check(tab['title'] == 'Renamed' and len(tab['panes']) == 2 and all(p.get('opened_by_you') for p in tab['panes']), 'list shows both', json.dumps(tab))
        fine(agent('pop_out', tab=mine['tab']), 'pop out')
        tab = next(x for x in agent('list')['tabs'] if x['tab'] == mine['tab'])
        check(tab.get('popped_out') and front() == first, 'popped out')
        fine(agent('put_back', tab=mine['tab']), 'put back')
        check(front() == first, 'put back, behind')
        fine(agent('close', pane=split['pane']), 'close its own pane, without being asked')
        fine(agent('focus', pane=mine['pane']), 'focus')
        check(front() == mine['pane'], 'it is in front')
        t.give_back_foreground()
        fine(agent('action', name='prevTab'), 'an action')
        check(front() == first, 'it did it')
        fine(agent('action', name='scrollToTop', pane=mine['pane']), 'an action on a pane')
        check(front() == first, 'the front as it was')
        is_error(agent('action', name='zoomPane'), 'needs_pane', 'one that needs a pane')

        # --- Settings, and what an agent can't do
        check(agent('settings', key='fontSize').get('value') == 12, 'a setting')
        fine(agent('set', key='fontSize', value=14), 'set it')
        check(agent('settings', key='fontSize').get('value') == 14, 'it is set')
        fine(agent('settings'), 'all the settings')
        is_error(agent('set', key='agentAccess', value=False), 'refused', 'agent access is not for agents')
        profiles = [dict(p, production=False) for p in agent('settings', key='profiles')['value']]
        is_error(several({'op': 'set', 'key': 'profiles', 'value': profiles})['results'][0], 'refused', 'a production mark is not for agents')
        is_error(agent('action', name='secretVault'), 'refused', 'nor is the Secret Vault')
        is_error(agent('action', name='agentAccess'), 'refused', 'nor its own window')
        listed = json.dumps(agent('actions')['actions'])
        check('secretVault' not in listed and '"vault.' not in listed and 'zoomPane' in listed, 'actions')
        fine(agent('plugins'), 'plugins')
        fine(agent('workspaces'), 'workspaces')

        # --- Production: asked first
        opening = start('open', 'profile=Agent Live Server')
        question = told('question.txt') or ''
        check('PRODUCTION' in question and 'Agent Live Server' in question, 'asked before a production session is opened', question)
        window = wait_until(box, 5)
        time.sleep(1.2)  # past the moment in which nothing counts
        buttons = {text_of(c): c for c in children(window) if class_of(c) == 'Button'}
        t.shot('agent-question', whole_monitor=True)
        for label in ('Allow Once', 'Allow Opening It Until It Disconnects'):
            b = buttons[label]
            user32.SendMessageW(b, BM_CLICK, 0, 0)
            user32.PostMessageW(b, WM_LBUTTONDOWN, 1, 5 | 5 << 16)
            user32.PostMessageW(b, WM_LBUTTONUP, 0, 5 | 5 << 16)
            user32.PostMessageW(b, WM_KEYDOWN, 0x0D, 1)
            user32.PostMessageW(window, WM_COMMAND, user32.GetDlgCtrlID(b), b)
            time.sleep(0.5)
            check(box() and opening.poll() is None, 'a program can not press "%s"' % label)
        # A click made by a program with SendInput, at the button on the screen; checked first to be what is there.
        r, was = wintypes.RECT(), wintypes.POINT()
        user32.GetWindowRect(buttons['Allow Once'], ctypes.byref(r))
        middle = wintypes.POINT((r.left + r.right) // 2, (r.top + r.bottom) // 2)
        user32.GetCursorPos(ctypes.byref(was))
        user32.SetCursorPos(middle.x, middle.y)
        time.sleep(0.2)
        if check(user32.WindowFromPoint(middle) == buttons['Allow Once'], 'the mouse is over "Allow Once"'):
            for flag in (0x0002, 0x0004):  # left button down, up
                i = INPUT()
                i.u.mi = MOUSEINPUT(0, 0, 0, flag, 0, 0)
                _send([i])
                time.sleep(0.1)
            time.sleep(0.5)
            check(box() and opening.poll() is None, 'nor click it with SendInput')
        user32.SetCursorPos(was.x, was.y)
        user32.SendMessageW(buttons["Don't Allow"], BM_CLICK, 0, 0)
        is_error(finish(opening)['results'][0], 'denied', 'it can say no')

        labels = []

        def with_answer(button, op, /, **params):
            p = start(op, *['%s=%s' % (k, v if isinstance(v, str) else json.dumps(v)) for k, v in params.items()])
            q = told('question.txt')
            window = wait_until(box, 5)
            r = wintypes.RECT()
            user32.GetClientRect(window, ctypes.byref(r))
            for c in children(window):
                if class_of(c) == 'Button':
                    b = wintypes.RECT()
                    user32.GetWindowRect(c, ctypes.byref(b))
                    user32.MapWindowPoints(None, window, ctypes.byref(b), 2)
                    labels.append(text_of(c))
                    if b.left < 0 or b.right > r.right:
                        check(False, 'the button "%s" fits' % text_of(c))
            answer(button)
            return finish(p)['results'][0], q or ''

        live, q = with_answer(1, 'open', profile='Agent Live Server')
        fine(live, 'opened once allowed')
        agent('wait', pane=live['pane'], for_='prompt', timeout_ms=20000)
        denied, q = with_answer(0, 'run', pane=live['pane'], command='echo denied-text')
        is_error(denied, 'denied', 'typing there: no')
        check('PRODUCTION' in q and 'echo denied-text [Enter]' in q, 'the question has what would be typed', q)
        check('denied-text' not in agent('read', pane=live['pane'])['text'], 'and nothing was typed')
        ran, q = with_answer(2, 'run', pane=live['pane'], command='echo allowed-text')
        check('\nallowed-text' in ran.get('text', ''), 'typed once allowed', json.dumps(ran))
        check('Allow All Typing Here Until It Disconnects' in labels, 'the button says that it allows all typing there', labels)
        ran = agent('run', pane=live['pane'], command='echo again')
        check('\nagain' in ran.get('text', '') and told('question.txt', 1) is None, 'allowed until it goes: not asked again', json.dumps(ran))
        check(ran.get('not_asked_again') is True, 'and it is told so', json.dumps(ran))
        closing, q = with_answer(0, 'close', pane=first)
        is_error(closing, 'denied', "closing the user's own session: asked")
        fine(agent('close', pane=live['pane']), 'closing its own: not')

        # Windows blocks the window while it starts an administrator session: what is asked for meanwhile waits for it.
        admin, q = with_answer(1, 'open', profile='Command Prompt', elevated=True)
        fine(admin, 'Command Prompt opened as administrator once allowed')
        check('Command Prompt as administrator' in q, 'asked first', q)
        fine(agent('rename', tab=admin['tab'], title='Agent admin'), 'an operation straight after')
        fine(agent('close', pane=admin['pane']), 'closed')

        added, q = with_answer(1, 'save_host', set={'name': 'agent-nas', 'host': '192.0.2.10', 'production': True})
        fine(added, 'a host added')
        check([x['host'] for x in agent('hosts', filter='agent-nas')['hosts']] == ['192.0.2.10'], 'it is there', q)
        is_error(agent('save_host', name='agent-nas', set={'production': False}), 'refused', 'a production mark stays')
        removed, q = with_answer(1, 'remove_host', name='agent-nas')
        fine(removed, 'and removed')

        # --- Disconnected while it waits
        waiting = start('wait', 'pane=%d' % first, 'for=text', 'text=never-comes', 'timeout_ms=60000')
        time.sleep(1)
        window = access_window()
        began = time.time()
        check(window and choose(window, FIRST), 'disconnected in the AI Agent Access window')
        is_error(finish(waiting)['results'][0], 'not_paired', 'cut off while it waited')
        check(time.time() - began < 8, 'soon', '%.1f s' % (time.time() - began))
        is_error(agent('list'), 'not_paired', 'its token is no use')
        for path in (t.settings_path, t.workspace_path, ERROR_LOG):
            if os.path.exists(path):
                with open(path, encoding='utf-8', errors='replace') as f:
                    check('tnat_' not in f.read(), 'no token in ' + os.path.basename(path))
        token = ''

        if 'quick' not in sys.argv:
            asked = fine(agent('pair', name='Late'), 'pair')
            code = told('code.txt')
            time.sleep(121)
            check(not box(), 'the window goes when the code is too old')
            is_error(agent('pair_code', request=asked['request'], code=code), 'code_expired', 'a code two minutes old')
            time.sleep(31)

        # --- Turned off with a code showing
        asked = fine(agent('pair', name='Cut'), 'pair')
        check(wait_until(box, 5), 'a code is showing')

    window = access_window()
    check(window and choose(window, TURN_OFF), 'turned off')
    check(wait_until(lambda: not box(), 5), 'no window of its left')
    check(finish(start('list'))['error'] == 'off', 'there is nothing to connect to again')

shutil.rmtree(FOLDER, ignore_errors=True)
raise SystemExit(1 if t.failures else 0)
