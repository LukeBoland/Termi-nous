# Live test of the Output Inspector reading inside one fenced code block, in the running program (see
# live_harness.py): an AI agent's answer that is a single ```yaml block (fences included) is typed out in Command
# Prompt, and the inspector, with Any format, reads it as YAML and says "(inside a yaml code block)", with its keys in
# the Tree; choosing Markdown shows it as one code (yaml) block. The same block without its closing fence (a selection
# that stops short) still reads as YAML; a block with no language and JSON inside reads as JSON.
# Keys and control messages are posted to the panel on DISPLAY1; the real mouse and keyboard aren't used.
#
#   python tests\live_inspector_fence_test.py
import ctypes
import os
import time
from ctypes import wintypes

from live_harness import Live, pane, VK_CONTROL, VK_SHIFT, user32
from live_dialogs import children, class_of, shot_window, wait_until

VK_I = 0x49
WM_GETTEXT, WM_GETTEXTLENGTH, WM_COMMAND = 0x000D, 0x000E, 0x0111
CB_GETCOUNT, CB_SETCURSEL, CBN_SELCHANGE = 0x0146, 0x014E, 1
TVM_GETCOUNT = 0x1105
kIdFormat, kIdView, kIdRefresh = 101, 102, 103
FORMAT_ANY, FORMAT_MARKDOWN = 0, 5

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
user32.SendMessageW.restype = ctypes.c_ssize_t

FOLDER = os.path.join(os.environ['TEMP'], 'tn-live', 'inspector-fence')
YAML_BLOCK = '''```yaml
# aider settings
model: openai/qwen2.5-coder
weak-model: openai/qwen2.5-coder
openai-api-base: http://127.0.0.1:8080/v1
map-tokens: 1024
auto-commits: false
```
'''
NO_CLOSE = YAML_BLOCK[:YAML_BLOCK.rindex('```')]
JSON_BLOCK = '''```
{"name": "web", "replicas": 3, "ok": true}
```
'''


def text_of(h):
    n = user32.SendMessageW(h, WM_GETTEXTLENGTH, 0, None)
    buf = ctypes.create_unicode_buffer(n + 2)
    user32.SendMessageW(h, WM_GETTEXT, n + 1, ctypes.cast(buf, ctypes.c_void_p).value)
    return buf.value


def panel_of(main):
    for h in children(main):
        if class_of(h) == 'TermiNousInspectorPanel' and user32.IsWindowVisible(h):
            return h
    return None


def child(panel, cls=None, ctrl_id=None):
    for h in children(panel):
        if cls and class_of(h) != cls:
            continue
        if ctrl_id is not None and user32.GetDlgCtrlID(h) != ctrl_id:
            continue
        return h
    return None


def choose(panel, ctrl_id, index):
    combo = child(panel, ctrl_id=ctrl_id)
    user32.SendMessageW(combo, CB_SETCURSEL, index, None)
    user32.SendMessageW(panel, WM_COMMAND, (CBN_SELCHANGE << 16) | ctrl_id, combo)
    time.sleep(0.8)


def main():
    os.makedirs(FOLDER, exist_ok=True)
    files = {}
    for name, text in (('block.md', YAML_BLOCK), ('noclose.md', NO_CLOSE), ('json.md', JSON_BLOCK)):
        files[name] = os.path.join(FOLDER, name)
        with open(files[name], 'w', newline='\r\n') as f:
            f.write(text)
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5) as t:
            t.run('cls')
            t.run('type "%s"' % files['block.md'], wait=2.0)
            t.press(VK_I, [VK_CONTROL, VK_SHIFT], 2.0)
            panel = wait_until(lambda: panel_of(t.hwnd), 6)
            t.check(panel, 'the inspector opens')
            if not panel:
                return t.failures
            status = child(panel, cls='Static')
            view = child(panel, ctrl_id=kIdView)
            tree = child(panel, cls='SysTreeView32')
            refresh = lambda: (user32.SendMessageW(panel, WM_COMMAND, kIdRefresh, child(panel, ctrl_id=kIdRefresh)),
                               time.sleep(1.0))
            t.check(text_of(status).startswith('YAML') and '(inside a yaml code block)' in text_of(status),
                    'Any format: read as YAML inside a yaml code block', text_of(status))
            t.check(text_of(view) == 'Tree' and user32.SendMessageW(tree, TVM_GETCOUNT, 0, None) >= 5,
                    'its keys are in the Tree', 'view %r, %d items' % (text_of(view), user32.SendMessageW(tree, TVM_GETCOUNT, 0, None)))
            shot_window('inspector_fence_yaml', panel)

            choose(panel, kIdFormat, FORMAT_MARKDOWN)
            rich = child(panel, cls='RICHEDIT50W')
            body = text_of(rich) if rich else ''
            t.check(text_of(status).startswith('Markdown'), 'Markdown chosen: read as Markdown', text_of(status))
            shown = text_of(view)
            if shown != 'Text':
                choose(panel, kIdView, user32.SendMessageW(view, CB_GETCOUNT, 0, None) - 1)
                body = text_of(rich)
            t.check('model: openai/qwen2.5-coder' in body and '```' not in body,
                    'as Markdown: the block laid out as code, without its fences', ascii(body[:200]))
            choose(panel, kIdView, 0)
            t.check(user32.SendMessageW(tree, TVM_GETCOUNT, 0, None) >= 1 and user32.IsWindowVisible(tree),
                    'as Markdown: the Tree has the block', str(user32.SendMessageW(tree, TVM_GETCOUNT, 0, None)))
            shot_window('inspector_fence_markdown_tree', panel)
            choose(panel, kIdFormat, FORMAT_ANY)

            t.run('cls')
            t.run('type "%s"' % files['noclose.md'], wait=2.0)
            refresh()
            t.check(text_of(status).startswith('YAML') and 'yaml code block' in text_of(status),
                    'without the closing fence: still YAML', text_of(status))

            t.run('cls')
            t.run('type "%s"' % files['json.md'], wait=2.0)
            refresh()
            t.check(text_of(status).startswith('JSON') and 'code block' in text_of(status),
                    'a block with no language holding JSON: JSON', text_of(status))
            return t.failures
    finally:
        for p in files.values():
            if os.path.exists(p):
                os.remove(p)
        os.rmdir(FOLDER)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
