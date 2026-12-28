# Live test of Settings > More Settings, in the running program (see live_harness.py):
#   - It has every setting of settings.json that isn't on another page, also one Termi-nous doesn't know
#   - A choice, a number and JSON are changed and saved, and only those are written
#   - What can't be used is refused, with the setting shown, and nothing is saved
#   - Default puts the default back; a setting changed elsewhere meanwhile isn't written over
#
#   python tests\live_settings_more_test.py
import ctypes
import json
import time

from live_dialogs import (close_dialog, dismiss_box, listview_rows, listview_select, message_boxes, open_settings, shot_window, show_page, visible_child,
                          wait_until)
from live_harness import Live, pane, user32

ID_FILTER, ID_LIST, ID_CHOICE, ID_TEXT, ID_JSON, ID_DEFAULT = 260, 261, 263, 264, 265, 266
EM_SETSEL, EM_REPLACESEL, WM_COMMAND, IDOK, CB_FINDSTRINGEXACT, CB_SETCURSEL, CBN_SELCHANGE = 0x00B1, 0x00C2, 0x0111, 1, 0x0158, 0x014E, 1
ELSEWHERE = {'sectionOrder', 'hiddenSections', 'tabBarAutoHide', 'tabBarMonitor', 'checkForUpdates', 'lastUpdateCheck', 'keybindings',
             'globalHotkey', 'settingsHotkey', 'tabSwitchFKeys', 'tabSwitchModifier', 'disabledPlugins'}


def main():
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'somethingNew': {'a': 1}, 'cursorBlink': True, 'fontSize': 12, 'disabledPlugins': []}) as t:
        saved = lambda: json.load(open(t.settings_path, encoding='utf-8'))
        dialog = page = None

        def show():
            nonlocal dialog, page
            dialog = open_settings(t)
            if not t.check(bool(dialog) and show_page(dialog, 'More Settings'), 'the page opens'):
                raise SystemExit(1)
            page = user32.GetParent(visible_child(dialog, ID_LIST))

        def text_to(control, text):
            buf = ctypes.create_unicode_buffer(text)
            box = user32.GetDlgItem(page, control)
            user32.SendMessageW(box, EM_SETSEL, 0, -1)
            user32.SendMessageW(box, EM_REPLACESEL, 1, ctypes.addressof(buf))  # as a paste: WM_SETTEXT in a box of several lines isn't told as a change
            time.sleep(0.2)

        def rows():
            return [list(r) for r in listview_rows(user32.GetDlgItem(page, ID_LIST), t.proc.pid)]

        def pick(label, box):
            """Selects the setting; True if the box for its kind, and only that, shows."""
            text_to(ID_FILTER, label)
            at = [r[0] for r in rows()].index(label)
            listview_select(user32.GetDlgItem(page, ID_LIST), t.proc.pid, at)
            time.sleep(0.2)
            return [i for i in (ID_CHOICE, ID_TEXT, ID_JSON) if user32.IsWindowVisible(user32.GetDlgItem(page, i))] == [box]

        def choose(text):
            combo = user32.GetDlgItem(page, ID_CHOICE)
            buf = ctypes.create_unicode_buffer(text)
            at = user32.SendMessageW(combo, CB_FINDSTRINGEXACT, -1, ctypes.addressof(buf))
            user32.SendMessageW(combo, CB_SETCURSEL, at, 0)
            user32.SendMessageW(page, WM_COMMAND, (CBN_SELCHANGE << 16) | ID_CHOICE, combo)

        def value(label):
            return dict(map(tuple, rows())).get(label)

        def save():
            user32.PostMessageW(dialog, WM_COMMAND, IDOK, 0)

        def refused(words, what):
            save()
            box = wait_until(lambda: message_boxes(t.proc.pid), 5.0)
            t.check(bool(box) and words in box[0][1] and bool(user32.IsWindow(dialog)), what, repr(box))
            if box:
                dismiss_box(box[0][0])
                wait_until(lambda: not message_boxes(t.proc.pid), 4.0)

        show()
        listed = len(rows())
        known = set(k for k in saved() if not k.startswith('$'))
        missing = []
        for key in sorted(known - ELSEWHERE):
            text_to(ID_FILTER, key)
            if not rows():
                missing.append(key)
        t.check(not missing and listed > 40, 'every setting of the file is there (%d listed)' % listed, repr(missing))
        t.check(pick('Blinking cursor', ID_CHOICE), 'on or off is a choice')
        choose('Off')
        t.check(value('Blinking cursor') == 'Off', 'the list shows it', repr(rows()))
        t.check(pick('Font size', ID_TEXT), 'a number is a line of text')
        text_to(ID_TEXT, '500')
        t.check(pick('somethingNew', ID_JSON), "a setting Termi-nous doesn't know is JSON")
        text_to(ID_JSON, '{"a": 1,\r\n "b": [2]}')
        shot_window('settings-more', dialog)
        before = open(t.settings_path, 'rb').read()
        refused('number from 6 to 72', 'a number out of range is refused')
        t.check(open(t.settings_path, 'rb').read() == before, 'and nothing is saved')
        t.check(user32.IsWindowVisible(user32.GetDlgItem(page, ID_TEXT)) and value('Font size') == '500', 'with the setting shown')
        text_to(ID_TEXT, '13.5')
        was = saved()
        began = time.time()
        save()
        t.check(bool(wait_until(lambda: not user32.IsWindow(dialog), 30.0)), 'corrected, it is saved', repr(message_boxes(t.proc.pid)))
        print('       saved and read again in %.1f s' % (time.time() - began))
        now = saved()
        changed = {k for k in now if now[k] != was.get(k)}
        t.check(changed <= {'cursorBlink', 'fontSize', 'somethingNew', 'sectionOrder', 'tabBarAutoHide', 'tabBarMonitor'}, 'only what was changed is written', repr(changed))
        t.check(now['cursorBlink'] is False and now['fontSize'] == 13.5 and now['somethingNew'] == {'a': 1, 'b': [2]}, 'as it was set', repr([now.get(k) for k in ('cursorBlink', 'fontSize', 'somethingNew')]))

        show()
        t.check(pick('Font size', ID_TEXT) and value('Font size') == '13.5', 'opened again, it shows what was saved')
        user32.SendMessageW(page, WM_COMMAND, ID_DEFAULT, user32.GetDlgItem(page, ID_DEFAULT))
        t.check(value('Font size') == '12', 'Default puts the default back', repr(rows()))
        other = dict(saved(), fontSize=20)
        with open(t.settings_path, 'w', encoding='utf-8') as f:
            json.dump(other, f)
        refused('changed somewhere else', "one changed elsewhere meanwhile isn't written over")
        t.check(saved()['fontSize'] == 20, 'and stays as it was put')
        close_dialog(dialog)
    return 1 if t.failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
