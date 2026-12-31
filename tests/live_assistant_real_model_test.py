# Live test of the AI Assistant's tools and Markdown with a real model (see live_harness.py): llama.cpp's server for the
# first .gguf found, started from the AI Agents tab in one tab, and a Windows PowerShell session granted in another:
#
#   - asked to run a command, the model calls run_command itself, and says what it printed;
#   - asked to use python's prompt, it presses the keys itself (send_keys), and says what it came to;
#   - asked for a command in a code block, the answer is laid out (no ``` left), as it streamed.
#
# Every question the assistant asks is read first: only `echo` of the test's word and the keys python needs are allowed;
# anything else the model comes up with is declined. Needs llama.cpp and a model (see live_local_models_test.py); a big
# model takes minutes to load and answer.
#
#   python tests\live_assistant_real_model_test.py
import os
import re
import time

import live_dialogs as dlg
from live_assistant_commands_test import LOG, RUN, SKIP, answer, grant, idle
from live_assistant_keys_shells_test import send, transcript
from live_harness import Live, pane
from live_local_models_test import LLAMA_PORTS, health, llama_profiles, port_free, wait_until

WORD = 'zebra-4417'


def converse(t, panel, message, allowed, seconds=420.0):
    """Sends `message`; answers each question by whether what it would do matches `allowed`. What was added to the
    transcript, or None if it went on too long."""
    start = len(transcript(panel))
    send(panel, message)
    time.sleep(1.5)
    deadline = time.time() + seconds
    while time.time() < deadline:
        boxes = [d for d in dlg.dialogs_of(t.proc.pid) if d[1] == 'AI Assistant']
        if boxes:
            time.sleep(1.2)
            wants = transcript(panel)
            wants = wants[wants.rfind('Wants to'):]
            fine = re.search(allowed, wants) is not None and not re.search(r'[;&|<>`$]|\b(rm|del|rmdir|ri)\b|Remove-', wants)
            print('       %s: %s' % ('allowed' if fine else 'DECLINED', ascii(wants[:200])), flush=True)
            answer(boxes[0][0], RUN if fine else SKIP)
        elif idle(panel, 0.1):
            time.sleep(1.0)
            if idle(panel, 0.1) and not dlg.dialogs_of(t.proc.pid):
                return transcript(panel)[start:]
        time.sleep(0.4)
    return None


def main():
    if not all(port_free(p) for p in LLAMA_PORTS):
        raise SystemExit('Something already answers on port 9931 or 8080.')
    profiles = llama_profiles()
    if not profiles:
        return 1
    settings = {'assistant': {'provider': 'local', 'localServer': '', 'localModel': ''}, 'shellIntegration': True}
    with Live(tabs=[pane('Windows PowerShell'), pane(profiles[1])], start_wait=6, settings=settings, keep=[LOG]) as t:
        if not t.check(wait_until(health, 600.0, 2.0), 'llama-server is up with %s' % profiles[2]):
            return t.failures
        panel = grant(t)
        said = converse(t, panel, 'Use the run_command tool to run exactly this command: echo %s   Then tell me in one '
                        'short sentence what it printed.' % WORD, r'echo ["\']?' + WORD)
        t.check(said is not None and 'Ran (exit code 0)' in said, 'the model ran a command itself', ascii((said or '')[-600:]))
        after = (said or '').rsplit('sent back', 1)[-1]
        t.check(WORD in after, 'and said what it printed', ascii(after[:300]))
        t.shot('assistant-real-command')

        said = converse(t, panel, 'Now use the send_keys tool: start python, type print(6*7) at its prompt and press '
                        'Enter, then leave it with exit(). Tell me the number it printed.', r'python|print|exit|quit|Enter|Ctrl')
        t.check(said is not None and said.count('Pressed') >= 2, 'the model pressed keys itself', ascii((said or '')[-600:]))
        t.check('42' in (said or '').rsplit('sent back', 1)[-1], 'and said what it came to', ascii((said or '')[-300:]))
        t.shot('assistant-real-keys')

        said = converse(t, panel, 'Without using any tool, give me a PowerShell command that lists the files in this '
                        'folder, in a fenced code block, with one bold word in the sentence before it.', r'(?!)')
        t.check(said is not None and re.search(r'Get-ChildItem|\bdir\b|\bls\b|\bgci\b', said) and '```' not in said and
                '**' not in said, 'its Markdown is laid out', ascii((said or '')[-500:]))
        t.shot('assistant-real-markdown')
        failures = t.failures
    ended = bool(wait_until(lambda: not health(), 20.0))
    print('%s closing Termi-nous ended the server' % ('ok    ' if ended else 'FAILED'), flush=True)
    return failures + (not ended)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
