# Live test of the rest of the Output Inspector's panel, in the running program (see live_harness.py), in Windows
# PowerShell with shell integration:
#
#   - numbered lists, and lists with paragraphs between their items, laid out from Markdown;
#   - *Last command's output* chosen as the source: that command's only;
#   - the mouse wheel over the panel scrolls its text, not the terminal;
#   - Tab going through its controls, and back to the first;
#   - the plugin unloaded while the panel is open (the panel goes, Termi-nous carries on) and loaded again.
#
# Messages are posted; the real mouse and keyboard aren't used.
#
#   python tests\live_inspector_panel_test.py
import ctypes
import os
import time
from ctypes import wintypes

from live_dialogs import children, close_dialog, open_settings, shot_window, wait_until
from live_harness import Live, VK_CONTROL, VK_SHIFT, VK_TAB, pane, user32
from live_inspector_text_test import choose, child, panel_of, text_of
from live_plugins_reload_test import set_loaded

VK_I = 0x49
EM_GETFIRSTVISIBLELINE, WM_MOUSEWHEEL, WM_KEYDOWN = 0x00CE, 0x020A, 0x0100
kIdSource = 100
SOURCE_LAST = 2
FOLDER = os.path.join(os.environ['TEMP'], 'tn-live')
MARKDOWN = '''# Lists

1. alpha
2. beta
   1. beta-inner
3. gamma

- item one

  its second paragraph

- item two

''' + ''.join('Filler paragraph %d.\n\n' % n for n in range(120))


def main():
    os.makedirs(FOLDER, exist_ok=True)
    path = os.path.join(FOLDER, 'inspector_panel.md')
    with open(path, 'w', newline='\r\n') as f:
        f.write(MARKDOWN)
    try:
        with Live(tabs=[pane('Windows PowerShell')], start_wait=6, settings={'shellIntegration': True}) as t:
            t.run('\'{"earlier": 1}\'', wait=1.0)
            t.run('Get-Content "%s"' % path, wait=2.0)
            panel = t.press_until(VK_I, [VK_CONTROL, VK_SHIFT], lambda: panel_of(t.hwnd))
            t.check(bool(panel), 'the inspector opens')
            if not panel:
                return t.failures
            rich, status = child(panel, cls='RICHEDIT50W'), child(panel, cls='Static')
            choose(panel, kIdSource, SOURCE_LAST)
            t.check(text_of(status).startswith('Markdown') and "the last command's output" in text_of(status),
                    'Last command\'s output as the source', text_of(status))
            body = text_of(rich).replace('\r\n', '\n').replace('\r', '\n')
            lines = [' '.join(l.split()) for l in body.split('\n')]
            t.check(all(l in lines for l in ('1. alpha', '2. beta', '1. beta-inner', '3. gamma')), 'numbered lists',
                    ascii(lines[:20]))
            t.check(any(l.endswith('item one') for l in lines) and 'its second paragraph' in lines and
                    any(l.endswith('item two') for l in lines), 'a list with paragraphs between its items', ascii(lines[:20]))
            t.check('earlier' not in body, 'nothing of the command before')
            shot_window('inspector_panel_lists', panel)

            # The wheel over the panel.
            r = wintypes.RECT()
            user32.GetWindowRect(rich, ctypes.byref(r))
            at = (((r.top + r.bottom) // 2 & 0xFFFF) << 16) | ((r.left + r.right) // 2 & 0xFFFF)
            top = lambda: user32.SendMessageW(rich, EM_GETFIRSTVISIBLELINE, 0, None)
            before = top()
            for _ in range(5):
                user32.PostMessageW(t.hwnd, WM_MOUSEWHEEL, ctypes.c_uint32((-120 & 0xFFFF) << 16).value, at)
                time.sleep(0.1)
            t.check(wait_until(lambda: top() > before, 3.0), 'the wheel over the panel scrolls its text',
                    '%d, then %d' % (before, top()))

            # Tab, from the first control round to it again.
            stops = [h for h in children(panel) if user32.GetWindowLongW(h, -16) & 0x00010000 and
                     user32.IsWindowVisible(h) and user32.IsWindowEnabled(h)]
            user32.SetFocus(stops[0])
            seen = [user32.GetFocus()]
            for _ in stops:
                user32.PostMessageW(user32.GetFocus() or stops[0], WM_KEYDOWN, VK_TAB, 0x000F0001)
                time.sleep(0.25)
                seen.append(user32.GetFocus())
            t.check(seen[0] == stops[0] and set(seen) == set(stops) and seen[-1] == stops[0],
                    'Tab goes through its %d controls and back to the first' % len(stops),
                    repr([user32.GetDlgCtrlID(h) if h else None for h in seen]))
            t.give_back_foreground()

            # Unloaded while it is open.
            dialog = open_settings(t)
            t.check(set_loaded(t, dialog, 'Output Inspector', False) == 'Not loaded', 'the plugin unloads with its panel open')
            t.check(not user32.IsWindow(panel) or not panel_of(t.hwnd), 'its panel goes')
            t.check(set_loaded(t, dialog, 'Output Inspector', True) == 'Loaded', 'and loads again')
            close_dialog(dialog)
            t.give_back_foreground()
            user32.SetFocus(t.hwnd)
            t.check(bool(t.press_until(VK_I, [VK_CONTROL, VK_SHIFT], lambda: panel_of(t.hwnd))),
                    'the inspector opens again')
            t.shot('inspector-panel-reloaded')
        return t.failures
    finally:
        os.remove(path)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
