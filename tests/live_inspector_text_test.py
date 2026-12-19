# Live test of the Output Inspector's Text view (see live_harness.py), in the dark and light themes. A Markdown file
# is typed out in Command Prompt and the inspector opened (Ctrl+Shift+I): it reads as Markdown and opens in the Text
# view, laid out (no **, ``` or | left in the text), with the panel screenshotted; the filter marks matches and says
# how many; Tree and back to Text; then a JSON file, read as JSON in the Tree view, then shown as text; then a long
# document, where the filter scrolls to a match at its end.
# Keys and control messages are posted to the panel on DISPLAY1; the real mouse and keyboard aren't used.
#
#   python tests\live_inspector_text_test.py
import ctypes
import os
import sys
import time
from ctypes import wintypes

from live_harness import Live, pane, VK_CONTROL, VK_SHIFT, user32
from live_dialogs import children, class_of, shot_window, wait_until

VK_I = 0x49
WM_SETTEXT, WM_GETTEXT, WM_GETTEXTLENGTH, WM_COMMAND = 0x000C, 0x000D, 0x000E, 0x0111
CB_GETCOUNT, CB_SETCURSEL, CBN_SELCHANGE = 0x0146, 0x014E, 1
EM_GETFIRSTVISIBLELINE = 0x00CE
kIdFormat, kIdView, kIdRefresh, kIdFilter = 101, 102, 103, 105

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
user32.SendMessageW.restype = ctypes.c_ssize_t

FOLDER = os.path.join(os.environ['TEMP'], 'tn-live')
MARKDOWN = '''# Inspector text view

Some **bold**, *italic*, ~~struck~~ and `code` text.
A link: https://example.com/docs and [named](https://example.com/n).

```powershell
$env:PATH -split ';' | Where-Object { $_ -like '*bin*' }
Get-ChildItem -Filter *.md  # list
```

- one
- two
  - nested
- [x] done task

1. first
2. second

> A quote with `code`.

| Name | Count |
|------|------:|
| web  | 3     |
| db   | 12    |

```yaml
model: openai/qwen
port: 8080 # comment
```
'''
LONG = '# Long\n\n' + ''.join('Filler paragraph %d.\n\n' % n for n in range(150)) + 'The needle is here.\n'
JSON = '''{
  "name": "web",
  "replicas": 3,
  "ok": true,
  "tags": ["a", null]
}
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


def run(theme):
    os.makedirs(FOLDER, exist_ok=True)
    md_path = os.path.join(FOLDER, 'inspector_sample.md')
    json_path = os.path.join(FOLDER, 'inspector_sample.json')
    long_path = os.path.join(FOLDER, 'inspector_long.md')
    with open(md_path, 'w', newline='\r\n') as f:
        f.write(MARKDOWN)
    with open(json_path, 'w', newline='\r\n') as f:
        f.write(JSON)
    with open(long_path, 'w', newline='\r\n') as f:
        f.write(LONG)
    try:
        live = Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'theme': theme})
        with live as t:
            t.run('cls')
            t.run('type "%s"' % md_path, wait=2.0)
            t.press(VK_I, [VK_CONTROL, VK_SHIFT], 2.0)
            panel = wait_until(lambda: panel_of(t.hwnd), 6)
            t.check(panel, '%s: the inspector opens' % theme)
            if not panel:
                raise RuntimeError('no inspector panel')
            rich = child(panel, cls='RICHEDIT50W')
            status = child(panel, cls='Static')
            view = child(panel, ctrl_id=kIdView)
            t.check(rich and user32.IsWindowVisible(rich), '%s: Markdown opens in the Text view' % theme,
                    'view %r, status %r' % (text_of(view), text_of(status)))
            t.check(text_of(view) == 'Text' and text_of(status).startswith('Markdown'), '%s: status and view list' % theme,
                    'view %r, status %r' % (text_of(view), text_of(status)))
            body = text_of(rich)
            t.check('Inspector text view' in body and 'Some bold, italic, struck and code text.' in body,
                    '%s: headings and inline formatting laid out' % theme, ascii(body[:300]))
            t.check('**' not in body and '```' not in body and '|------' not in body,
                    '%s: no Markdown marks left in the text' % theme, ascii(body[:300]))
            t.check("Where-Object { $_ -like '*bin*' }" in body and 'model: openai/qwen' in body,
                    '%s: code blocks shown' % theme, ascii(body))
            t.check('nested' in body and 'done task' in body and '\u2611' in body, '%s: lists and a task' % theme, ascii(body))
            shot_window('inspector_text_%s' % theme, panel)
            # The filter marks matches.
            user32.SendMessageW(child(panel, ctrl_id=kIdFilter), WM_SETTEXT, 0, ctypes.c_wchar_p('code'))
            ok = wait_until(lambda: 'match' in text_of(status), 4)
            t.check(ok and ': 2 matches' in text_of(status), '%s: the filter counts matches' % theme, text_of(status))
            shot_window('inspector_text_%s_filter' % theme, panel)
            user32.SendMessageW(child(panel, ctrl_id=kIdFilter), WM_SETTEXT, 0, ctypes.c_wchar_p(''))
            time.sleep(0.6)
            # Tree (the first view), and back to Text (the last).
            views = user32.SendMessageW(view, CB_GETCOUNT, 0, None)
            t.check(views == 3, '%s: Tree, Table and Text offered for Markdown with a table' % theme, str(views))
            choose(panel, kIdView, 0)
            tree = child(panel, cls='SysTreeView32')
            t.check(user32.IsWindowVisible(tree) and not user32.IsWindowVisible(rich), '%s: Tree view' % theme)
            choose(panel, kIdView, views - 1)
            t.check(user32.IsWindowVisible(rich) and not user32.IsWindowVisible(tree), '%s: back to Text' % theme)
            # JSON: read as JSON, in the Tree view; Text shows it with its colours.
            t.run('cls')
            t.run('type "%s"' % json_path, wait=2.0)
            user32.SendMessageW(panel, WM_COMMAND, kIdRefresh, child(panel, ctrl_id=kIdRefresh))
            time.sleep(1.0)
            t.check(text_of(status).startswith('JSON'), '%s: JSON read' % theme, text_of(status))
            t.check(text_of(view) == 'Tree', '%s: JSON opens in the Tree view' % theme, text_of(view))
            choose(panel, kIdView, user32.SendMessageW(view, CB_GETCOUNT, 0, None) - 1)
            t.check(user32.IsWindowVisible(rich) and text_of(view) == 'Text', '%s: JSON in the Text view' % theme,
                    text_of(view))
            body = text_of(rich)
            t.check('"replicas": 3' in body and '"tags": ["a", null]' in body, '%s: JSON shown as text' % theme, ascii(body))
            shot_window('inspector_text_%s_json' % theme, panel)
            # A long document: the filter scrolls to a match far down.
            t.run('cls')
            t.run('type "%s"' % long_path, wait=2.0)
            user32.SendMessageW(panel, WM_COMMAND, kIdRefresh, child(panel, ctrl_id=kIdRefresh))
            time.sleep(1.0)
            t.check(text_of(status).startswith('Markdown') and text_of(view) == 'Text', '%s: a long document as text' % theme,
                    'view %r, status %r' % (text_of(view), text_of(status)))
            top = user32.SendMessageW(rich, EM_GETFIRSTVISIBLELINE, 0, None)
            user32.SendMessageW(child(panel, ctrl_id=kIdFilter), WM_SETTEXT, 0, ctypes.c_wchar_p('needle'))
            wait_until(lambda: 'match' in text_of(status), 4)
            line = user32.SendMessageW(rich, EM_GETFIRSTVISIBLELINE, 0, None)
            t.check(': 1 match' in text_of(status) and top == 0 and line > 50, '%s: the filter scrolls to a match far down' % theme,
                    'first line %d then %d, status %r' % (top, line, text_of(status)))
            shot_window('inspector_text_%s_scrolled' % theme, panel)
        return live.failures or (0 if live.checks else 1)
    finally:
        for p in (md_path, json_path, long_path):
            try:
                os.remove(p)
            except OSError:
                pass


def main():
    failures = 0
    for theme in ('dark', 'light'):
        failures += run(theme) or 0
    print('FAILED %d' % failures if failures else 'all passed')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
