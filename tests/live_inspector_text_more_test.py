# Live test of the Output Inspector's Text view, beyond live_inspector_text_test.py (see live_harness.py):
#   - links: the mouse over a web link shows its address in the status line (it isn't clicked, so no browser opens);
#     clicking a file: link opens nothing (a banner says only http, https and mailto links open; screenshotted);
#   - the right-click menu: Select all, Copy, Copy as HTML and Copy Markdown, each checked on the clipboard (put back
#     afterwards), and the menu from the keyboard at the caret;
#   - a long real answer (the AI Agents plugin's README) and a large file (every plugin README, about 500 KB) laid out
#     as text, how long that takes, the filter over it, and the window made smaller and back while it's shown (by its
#     panelWidthPercent and panelHeightPercent settings and Reload settings.json, as Termi-nous's window is sized
#     by them);
#   - the high contrast theme (screenshotted, code in the theme's text colour).
# Messages are posted or sent to the panel on DISPLAY1; the real mouse and keyboard aren't used.
#
#   python tests\live_inspector_text_more_test.py
import ctypes
import glob
import json
import os
import sys
import time
from ctypes import wintypes

import psutil

from live_harness import Live, pane, VK_CONTROL, VK_SHIFT, user32, get_clipboard, set_clipboard
from live_dialogs import Remote, children, class_of, shot_window, wait_until

kernel32 = ctypes.windll.kernel32
VK_I, VK_P, VK_DOWN, VK_RETURN, VK_ESCAPE = 0x49, 0x50, 0x28, 0x0D, 0x1B
WM_SETTEXT, WM_GETTEXT, WM_GETTEXTLENGTH, WM_COMMAND = 0x000C, 0x000D, 0x000E, 0x0111
WM_KEYDOWN, WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_CONTEXTMENU = 0x0100, 0x0200, 0x0201, 0x0202, 0x007B
CB_GETCOUNT, CB_SETCURSEL, CBN_SELCHANGE = 0x0146, 0x014E, 1
EM_GETLINECOUNT, EM_EXGETSEL, EM_POSFROMCHAR, EM_FINDTEXTEXW = 0x00BA, 0x0434, 0x00D6, 0x047C
MN_GETHMENU = 0x01E1
kIdView, kIdRefresh, kIdFilter = 102, 103, 105
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
user32.GetMenuStringW.argtypes = [wintypes.HMENU, wintypes.UINT, wintypes.LPWSTR, ctypes.c_int, wintypes.UINT]
user32.GetMenuItemCount.argtypes = [wintypes.HMENU]
user32.GetMenuState.argtypes = [wintypes.HMENU, wintypes.UINT, wintypes.UINT]

FOLDER = os.path.join(os.environ['TEMP'], 'tn-live')
LINKS = '''# Links and copying

A [webpage](https://example.com/w) and a [localfile](file:///C:/Windows/win.ini).

```python
def greet(name):
    return f"hello {name}"  # comment
```

| a | b |
|---|---|
| 1 | 2 |
'''


class CHARRANGE(ctypes.Structure):
    _fields_ = [('cpMin', ctypes.c_long), ('cpMax', ctypes.c_long)]


class FINDTEXTEXW(ctypes.Structure):
    _fields_ = [('chrg', CHARRANGE), ('lpstrText', ctypes.c_void_p), ('chrgText', CHARRANGE)]


class POINTL(ctypes.Structure):
    _fields_ = [('x', ctypes.c_long), ('y', ctypes.c_long)]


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


def read(mem, offset, struct):
    kernel32.ReadProcessMemory(mem.proc, ctypes.c_void_p(mem.addr + offset), ctypes.byref(struct), ctypes.sizeof(struct), None)
    return struct


def point_of(rich, pid, word):
    """The client point in the middle of the first character of word in the rich edit, or None."""
    text = ctypes.create_unicode_buffer(word)
    with Remote(pid, 512) as mem:
        kernel32.WriteProcessMemory(mem.proc, ctypes.c_void_p(mem.addr + 256), text, ctypes.sizeof(text), None)
        mem.write(FINDTEXTEXW(CHARRANGE(0, -1), mem.addr + 256, CHARRANGE(0, 0)))
        at = user32.SendMessageW(rich, EM_FINDTEXTEXW, 1, mem.addr)  # FR_DOWN
        if at < 0:
            return None
        mem.write(POINTL(0, 0), 128)
        user32.SendMessageW(rich, EM_POSFROMCHAR, mem.addr + 128, at + 1)
        p = read(mem, 128, POINTL())
        return p.x + 2, p.y + 6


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


def menu_items(menu_hwnd):
    menu = user32.SendMessageW(menu_hwnd, MN_GETHMENU, 0, None)
    items = []
    for i in range(user32.GetMenuItemCount(menu)):
        buf = ctypes.create_unicode_buffer(128)
        user32.GetMenuStringW(menu, i, buf, 128, 0x0400)  # MF_BYPOSITION
        state = user32.GetMenuState(menu, i, 0x0400)
        items.append((buf.value.split('\t')[0], bool(state & 0x0001), bool(state & 0x0800)))  # grayed, separator
    return items


def choose_from_menu(t, panel, rich, name, keyboard=False):
    """Opens the text's right-click menu and chooses name; gives the menu's items, or None if it didn't open."""
    if keyboard:
        user32.PostMessageW(panel, WM_CONTEXTMENU, rich, lparam(-1, -1))
    else:
        r = wintypes.RECT()
        user32.GetWindowRect(rich, ctypes.byref(r))
        user32.PostMessageW(panel, WM_CONTEXTMENU, rich, lparam(r.left + 80, r.top + 80))
    menu = wait_until(menu_window, 4)
    if not menu:
        return None
    items = menu_items(menu)
    downs = 0
    for label, grayed, separator in items:
        if separator:
            continue
        downs += 1
        if label == name:
            break
    for _ in range(downs):
        user32.PostMessageW(menu, WM_KEYDOWN, VK_DOWN, None)
        time.sleep(0.1)
    user32.PostMessageW(menu, WM_KEYDOWN, VK_RETURN, None)
    wait_until(lambda: not menu_window(), 3)
    time.sleep(0.4)
    return items


def notepads():
    return {p.pid for p in psutil.process_iter(['name']) if (p.info['name'] or '').lower() == 'notepad.exe'}


def reload_settings(t):
    """Reload settings.json from the command palette, as after editing it by hand."""
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 1.0)
    t.send_text('Reload settings.json')
    time.sleep(0.6)
    t.press(VK_RETURN, (), 3.0)


def open_text(t, path):
    t.run('cls')
    t.run('type "%s"' % path, wait=2.0)


def refresh(panel):
    began = time.time()
    user32.SendMessageW(panel, WM_COMMAND, kIdRefresh, child(panel, ctrl_id=kIdRefresh))  # returns once laid out
    return time.time() - began


def run_dark():
    links_path = os.path.join(FOLDER, 'inspector_links.md')
    big_path = os.path.join(FOLDER, 'inspector_big.md')
    readmes = sorted(glob.glob(os.path.join(ROOT, 'plugins', '*', 'README.MD')))
    with open(links_path, 'w', newline='\r\n') as f:
        f.write(LINKS)
    with open(big_path, 'w', encoding='utf-8', newline='') as out:
        for p in readmes:
            out.write(open(p, encoding='utf-8').read() + '\n\n')
    clip = get_clipboard()
    live = Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'theme': 'dark', 'scrollback': 50000})
    try:
        with live as t:
            pid = wintypes.DWORD()
            user32.GetWindowThreadProcessId(t.hwnd, ctypes.byref(pid))
            pid = pid.value
            open_text(t, links_path)
            t.press(VK_I, [VK_CONTROL, VK_SHIFT], 2.0)
            panel = wait_until(lambda: panel_of(t.hwnd), 6)
            if not panel:
                raise RuntimeError('no inspector panel')
            rich = child(panel, cls='RICHEDIT50W')
            status = child(panel, cls='Static')
            # The mouse over the web link: its address in the status line.
            p = point_of(rich, pid, 'webpage')
            t.check(p is not None, 'the web link is in the text')
            if p:
                user32.PostMessageW(rich, WM_MOUSEMOVE, 0, lparam(*p))
                ok = wait_until(lambda: 'https://example.com/w' in text_of(status), 3)
                t.check(ok, 'the mouse over a link shows its address', text_of(status))
                shot_window('inspector_link_hover', panel)
            # A click on the file: link opens nothing; a banner says why.
            before = notepads()
            p = point_of(rich, pid, 'localfile')
            t.check(p is not None, 'the file link is in the text')
            if p:
                user32.PostMessageW(rich, WM_MOUSEMOVE, 0, lparam(*p))
                time.sleep(0.2)
                user32.PostMessageW(rich, WM_LBUTTONDOWN, 1, lparam(*p))
                time.sleep(0.1)
                user32.PostMessageW(rich, WM_LBUTTONUP, 0, lparam(*p))
                time.sleep(1.5)
                t.shot('inspector_link_refused')  # the banner
                t.check(notepads() == before, 'a file: link opens nothing')
            # The right-click menu.
            items = choose_from_menu(t, panel, rich, 'Select all')
            t.check(items is not None and [i[0] for i in items if not i[2]] == ['Copy', 'Select all', 'Copy as HTML', 'Copy Markdown'],
                    'the menu for Markdown', repr(items))
            t.check(items is not None and items[0][1], 'Copy greyed with nothing selected', repr(items))
            sel = CHARRANGE()
            with Remote(pid, 64) as mem:
                user32.SendMessageW(rich, EM_EXGETSEL, 0, mem.addr)
                sel = read(mem, 0, CHARRANGE())
            t.check(sel.cpMin == 0 and sel.cpMax > 100, 'Select all selects the text', '%d-%d' % (sel.cpMin, sel.cpMax))
            set_clipboard(None)
            items = choose_from_menu(t, panel, rich, 'Copy')
            got = get_clipboard() or ''
            t.check(items and not items[0][1] and 'Links and copying' in got and 'def greet(name):' in got and '```' not in got,
                    'Copy copies the laid-out text', ascii(got[:200]))
            set_clipboard(None)
            choose_from_menu(t, panel, rich, 'Copy as HTML')
            got = get_clipboard() or ''
            t.check('<h1>Links and copying</h1>' in got and '<a href="https://example.com/w">webpage</a>' in got and
                    '<code class="language-python">' in got and '<table>' in got, 'Copy as HTML', ascii(got[:300]))
            set_clipboard(None)
            choose_from_menu(t, panel, rich, 'Copy Markdown', keyboard=True)
            got = get_clipboard() or ''
            t.check('[webpage](https://example.com/w)' in got and '```python' in got, 'Copy Markdown, from the keyboard', ascii(got[:200]))
            # A long real answer: the AI Agents plugin's README.
            open_text(t, os.path.join(ROOT, 'plugins', 'agents', 'README.MD'))
            took = refresh(panel)
            body = text_of(rich)
            t.check(text_of(status).startswith('Markdown') and 'AI Agents' in body and '```' not in body and '| --- |' not in body,
                    'a long answer laid out (%.1f s)' % took, ascii(text_of(status)))
            shot_window('inspector_long_answer', panel)
            # A large file: every plugin README.
            size = os.path.getsize(big_path)
            open_text(t, big_path)
            time.sleep(3)
            took = refresh(panel)
            body = text_of(rich)
            t.check(text_of(status).startswith('Markdown') and len(body) > size // 2,
                    'a %d KB file laid out in %.1f s' % (size // 1024, took), '%d chars, %r' % (len(body), text_of(status)))
            t.check(took < 15, 'a large file lays out in under 15 s', '%.1f s' % took)
            alive = ctypes.c_size_t()
            t.check(user32.SendMessageTimeoutW(panel, 0, 0, 0, 2, 2000, ctypes.byref(alive)) != 0, 'the panel answers after it')
            began = time.time()
            user32.SendMessageW(child(panel, ctrl_id=kIdFilter), WM_SETTEXT, 0, ctypes.c_wchar_p('Troubleshooting'))
            ok = wait_until(lambda: 'match' in text_of(status), 15)
            t.check(ok and 'matches' in text_of(status), 'the filter over the large file (%.1f s)' % (time.time() - began), text_of(status))
            user32.SendMessageW(child(panel, ctrl_id=kIdFilter), WM_SETTEXT, 0, ctypes.c_wchar_p(''))
            time.sleep(1)
            # The window smaller and back, with the text shown.
            r, rr = wintypes.RECT(), wintypes.RECT()
            user32.GetWindowRect(t.hwnd, ctypes.byref(r))
            user32.GetClientRect(rich, ctypes.byref(rr))
            lines = user32.SendMessageW(rich, EM_GETLINECOUNT, 0, None)
            # Termi-nous's window is a panel sized by its settings; it reads them again when they change.
            settings = json.load(open(live.settings_path, encoding='utf-8-sig'))
            wide, high = settings.get('panelWidthPercent', 70), settings.get('panelHeightPercent', 50)
            settings.update(panelWidthPercent=max(30, wide * 2 / 3), panelHeightPercent=max(30, high * 2 / 3))
            json.dump(settings, open(live.settings_path, 'w', encoding='utf-8'), indent=2)
            reload_settings(t)
            r2 = wintypes.RECT()
            user32.GetWindowRect(t.hwnd, ctypes.byref(r2))
            t.check(r2.right - r2.left < r.right - r.left, 'the window made smaller', '%d to %d wide' % (r.right - r.left, r2.right - r2.left))
            small = wintypes.RECT()
            user32.GetClientRect(rich, ctypes.byref(small))
            lines_small = user32.SendMessageW(rich, EM_GETLINECOUNT, 0, None)
            t.check(small.bottom < rr.bottom and len(text_of(rich)) > size // 2, 'the window smaller: text kept',
                    'height %d to %d, width %d to %d, lines %d to %d' % (rr.bottom, small.bottom, rr.right, small.right, lines, lines_small))
            t.check(small.right == rr.right or lines_small > lines, 'narrower text wraps onto more lines',
                    'width %d to %d, lines %d to %d' % (rr.right, small.right, lines, lines_small))
            shot_window('inspector_big_small', panel)
            settings.update(panelWidthPercent=wide, panelHeightPercent=high)
            json.dump(settings, open(live.settings_path, 'w', encoding='utf-8'), indent=2)
            reload_settings(t)
            back = wintypes.RECT()
            user32.GetClientRect(rich, ctypes.byref(back))
            t.check(back.right == rr.right and back.bottom == rr.bottom and user32.SendMessageW(rich, EM_GETLINECOUNT, 0, None) == lines,
                    'and back to its size', '%dx%d, %d lines' % (back.right, back.bottom, user32.SendMessageW(rich, EM_GETLINECOUNT, 0, None)))
    finally:
        set_clipboard(clip)
        for p in (links_path, big_path):
            try:
                os.remove(p)
            except OSError:
                pass
    return live.failures or (0 if live.checks else 1)


def run_high_contrast():
    links_path = os.path.join(FOLDER, 'inspector_links.md')
    with open(links_path, 'w', newline='\r\n') as f:
        f.write(LINKS)
    live = Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'theme': 'highContrast'})
    try:
        with live as t:
            open_text(t, links_path)
            t.press(VK_I, [VK_CONTROL, VK_SHIFT], 2.0)
            panel = wait_until(lambda: panel_of(t.hwnd), 6)
            if not panel:
                raise RuntimeError('no inspector panel')
            rich = child(panel, cls='RICHEDIT50W')
            body = text_of(rich)
            t.check('Links and copying' in body and 'def greet(name):' in body, 'high contrast: Markdown laid out', ascii(body[:200]))
            shot_window('inspector_text_high_contrast', panel)
    finally:
        try:
            os.remove(links_path)
        except OSError:
            pass
    return live.failures or (0 if live.checks else 1)


def main():
    os.makedirs(FOLDER, exist_ok=True)
    failures = run_dark() + run_high_contrast()
    print('FAILED %d' % failures if failures else 'all passed')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
