# Live test of Settings > Shortcuts with the plugins' commands, in the running program (see live_harness.py):
#   - They are listed, with their shortcuts; one of settings.json as "none" has none
#   - A plugin's usual shortcut isn't used when a command of the user's choice has it
#   - Saving a change writes only that one: the "none" and the shortcut of an unknown plugin stay
#   - A plugin's shortcut taken away is, also after the settings are read again
#
#   python tests\live_settings_shortcuts_test.py
import ctypes
import json
import time

from live_dialogs import click_button, listview_rows, message_boxes, open_settings, show_page, visible_child, wait_until
from live_harness import Live, pane, user32

ID_LIST, ID_FILTER, ID_CLEAR, ID_DEFAULT = 200, 201, 204, 205
WM_SETTEXT, WM_COMMAND, IDOK = 0x000C, 0x0111, 1
KEYS = {'ssh.toggleFileSidebar': 'none', 'gone.thing': 'ctrl+alt+q', 'closePane': 'ctrl+shift+i'}


def main():
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'keybindings': KEYS, 'disabledPlugins': []}) as t:
        saved = lambda: json.load(open(t.settings_path, encoding='utf-8'))['keybindings']
        dialog = page = None

        def shortcuts():
            nonlocal dialog, page
            dialog = open_settings(t)
            if not t.check(bool(dialog) and show_page(dialog, 'Shortcuts'), 'the Shortcuts page opens'):
                raise SystemExit(1)
            page = user32.GetParent(visible_child(dialog, ID_LIST))

        def row(words):
            """The one row left by the filter."""
            text = ctypes.create_unicode_buffer(words)
            user32.SendMessageW(user32.GetDlgItem(page, ID_FILTER), WM_SETTEXT, 0, ctypes.addressof(text))
            time.sleep(0.3)
            rows = listview_rows(user32.GetDlgItem(page, ID_LIST), t.proc.pid)
            return list(rows[0]) if len(rows) == 1 else rows

        def press(control):
            user32.PostMessageW(page, WM_COMMAND, control, user32.GetDlgItem(page, control))
            time.sleep(0.5)

        def save():
            user32.PostMessageW(dialog, WM_COMMAND, IDOK, 0)
            t.check(bool(wait_until(lambda: not user32.IsWindow(dialog), 5.0)), 'it is saved')
            time.sleep(1.0)

        shortcuts()
        t.check(row('Toggle Remote Files Sidebar')[1] == 'None', "a plugin's command is listed; \"none\" is none", repr(row('Toggle Remote Files Sidebar')))
        t.check(row('Type a Password from')[1] == 'Ctrl+Shift+U', "another has the plugin's usual shortcut", repr(row('Type a Password from')))
        t.check(row('Inspect Output (')[1] == 'None', "one whose shortcut the user gave to something else has none", repr(row('Inspect Output (')))
        row('Privacy mode')
        press(ID_CLEAR)
        save()
        t.check(saved() == dict(KEYS, togglePrivacyMode='none'), 'only the change is written', repr(saved()))

        shortcuts()
        t.check(row('Toggle Remote Files Sidebar')[1] == 'None', 'the "none" is still one')
        row('Type a Password from')
        press(ID_CLEAR)
        t.check(row('Type a Password from')[1] == 'None', "a plugin's shortcut is taken away")
        row('Toggle Remote Files Sidebar')
        press(ID_DEFAULT)
        t.check(row('Toggle Remote Files Sidebar')[1] == 'Ctrl+Shift+L', "and another's usual one given back", repr(row('Toggle Remote Files Sidebar')))
        t.shot('settings-shortcuts')
        row('Inspect Output (')
        press(ID_DEFAULT)
        box = wait_until(lambda: message_boxes(t.proc.pid), 4.0)
        t.check(bool(box) and 'already used for' in box[0][1], 'one in use is asked about', repr(box))
        if box:
            click_button(box[0][0], 'No')
            time.sleep(0.5)
        save()
        want = dict(KEYS, togglePrivacyMode='none', **{'vault.type': 'none', 'ssh.toggleFileSidebar': 'ctrl+shift+l'})
        t.check(saved() == want, 'these are written too', repr(saved()))
        shortcuts()
        t.check(row('Type a Password from')[1] == 'None', 'and it stays away')
        user32.PostMessageW(dialog, WM_COMMAND, 2, 0)
        wait_until(lambda: not user32.IsWindow(dialog), 4.0)
    return 1 if t.failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
