# Live test of unloading and loading plugins again from the Settings dialog's Plugins page, while Termi-nous runs (see
# live_harness.py):
#
#   - AI Agents, Containers, Everything Search and Password Managers, each unticked (unloaded: "Not loaded", its
#     settings page gone) and ticked again (loaded: "Loaded", its page back), twice, with no message box;
#   - afterwards, the AI Agents tab's menu still built (a screenshot);
#   - AI Agents refusing to unload while it looks for agents in WSL: "Scan WSL Agents" on its page, then unticked at
#     once: a message box saying why, the plugin still loaded and ticked; once the scan has finished, unloading works;
#   - Find Files (Ctrl+Shift+J) with Everything Search unloaded: the built-in search in charge, finding two files just
#     made in the session's folder; the plugin then loaded again.
#
# The dialog is driven from outside (live_dialogs.py): ticks set through the list view, buttons clicked by message.
#
#   python tests\live_plugins_reload_test.py [cycle] [refuse] [findfiles]     (all three by default)
import ctypes
import os
import shutil
import sys
import tempfile
import time

from live_dialogs import (BM_CLICK, close_dialog, dismiss_box, listview_checked, listview_rows,
                          listview_set_checked, message_boxes, open_settings, settings_pages, show_page, shot_window,
                          text_of, visible_child, wait_until)
from live_harness import Live, pane, user32

ID_PLUGINS = 210  # the Plugins page's list
PLUGINS = ['AI Agents', 'Containers', 'Everything Search', 'Password Managers']
WM_HOTKEY, WM_KEYDOWN, VK_ESCAPE = 0x0312, 0x0100, 0x1B


def plugin_rows(dialog, pid):
    lv = visible_child(dialog, ctrl_id=ID_PLUGINS)
    return lv, (listview_rows(lv, pid, 3) if lv else [])


def state_of(dialog, pid, name):
    lv, rows = plugin_rows(dialog, pid)
    for i, (n, _, state) in enumerate(rows):
        if n == name:
            return i, state, listview_checked(lv, i)
    return -1, None, False


def set_loaded(t, dialog, name, load):
    """Ticks or unticks `name`; returns its state once it has settled (or what it is after 8 s)."""
    show_page(dialog, 'Plugins')
    lv, _ = plugin_rows(dialog, t.proc.pid)
    row, _, _ = state_of(dialog, t.proc.pid, name)
    if row < 0:
        return None
    listview_set_checked(lv, t.proc.pid, row, load)
    want = 'Loaded' if load else 'Not loaded'
    wait_until(lambda: state_of(dialog, t.proc.pid, name)[1] == want or message_boxes(t.proc.pid), 8)
    return state_of(dialog, t.proc.pid, name)[1]


def cycle_test(t):
    dialog = open_settings(t)
    t.check(bool(dialog), 'the Settings dialog opened')
    if not dialog:
        return
    show_page(dialog, 'Plugins')
    _, rows = plugin_rows(dialog, t.proc.pid)
    print('       plugins: %s' % ', '.join('%s (%s)' % (r[0], r[2]) for r in rows), flush=True)
    for name in PLUGINS:
        _, state, ticked = state_of(dialog, t.proc.pid, name)
        if state != 'Loaded':
            t.check(False, '%s is loaded to start with' % name, str(state))
            continue
        for round_ in (1, 2):
            state = set_loaded(t, dialog, name, False)
            boxes = message_boxes(t.proc.pid)
            t.check(state == 'Not loaded' and not boxes, '%s unloaded (round %d)' % (name, round_),
                    '%s %s' % (state, boxes))
            for box, _ in boxes:
                dismiss_box(box)
            t.check(name not in settings_pages(dialog), '%s: its settings page went with it' % name)
            state = set_loaded(t, dialog, name, True)
            _, _, ticked = state_of(dialog, t.proc.pid, name)
            t.check(state == 'Loaded' and ticked, '%s loaded again (round %d)' % (name, round_), str(state))
            t.check(name in settings_pages(dialog), '%s: its settings page is back' % name)
    shot_window('plugins-after-cycles', dialog)
    t.check(close_dialog(dialog), 'the dialog closed')
    # The AI Agents tab's menu, from the reloaded plugin.
    user32.PostMessageW(t.hwnd, WM_HOTKEY, 99 + 5, 0)
    time.sleep(2.0)
    t.shot('plugins-agents-menu-after-reload', whole_monitor=True)
    user32.PostMessageW(t.bar(), WM_KEYDOWN, VK_ESCAPE, 0)
    time.sleep(0.8)


def refuse_test(t):
    dialog = open_settings(t)
    if not dialog:
        t.check(False, 'the Settings dialog opened')
        return
    refused = None
    for attempt in range(3):
        show_page(dialog, 'AI Agents')
        button = visible_child(dialog, cls='Button', text='Scan WSL Agents')
        t.check(bool(button), 'the AI Agents page has "Scan WSL Agents"')
        if not button:
            break
        user32.SendMessageW(button, BM_CLICK, 0, 0)
        state = set_loaded(t, dialog, 'AI Agents', False)
        boxes = wait_until(lambda: message_boxes(t.proc.pid), 3)
        if boxes:
            refused = (state, boxes)
            break
        print('       try %d: the scan had finished before the untick (%s); again' % (attempt + 1, state), flush=True)
        set_loaded(t, dialog, 'AI Agents', True)
        time.sleep(1.0)
    if refused:
        state, boxes = refused
        box, text = boxes[0]
        print('       box: %r' % text, flush=True)
        shot_window('plugins-agents-refused', box)
        t.check('Couldn\'t unload AI Agents' in text and 'still looking for agents in WSL' in text,
                'unloading AI Agents during a WSL scan is refused, saying why', text)
        t.check(dismiss_box(box), 'OK closes the box')
        time.sleep(1.0)  # the list is filled again once the box has gone
        _, state, ticked = state_of(dialog, t.proc.pid, 'AI Agents')
        shot_window('plugins-agents-after-refusal', dialog)
        t.check(state == 'Loaded' and ticked, 'it stays loaded and ticked', '%s %s' % (state, ticked))
        t.check('AI Agents' in settings_pages(dialog), 'its settings page stays')
        # Once the scan is over (wsl.exe answers within a minute), it unloads.
        finished = None
        for _ in range(20):
            time.sleep(3.0)
            before = state_of(dialog, t.proc.pid, 'AI Agents')
            state = set_loaded(t, dialog, 'AI Agents', False)
            boxes = message_boxes(t.proc.pid)
            print('       waiting for the scan: before %s, after %s, boxes %s' % (before[1:], state,
                                                                             [b[1] for b in boxes]), flush=True)
            for b, _ in boxes:
                dismiss_box(b)
            if state == 'Not loaded':
                finished = True
                break
        t.check(bool(finished), 'after the scan, AI Agents unloads')
        t.check(set_loaded(t, dialog, 'AI Agents', True) == 'Loaded', 'and loads again')
    else:
        t.check(False, 'the WSL scan was still running when AI Agents was unticked (3 tries)')
    close_dialog(dialog)


def find_files_test(t, folder, token):
    """Everything Search unloaded from the Plugins page: Find Files (Ctrl+Shift+J) answered by the built-in search,
    finding what was just made in the session's folder; then the plugin loaded again."""
    from live_harness import VK_CONTROL, VK_SHIFT
    dialog = open_settings(t)
    state = set_loaded(t, dialog, 'Everything Search', False) if dialog else None
    t.check(state == 'Not loaded', 'Everything Search unloaded for Find Files', str(state))
    close_dialog(dialog)
    time.sleep(1.0)
    t.press(0x4A, [VK_CONTROL, VK_SHIFT], 1.5)  # Ctrl+Shift+J
    box = wait_until(lambda: user32.FindWindowW(None, 'Find Files'), 5.0)
    t.check(bool(box), 'Find Files opens with Everything Search unloaded')
    if box:
        query, status = user32.GetDlgItem(box, 100), user32.GetDlgItem(box, 102)
        first = text_of(status)
        print('       status at first: %r' % first, flush=True)
        t.check('Everything' not in first or 'Windows Search' in first,
                'it says the built-in search is in charge, not Everything', first)
        buf = ctypes.create_unicode_buffer(token)
        user32.SendMessageW(query, 0x000C, 0, ctypes.cast(buf, ctypes.c_void_p).value)  # WM_SETTEXT
        found = wait_until(lambda: text_of(status).startswith('2 match') and 'Searching' not in text_of(status), 15)
        t.check(bool(found), 'the built-in search finds both files made in the session\'s folder', text_of(status))
        shot_window('plugins-findfiles-builtin', box)
        user32.PostMessageW(box, 0x0010, 0, 0)  # WM_CLOSE
        wait_until(lambda: not user32.FindWindowW(None, 'Find Files'), 4)
    dialog = open_settings(t)
    state = set_loaded(t, dialog, 'Everything Search', True) if dialog else None
    t.check(state == 'Loaded', 'Everything Search loaded again', str(state))
    close_dialog(dialog)


def main():
    parts = sys.argv[1:] or ['cycle', 'refuse', 'findfiles']
    token = 'tnreload%d' % os.getpid()
    folder = tempfile.mkdtemp(prefix=token + '_')
    for name in ('a.txt', 'b.log'):
        with open(os.path.join(folder, token + '_' + name), 'w') as f:
            f.write(name)
    failures = 1
    try:
        with Live(tabs=[pane('Command Prompt', cwd=folder)], start_wait=6) as t:
            time.sleep(1.0)  # Command Prompt's folder reported (OSC 9;9)
            if 'cycle' in parts:
                cycle_test(t)
            if 'refuse' in parts:
                refuse_test(t)
            if 'findfiles' in parts:
                find_files_test(t, folder, token)
            failures = t.failures
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    return failures


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
