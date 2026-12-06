# Live test of Foundry Local (ONNX Runtime) with Termi-nous's AI Assistant: starts tools/foundry_local_server.py
# (qwen2.5-0.5b on the CPU), checks foundry-local.json, opens Termi-nous with provider "local" and no server or model
# set so it discovers 127.0.0.1:5272 and picks the loaded model, streams a two-turn chat in the AI Assistant panel,
# checks Foundry Local's error for an unloaded catalog model, and stops the server checking that foundry-local.json is
# removed.
#
# Needs foundry-local-sdk installed (or in out\fl) and no Termi-nous already running.
#
#   python tests\live_foundry_test.py
import ctypes
import json
import os
import re
import signal
import subprocess
import sys
import time
import urllib.error
import urllib.request
from ctypes import wintypes

from live_harness import Live, VK_CONTROL, VK_SHIFT, pane, user32

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRIPT = os.path.join(ROOT, 'tools', 'foundry_local_server.py')
LOCAL_SDK = os.path.join(ROOT, 'out', 'fl')

VK_X = 0x58
WM_COMMAND = 0x0111
WM_GETTEXT = 0x000D
WM_GETTEXTLENGTH = 0x000E
WM_SETTEXT = 0x000C
BN_CLICKED = 0

ID_TRANSCRIPT = 100
ID_INPUT = 101
ID_SEND = 102
ID_STATUS = 109
ID_MODEL = 110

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
    buf = ctypes.create_unicode_buffer(text)
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, buf)


def wait_until(cond, seconds=30.0, step=0.2):
    deadline = time.time() + seconds
    while time.time() < deadline:
        val = cond()
        if val:
            return val
        time.sleep(step)
    return cond()


def http_json(url, payload=None, timeout=15.0):
    data = json.dumps(payload).encode('utf-8') if payload is not None else None
    headers = {'Content-Type': 'application/json'} if data is not None else {}
    req = urllib.request.Request(url, data=data, headers=headers)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return resp.status, json.loads(resp.read().decode('utf-8'))
    except urllib.error.HTTPError as e:
        raw = e.read().decode('utf-8', errors='replace')
        try:
            body = json.loads(raw)
        except Exception:
            body = raw
        return e.code, body


def start_foundry_server(model='qwen2.5-0.5b', timeout=240.0):
    env = os.environ.copy()
    if os.path.isdir(LOCAL_SDK):
        env['PYTHONPATH'] = LOCAL_SDK + (os.pathsep + env['PYTHONPATH'] if env.get('PYTHONPATH') else '')
    proc = subprocess.Popen(
        [sys.executable, '-u', SCRIPT, model],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        env=env,
        creationflags=subprocess.CREATE_NEW_PROCESS_GROUP,
    )
    served_model = None
    served_url = None
    lines = []
    deadline = time.time() + timeout
    while time.time() < deadline:
        line = proc.stdout.readline()
        if not line:
            if proc.poll() is not None:
                break
            time.sleep(0.1)
            continue
        line = line.strip()
        if line:
            lines.append(line)
            print('  [foundry]', line, flush=True)
        m = re.match(r'^Serving\s+(\S+)\s+at\s+(\S+)', line)
        if m:
            served_model = m.group(1)
            served_url = m.group(2).rstrip(',.')
            break
    if not served_model:
        proc.terminate()
        raise RuntimeError('Foundry Local server did not start serving:\n' + '\n'.join(lines[-20:]))
    return proc, served_model, served_url


def stop_foundry_server(proc):
    if proc.poll() is not None:
        return proc.returncode
    try:
        proc.send_signal(signal.CTRL_BREAK_EVENT)
        return proc.wait(timeout=20)
    except Exception:
        proc.terminate()
        try:
            return proc.wait(timeout=10)
        except Exception:
            proc.kill()
            return proc.wait()


def main():
    state_file = os.path.join(os.environ['APPDATA'], 'Termi-nous', 'foundry-local.json')
    proc, model_id, url = start_foundry_server('qwen2.5-0.5b')
    failures = 0
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5,
                  settings={'assistant': {'provider': 'local'}}) as t:
            # 1. State file written with URL and loaded model id.
            t.check(os.path.exists(state_file), 'foundry-local.json exists while server runs')
            state = {}
            if os.path.exists(state_file):
                with open(state_file, encoding='utf-8') as f:
                    state = json.load(f)
            t.check(state.get('model') == model_id and '5272' in state.get('url', ''),
                    'foundry-local.json names the served model and port 5272', str(state))

            # 2. /v1/models lists catalog including the loaded model.
            status, models_body = http_json(url.rstrip('/') + '/v1/models')
            ids = [m.get('id', '') for m in models_body.get('data', [])] if isinstance(models_body, dict) else []
            t.check(status == 200 and model_id in ids and len(ids) >= 2,
                    'Foundry Local /v1/models lists catalog models including the loaded one',
                    'status=%s count=%d' % (status, len(ids)))

            # 3. Open AI Assistant panel with no localServer/localModel configured.
            t.press(VK_X, [VK_CONTROL, VK_SHIFT], 1.5)
            panel = wait_until(lambda: find_panel(t.hwnd), 5.0)
            t.check(bool(panel), 'AI Assistant panel opened')
            if not panel:
                return 1

            transcript = user32.GetDlgItem(panel, ID_TRANSCRIPT)
            inp = user32.GetDlgItem(panel, ID_INPUT)
            send_btn = user32.GetDlgItem(panel, ID_SEND)
            status_lbl = user32.GetDlgItem(panel, ID_STATUS)
            model_lbl = user32.GetDlgItem(panel, ID_MODEL)
            t.check(all([transcript, inp, send_btn, status_lbl, model_lbl]), 'all assistant controls found')

            def ask(prompt, tag):
                before_len = len(get_text(transcript))
                set_text(inp, prompt)
                user32.PostMessageW(panel, WM_COMMAND, (BN_CLICKED << 16) | ID_SEND, send_btn)
                # Wait for Send to disable (job started) or status to change, then wait for Send to re-enable.
                wait_until(lambda: not user32.IsWindowEnabled(send_btn), 5.0, 0.05)
                done = wait_until(lambda: bool(user32.IsWindowEnabled(send_btn)), 60.0, 0.25)
                time.sleep(0.3)
                t.shot(tag)
                st = get_text(status_lbl)
                tr = get_text(transcript)
                return done, st, tr[before_len:], get_text(model_lbl)

            def reply_after_speaker(added):
                marker = 'Local model'
                idx = added.find(marker)
                return added[idx + len(marker):].strip() if idx != -1 else ''

            # 4. Turn 1: discovers 127.0.0.1:5272 and picks loaded model from foundry-local.json.
            done1, st1, added1, mod1 = ask('Reply with just the single word: PONG', 'foundry-turn1')
            ans1 = reply_after_speaker(added1)
            t.check(done1 and 'Not answered' not in st1 and 'Stopped' not in st1 and ' - ' in st1,
                    'turn 1 completed cleanly through Foundry Local', 'status=%r' % (st1,))
            t.check(model_id in mod1 and model_id in st1,
                    'assistant auto-selected the loaded Foundry Local model',
                    'model_lbl=%r status=%r' % (mod1, st1))
            t.check(bool(ans1) and 'PONG' in ans1.upper() and 'must be loaded' not in added1.lower(),
                    'turn 1 streamed an answer from Foundry Local', 'ans=%r' % (ans1[:200],))

            # 5. Turn 2: multi-turn conversation keeps working.
            done2, st2, added2, _ = ask('Now reply with just the word: OK', 'foundry-turn2')
            ans2 = reply_after_speaker(added2)
            t.check(done2 and 'Not answered' not in st2 and ' - ' in st2 and bool(ans2),
                    'turn 2 completed cleanly in the same chat', 'status=%r ans=%r' % (st2, ans2[:200]))

            # 6. Unloaded catalog model returns HTTP 400 with "must be loaded" (matching AiCore::ErrorText).
            unloaded = next((m for m in ids if m != model_id and 'embed' not in m.lower() and 'whisper' not in m.lower()), None)
            if unloaded:
                err_status, err_body = http_json(
                    url.rstrip('/') + '/v1/chat/completions',
                    {'model': unloaded, 'messages': [{'role': 'user', 'content': 'hi'}], 'stream': False},
                )
                err_text = json.dumps(err_body) if not isinstance(err_body, str) else err_body
                t.check(err_status == 400 and 'must be loaded' in err_text.lower(),
                        'unloaded Foundry Local catalog model returns HTTP 400 "must be loaded"',
                        'model=%s status=%s body=%r' % (unloaded, err_status, err_text[:200]))
        failures = t.failures
    finally:
        rc = stop_foundry_server(proc)
        print('  [foundry] stopped with exit code', rc, flush=True)

    # 7. State file removed after server exits.
    if os.path.exists(state_file):
        print('FAIL: foundry-local.json still present after server stopped')
        failures += 1
    else:
        print('PASS: foundry-local.json removed on server shutdown')
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
