# Live test of the Output Inspector's Pretty-print, in the running program (see live_harness.py): real output from
# Python (print of a dict), Node (console.log of an object) and PHP (print_r, var_dump, var_export), and minified
# JSON and JSON Lines, are typed out in Command Prompt and read by the inspector. Each must read as the right format
# (Variable dump (Python), (JavaScript), (PHP), JSON, JSON Lines) and open in the Text view; the right-click menu must
# have Pretty-print; choosing it must lay the text out on more lines, changing only whitespace; choosing it again
# must show the text as read; and it must stay on for the next text read.
# Messages are posted or sent to the panel on DISPLAY1; the real mouse and keyboard aren't used.
#
#   python tests\live_inspector_pretty_test.py
import ctypes
import os
import re
import subprocess
import time
from ctypes import wintypes

from live_harness import Live, pane, VK_CONTROL, VK_SHIFT, user32
from live_dialogs import children, class_of, shot_window, wait_until

VK_I, VK_DOWN, VK_RETURN = 0x49, 0x28, 0x0D
WM_GETTEXT, WM_GETTEXTLENGTH, WM_COMMAND, WM_KEYDOWN, WM_CONTEXTMENU = 0x000D, 0x000E, 0x0111, 0x0100, 0x007B
CB_GETCOUNT, CB_SETCURSEL, CBN_SELCHANGE = 0x0146, 0x014E, 1
MN_GETHMENU = 0x01E1
kIdView, kIdRefresh = 102, 103

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]

FOLDER = os.path.join(os.environ['TEMP'], 'tn-live', 'inspector-pretty')
PY = ("d = {'name': 'web', 'ports': [80, 443], 'env': {'DEBUG': True, 'PATH': '/usr/bin:/bin'}, 'owner': None, "
      "'tags': ['a', 'b'], 'nested': {'x': [1, {'y': 2}], 'note': \"it's here\"}}; print(d)")
NODE = ("console.log({ name: 'web', ports: [80, 443], env: { DEBUG: true, PATH: '/usr/bin:/bin' }, owner: undefined, "
        "run() {}, nested: { x: [1, { y: 2 }], when: null } })")
PHP_DATA = "$a = ['name' => 'web', 'ports' => [80, 443], 'env' => ['DEBUG' => true, 'PATH' => '/usr/bin:/bin'], 'owner' => null];"
JSON = '{"name":"web","ports":[80,443],"env":{"DEBUG":true,"PATH":"/usr/bin:/bin"},"owner":null,"tags":["a","b"]}\n'
JSONL = '{"id":1,"name":"web","ports":[80,443]}\n{"id":2,"name":"db","ports":[5432]}\n'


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


def lparam(x, y):
    return ((y & 0xFFFF) << 16) | (x & 0xFFFF)


def menu_window():
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(h, _):
        if class_of(h) == '#32768' and user32.IsWindowVisible(h):
            found.append(h)
        return True
    user32.EnumWindows(each, 0)
    return found[0] if found else None


def choose_from_menu(panel, rich, name):
    """Opens the text's right-click menu and chooses name; gives [(label, checked)] of its items, or None."""
    r = wintypes.RECT()
    user32.GetWindowRect(rich, ctypes.byref(r))
    user32.PostMessageW(panel, WM_CONTEXTMENU, rich, lparam(r.left + 80, r.top + 80))
    menu_hwnd = wait_until(menu_window, 4)
    if not menu_hwnd:
        return None
    menu = user32.SendMessageW(menu_hwnd, MN_GETHMENU, 0, None)
    items, downs, found = [], 0, False
    for i in range(user32.GetMenuItemCount(menu)):
        buf = ctypes.create_unicode_buffer(128)
        user32.GetMenuStringW(menu, i, buf, 128, 0x0400)  # MF_BYPOSITION
        state = user32.GetMenuState(menu, i, 0x0400)
        if state & 0x0800:  # a separator
            continue
        label = buf.value.split('\t')[0]
        items.append((label, bool(state & 0x0008)))  # MF_CHECKED
        if not found:
            downs += 1
            found = label == name
    if not found:
        user32.PostMessageW(menu_hwnd, WM_KEYDOWN, 0x1B, None)  # Esc
    else:
        for _ in range(downs):
            user32.PostMessageW(menu_hwnd, WM_KEYDOWN, VK_DOWN, None)
            time.sleep(0.1)
        user32.PostMessageW(menu_hwnd, WM_KEYDOWN, VK_RETURN, None)
    wait_until(lambda: not menu_window(), 3)
    time.sleep(0.5)
    return items


def norm(s):
    """Line breaks as \\n, without spaces at line ends or blank lines around."""
    return '\n'.join(l.rstrip() for l in s.replace('\r\n', '\n').replace('\r', '\n').strip('\n').split('\n'))


def squeeze(s):
    return re.sub(r'\s+', '', s)


def run(cmd, stdin=None):
    return subprocess.run(cmd, capture_output=True, text=True, input=stdin, check=True).stdout


def main():
    os.makedirs(FOLDER, exist_ok=True)
    # Real output from each program, in the order read: (file, text, status it must start with).
    cases = [
        ('python.txt', run(['python', '-c', PY]), 'Variable dump (Python)'),
        ('node.txt', run(['node', '-e', NODE]), 'Variable dump (JavaScript)'),
        ('print_r.txt', run(['php', '-r', PHP_DATA + ' print_r($a);']), 'Variable dump (PHP)'),
        ('var_dump.txt', run(['php', '-r', PHP_DATA + ' var_dump($a);']), 'Variable dump (PHP)'),
        ('var_export.txt', run(['php', '-r', PHP_DATA + ' var_export($a);']), 'Variable dump (PHP)'),
        ('json.txt', JSON, 'JSON'),
        ('jsonl.txt', JSONL, 'JSON Lines'),
    ]
    paths = []
    for name, text, _ in cases:
        paths.append(os.path.join(FOLDER, name))
        with open(paths[-1], 'w', newline='\r\n') as f:
            f.write(text)
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'theme': 'dark', 'scrollback': 5000}) as t:
            panel = None
            pretty_on = False
            for (name, text, want), path in zip(cases, paths):
                t.run('cls')
                t.run('type "%s"' % path, wait=2.0)
                if not panel:
                    t.press(VK_I, [VK_CONTROL, VK_SHIFT], 2.0)
                    panel = wait_until(lambda: panel_of(t.hwnd), 6)
                    t.check(panel, 'the inspector opens')
                    if not panel:
                        return t.failures
                else:
                    user32.SendMessageW(panel, WM_COMMAND, kIdRefresh, child(panel, ctrl_id=kIdRefresh))
                    time.sleep(1.0)
                status, view, rich = child(panel, cls='Static'), child(panel, ctrl_id=kIdView), child(panel, cls='RICHEDIT50W')
                t.check(text_of(status).startswith(want), '%s: read as %s' % (name, want), text_of(status))
                if text_of(view) != 'Text':  # JSON opens in the Tree: Text is the last view
                    combo = view
                    user32.SendMessageW(combo, CB_SETCURSEL, user32.SendMessageW(combo, CB_GETCOUNT, 0, None) - 1, None)
                    user32.SendMessageW(panel, WM_COMMAND, (CBN_SELCHANGE << 16) | kIdView, combo)
                    time.sleep(0.8)
                shown = norm(text_of(rich))
                one_line = '\n' not in text.strip()

                def laid_out(got, label):
                    lines = got.split('\n')
                    t.check(squeeze(got) == squeeze(text) and (len(lines) > 2 if one_line else True),
                            '%s: %s, only whitespace changed' % (name, label), '%d lines: %s' % (len(lines), ascii(got[:400])))
                    t.check(all(len(l) <= 80 for l in lines) or name.startswith('json'),
                            '%s: no laid-out line over 80 columns' % name, ascii(max(lines, key=len)))
                if pretty_on:
                    laid_out(shown, 'Pretty-print still on from the text before')
                    items = choose_from_menu(panel, rich, 'Pretty-print')
                    t.check(items and ('Pretty-print', True) in items, '%s: Pretty-print ticked in the menu' % name, repr(items))
                    pretty_on = False
                    t.check(norm(text_of(rich)) == norm(text), '%s: chosen again, shown as read' % name, ascii(norm(text_of(rich))[:300]))
                else:
                    t.check(shown == norm(text), '%s: the text as read' % name, ascii(shown[:300]))
                    items = choose_from_menu(panel, rich, 'Pretty-print')
                    t.check(items and ('Pretty-print', False) in items, '%s: Pretty-print in the menu, not ticked' % name, repr(items))
                    pretty_on = True
                    laid_out(norm(text_of(rich)), 'Pretty-print lays it out')
                print('---', name, '(Pretty-print %s)' % ('on' if pretty_on else 'off'))
                print(norm(text_of(rich)))
                shot_window('inspector_pretty_' + name.split('.')[0], panel)
            return t.failures
    finally:
        for p in paths:
            if os.path.exists(p):
                os.remove(p)
        os.rmdir(FOLDER)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
