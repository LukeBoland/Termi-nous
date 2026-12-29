# Live test of the AI Assistant running commands (run_command) in a session the user granted, in the running program
# (see live_harness.py). A stand-in local model server plays the model.
#
#   PowerShell, with shell integration:
#     - a command is asked about with "Don't run it" as the default; declined, it isn't run and the model is told;
#     - "Run it": the output and the exit code go back (0, and 3 for `cmd /c exit 3`);
#     - "Don't ask again in this chat": the next one runs without asking, but a risky one still asks, without that box;
#     - 25 commands for one message, and no more;
#     - Stop while one runs: the model is told so, and it is left running;
#     - a command still running after 2 minutes (only with --long, as it takes that long);
#     - the session closed by a command: the model is told, and the grant ends;
#     - assistant.log has what was run and declined.
#   Command Prompt, without shell integration: done once the screen is still, and no exit code.
#   WSL bash, with shell integration: the output and the exit code.
#
# Messages are posted; nothing is typed for real. assistant.log is put back afterwards.
#
#   python tests\live_assistant_commands_test.py [--long]
import json
import os
import subprocess
import sys
import threading
import time
from http.server import ThreadingHTTPServer

import live_assistant_keys_shells_test as base
import live_dialogs as dlg
from live_assistant_keys_shells_test import (BM_CLICK, BM_GETCHECK, BN_CLICKED, ID_GRANT, ID_SEND, ID_STOP,
                                             TDM_CLICK_BUTTON, TDM_CLICK_VERIFICATION, WM_COMMAND, VK_X, find_panel,
                                             send, sse, transcript, wait_until)
from live_harness import Live, VK_CONTROL, VK_SHIFT, pane, user32

RUN, SKIP = 100, 101
VK_C = 0x43
LOG = os.path.join(os.environ['APPDATA'], 'Termi-nous', 'assistant.log')
FOLDER = os.path.join(os.environ['TEMP'], 'tn-live')
RISKY_FILE = os.path.join(FOLDER, 'risky.txt')
COUNTING = 'python -c "import time; [print(\'tick\', i, flush=True) or time.sleep(3) for i in range(60)]"'

# The commands the model asks for, by a word in the user's message.
PHASES = {
    'DECLINE-TEST': ['echo never-run'],
    'ASK-TEST': ['echo ran-first', 'cmd /c exit 3', 'echo quiet-one', 'echo x > "%s"' % RISKY_FILE],
    'MANY-TEST': ['echo many-%d' % i for i in range(40)],
    'STOP-TEST': [COUNTING],
    'LONG-TEST': [COUNTING],
    'STILL-TEST': ['echo still-screen'],
    'BASH-TEST': ['echo from-bash', '(exit 4)'],
    'CLOSE-TEST': ['exit'],
}
BASH_MARKS = r"""PROMPT_COMMAND='printf "\e]133;D;$?\a\e]133;A\a"'; PS0='\e]133;C\a'; PS1='\w\$ \[\e]133;B\a\]'"""
posts = []
lock = threading.Lock()


class Fake(base.Fake):
    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers.get('Content-Length') or 0)).decode('utf-8', 'replace'))
        with lock:
            posts.append(body)
        messages = body.get('messages') or []
        at = max((i for i, m in enumerate(messages) if m.get('role') == 'user'), default=0)
        said = str(messages[at].get('content')) if messages else ''
        steps = next((s for word, s in PHASES.items() if word in said), [])
        done = sum(1 for m in messages[at:] if m.get('role') == 'tool')
        if body.get('tools') and done < len(steps):
            call = {'index': 0, 'id': 'call_%d' % (done + 1), 'type': 'function',
                    'function': {'name': 'run_command',
                                 'arguments': json.dumps({'command': steps[done], 'why': 'Step %d.' % (done + 1)})}}
            sse(self, [{'choices': [{'index': 0, 'delta': {'role': 'assistant', 'tool_calls': [call]}}]},
                       {'choices': [{'index': 0, 'delta': {}, 'finish_reason': 'tool_calls'}]}, '[DONE]'])
        else:
            sse(self, [{'choices': [{'index': 0, 'delta': {'role': 'assistant', 'content': 'All done.'}}]},
                       {'choices': [{'index': 0, 'delta': {}, 'finish_reason': 'stop'}]}, '[DONE]'])


def results():
    """What the model was told of each call since the last message, in order."""
    with lock:
        messages = (posts[-1] if posts else {}).get('messages') or []
    at = max((i for i, m in enumerate(messages) if m.get('role') == 'user'), default=0)
    return [str(m.get('content')) for m in messages[at:] if m.get('role') == 'tool']


def result(n, seconds=40.0):
    got = wait_until(lambda: len(results()) >= n and results()[n - 1], seconds)
    return got or ''


def question(t, seconds=20.0):
    box = wait_until(lambda: [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant'], seconds)
    if box:
        time.sleep(1.2)  # "Run it" can't be chosen for the first moment
    return box[0][0] if box else 0


def buttons(box):
    """{text: is it the default} of a task dialog's buttons."""
    return {dlg.text_of(c).replace('&', ''): (user32.GetWindowLongW(c, -16) & 0xF) in (1, 0xF)
            for c in dlg.children(box) if dlg.class_of(c) == 'Button' and dlg.text_of(c)}


def answer(box, button, dont_ask=False):
    if dont_ask:
        user32.SendMessageW(box, TDM_CLICK_VERIFICATION, 1, None)
    user32.SendMessageW(box, TDM_CLICK_BUTTON, button, None)
    wait_until(lambda: not user32.IsWindow(box), 4.0)


def grant(t):
    panel = t.press_until(VK_X, [VK_CONTROL, VK_SHIFT], lambda: find_panel(t.hwnd))
    if not panel:
        raise RuntimeError('the AI Assistant panel did not open')
    box = user32.GetDlgItem(panel, ID_GRANT)
    user32.PostMessageW(box, BM_CLICK, 0, 0)
    t.check(wait_until(lambda: user32.SendMessageW(box, BM_GETCHECK, 0, None) == 1, 4.0), 'the session was granted')
    return panel


def idle(panel, seconds=30.0):
    return wait_until(lambda: user32.IsWindowEnabled(user32.GetDlgItem(panel, ID_SEND)), seconds)


def powershell(settings, long):
    with Live(tabs=[pane('Windows PowerShell'), pane('Command Prompt')], start_wait=6,
              settings=dict(settings, shellIntegration=True), keep=[LOG]) as t:
        log_from = os.path.getsize(LOG) if os.path.exists(LOG) else 0
        panel = grant(t)

        send(panel, 'DECLINE-TEST')
        box = question(t)
        t.check(bool(box), 'asked before running a command')
        shown = buttons(box) if box else {}
        t.check(shown.get("Don't run it") and not shown.get('Run it'), '"Don\'t run it" is the default', repr(shown))
        if box:
            dlg.shot_window('assistant-commands-ask', box)
            answer(box, SKIP)
        t.check('declined' in result(1), 'declined: the model is told', ascii(result(1)))
        idle(panel)

        send(panel, 'ASK-TEST')
        box = question(t)
        answer(box, RUN, dont_ask=True)
        got = result(1)
        t.check('ran-first' in got and got.startswith('Exit code 0.'), 'Run it: output and exit code 0 sent back',
                ascii(got[:200]))
        box = question(t)
        t.check(bool(box), 'a command that does more than look still asks')
        answer(box, RUN)
        got = result(2)
        t.check(got.startswith('Exit code 3.'), 'exit code 3 sent back', ascii(got[:200]))
        got = result(3)
        t.check('quiet-one' in got and 'Run without asking' in transcript(panel),
                '"Don\'t ask again": the next command ran without asking', ascii(got[:200]))
        box = question(t)
        t.check(bool(box), 'a risky command still asks')
        if box:
            shown = buttons(box)
            t.check(shown.get("Don't run it") and not any("Don't ask again" in b for b in shown),
                    'it defaults to "Don\'t run it" and has no "Don\'t ask again"', repr(shown))
            dlg.shot_window('assistant-commands-risky', box)
            answer(box, SKIP)
        t.check('declined' in result(4) and not os.path.exists(RISKY_FILE), 'the risky command was not run')
        idle(panel)

        send(panel, 'MANY-TEST')
        t.check(wait_until(lambda: 'has run 25 commands for this message' in transcript(panel), 150.0),
                'the 26th command of one message is refused', repr(results()[-1:]))
        ran = sum('many-' in r and r.startswith('Exit code') for r in results())
        t.check(ran == 25, '25 commands ran', str(ran))
        t.check(idle(panel), 'and the turn ended')

        send(panel, 'STOP-TEST')
        answer(question(t), RUN)  # python does more than look
        t.check(wait_until(lambda: 'tick' in transcript(panel) or 'tick' in base.dlg.text_of(panel) or
                           COUNTING[:20] in transcript(panel), 20.0), 'a long command started')
        time.sleep(4)
        began = time.time()
        user32.PostMessageW(panel, WM_COMMAND, (BN_CLICKED << 16) | ID_STOP, user32.GetDlgItem(panel, ID_STOP))
        t.check(idle(panel, 10.0) and time.time() - began < 5, 'Stop ended the wait at once')
        before = len(posts)
        send(panel, 'what happened?')
        wait_until(lambda: len(posts) > before, 20.0)
        with lock:
            told = [str(m.get('content')) for m in posts[-1]['messages'] if m.get('role') == 'tool']
        t.check(told and 'user stopped waiting' in told[-1] and 'tick' in told[-1],
                'the model was told, with the output so far', ascii(told[-1][:200]) if told else '')
        idle(panel)
        t.press(VK_C, [VK_CONTROL], 2.0)  # ends the counting

        if long:
            send(panel, 'LONG-TEST')
            answer(question(t), RUN)
            got = result(1, 150.0)
            t.check('still running after 2 minutes' in got and 'tick' in got, 'a command still running after 2 minutes',
                    ascii(got[:200]))
            idle(panel)
            t.press(VK_C, [VK_CONTROL], 2.0)

        with lock:
            posts.clear()  # so that the last message's results aren't taken for this one's
        send(panel, 'CLOSE-TEST')
        answer(question(t), RUN)
        got = result(1, 30.0)
        t.check('session' in got and ('ended' in got or 'closed' in got), 'the session closing is told to the model',
                ascii(got[:200]))
        t.check(idle(panel), 'and the turn ended')
        with open(LOG, 'rb') as f:
            f.seek(log_from)
            log = f.read().decode('utf-8', 'replace')
        lines = [l.split('\t') for l in log.splitlines()]
        t.check(any(l[2] == 'declined' and l[4] == 'echo never-run' for l in lines) and
                any(l[2] == 'ran' and l[4] == 'echo ran-first' for l in lines) and
                any(l[2] == 'exit' and l[3] == '3' for l in lines) and
                any(l[2] == 'ran (not asked)' and l[4] == 'echo quiet-one' for l in lines),
                'assistant.log has what was declined, run, and its exit code', ascii(log[:600]))
        t.shot('assistant-commands-ps')
        return t.failures


def other(settings, profile, word, integration, wait, checks):
    with Live(tabs=[pane(profile)], start_wait=wait, settings=dict(settings, shellIntegration=integration),
              keep=[LOG]) as t:
        if word == 'BASH-TEST':  # bash marks its commands itself: for this session only, ~/.bashrc is left alone
            t.run(BASH_MARKS, wait=1.5)
        panel = grant(t)
        send(panel, word)
        box = question(t)
        t.check(bool(box), profile + ': asked')
        if box:
            answer(box, RUN, dont_ask=True)
        for n, (ok, what) in enumerate(checks, 1):
            if n > 1:
                answer(question(t), RUN)
            got = result(n)
            t.check(ok(got), profile + ': ' + what, ascii(got[:300]))
        t.check(idle(panel), profile + ': the turn ended')
        t.shot('assistant-commands-' + word)
        return t.failures


def main():
    os.makedirs(FOLDER, exist_ok=True)
    if os.path.exists(RISKY_FILE):
        os.remove(RISKY_FILE)
    server = ThreadingHTTPServer(('127.0.0.1', 0), Fake)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    settings = {'assistant': {'provider': 'local', 'localServer': 'http://127.0.0.1:%d' % server.server_address[1],
                              'localModel': 'fake-model'}}
    running = subprocess.run(['wsl.exe', '-l', '--running', '-q'], capture_output=True).stdout.decode('utf-16le', 'replace')
    try:
        failures = powershell(settings, '--long' in sys.argv)
        failures += other(settings, 'Command Prompt', 'STILL-TEST', False, 5, [
            (lambda r: 'still-screen' in r and not r.startswith('Exit code'), 'done by a still screen, no exit code')])
        failures += other(settings, 'Ubuntu (WSL)', 'BASH-TEST', True, 10, [
            (lambda r: 'from-bash' in r and r.startswith('Exit code 0.'), 'output and exit code 0'),
            (lambda r: r.startswith('Exit code 4.'), 'exit code 4')])
        return failures
    finally:
        server.shutdown()
        if 'Ubuntu' not in running.split():
            subprocess.run(['wsl.exe', '-t', 'Ubuntu'], capture_output=True)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
