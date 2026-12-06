# Live test of named workspaces, in the running program (see live_harness.py):
#
#   - two sessions open (Command Prompt and Windows PowerShell, each in a folder of its own) are saved from the command
#     palette as a workspace: workspaces.json gets it, with both sessions and their folders;
#   - opening it from the palette adds its two sessions to those open (saved again: four);
#   - a second Termi-nous started with --workspace hands it to the one running, which adds them again (six);
#   - the Jump List gets a task for it (--workspace "Live WS");
#   - deleting from the palette takes them out of workspaces.json, and the Jump List's task with them.
#
# workspaces.json is put back as it was (it is removed if it wasn't there).
#
#   python tests\live_workspaces_test.py
import json
import os
import subprocess
import time

from live_harness import CTRL, SHIFT, VK_RETURN, Live, pane, user32

VK_P = 0x50
WM_HOTKEY = 0x0312
OUT = os.path.join(os.environ['TEMP'], 'tn-live')
DIR_A = os.path.join(OUT, 'ws one')
DIR_B = os.path.join(OUT, 'ws two')
for d in (DIR_A, DIR_B):
    os.makedirs(d, exist_ok=True)
BOOK = os.path.join(os.environ['APPDATA'], 'Termi-nous', 'workspaces.json')
JUMP = os.path.join(os.environ['APPDATA'], 'Microsoft', 'Windows', 'Recent', 'CustomDestinations')


def wait_until(condition, seconds=6.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def book():
    try:
        with open(BOOK, encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def find(name):
    for w in book().get('workspaces', []):
        if w.get('name') == name:
            return w
    return None


def cwds(node, out):
    if node.get('type') == 'split':
        cwds(node['first'], out)
        cwds(node['second'], out)
    else:
        out.append(node.get('cwd'))
    return out


def jump_list_has(text, since):
    wanted = text.encode('utf-16-le')
    for name in os.listdir(JUMP):
        path = os.path.join(JUMP, name)
        if os.path.getmtime(path) >= since and wanted in open(path, 'rb').read():
            return True
    return False


def palette(t, text):
    t.press(VK_P, CTRL + SHIFT, 0.8)
    t.send_text(text)
    time.sleep(0.6)
    t.press(VK_RETURN, wait=1.0)


def save_as(t, name):
    palette(t, 'Save the Open Sessions')
    t.send_text(name)
    time.sleep(0.4)
    t.press(VK_RETURN, wait=1.2)


tabs = [pane('Command Prompt', cwd=DIR_A), pane('Windows PowerShell', cwd=DIR_B)]
with Live(tabs=tabs, start_wait=5, keep=[BOOK]) as t:
    started = time.time() - 2
    if os.path.exists(BOOK):
        os.remove(BOOK)  # put back afterwards
    before = user32.GetForegroundWindow()
    try:
        save_as(t, '  Live WS ')
        t.shot('ws-saved')
        ws = find('Live WS')
        t.check(ws is not None and len(ws['tabs']) == 2, 'saved the two open sessions as "Live WS" (name trimmed)',
                json.dumps(book())[:300])
        if ws:
            folders = [cwds(tab['tree'], []) for tab in ws['tabs']]
            t.check(folders == [[DIR_A], [DIR_B]], 'with each session\'s folder', repr(folders))
        t.check(wait_until(lambda: jump_list_has('--workspace "Live WS"', started)), 'the Jump List has a task for it')

        palette(t, 'Open Workspace: Live WS')
        time.sleep(2.0)
        t.shot('ws-opened')
        save_as(t, 'After open')
        after = find('After open')
        t.check(after is not None and len(after['tabs']) == 4, 'opening it added its two sessions (four open)',
                after and str(len(after['tabs'])))

        # A second copy hands --workspace to this one.
        second = subprocess.Popen([t.exe, '--workspace', 'live ws'])
        try:
            second.wait(10)
        except subprocess.TimeoutExpired:
            second.kill()
        t.check(second.returncode == 0, 'the second copy handed --workspace over and exited')
        time.sleep(2.5)
        user32.PostMessageW(t.hwnd, WM_HOTKEY, 1, 0)  # it came to the front: dismissed, it gives the focus back
        wait_until(lambda: user32.GetForegroundWindow() not in (t.hwnd, t.bar()), 3.0)
        save_as(t, 'After command line')
        after2 = find('After command line')
        t.check(after2 is not None and len(after2['tabs']) == 6, '--workspace (in another case) added them again (six)',
                after2 and str(len(after2['tabs'])))

        for name in ('After command line', 'After open', 'Live WS'):
            palette(t, 'Delete Workspace: ' + name)
        t.shot('ws-deleted')
        t.check(book().get('workspaces') == [], 'deleting from the palette emptied workspaces.json',
                json.dumps(book())[:200])
        time.sleep(1.0)
        t.check(not jump_list_has('--workspace "Live WS"', 0), 'and the Jump List\'s task went with it')
    finally:
        if before and user32.GetForegroundWindow() in (t.hwnd, t.bar()):
            user32.SetForegroundWindow(before)
    failures = t.failures
raise SystemExit(1 if failures else 0)
