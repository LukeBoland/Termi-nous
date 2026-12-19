# Live test of the Git Bash Settings page's "Admin shortcut" row (see live_harness.py): it shows the default
# (Ctrl+Shift+G), a shortcut changed in settings.json's keybindings (gitbash.admin), and "None" for one removed.
# The Settings dialog is opened by the hotkey posted to Termi-nous; nothing is typed for real.
#
#   python tests\live_gitbash_shortcut_row_test.py
from live_dialogs import close_dialog, listview_rows, open_settings, show_page, visible_child
from live_harness import Live, pane

ID_PLUG_LIST = 222


def admin_row(t):
    dialog = open_settings(t)
    if not dialog or not show_page(dialog, 'Git Bash'):
        if dialog:
            close_dialog(dialog)
        return None
    lv = visible_child(dialog, ctrl_id=ID_PLUG_LIST)
    rows = dict(listview_rows(lv, t.proc.pid)) if lv else {}
    close_dialog(dialog)
    t.give_back_foreground()
    return rows.get('Admin shortcut')


def main():
    failures = 0
    for name, bindings, expected in (('default', None, 'Ctrl+Shift+G'),
                                     ('changed', {'gitbash.admin': 'ctrl+alt+b'}, 'Ctrl+Alt+B'),
                                     ('removed', {'gitbash.admin': 'none'}, 'None')):
        def settings(s, bindings=bindings):
            keys = dict(s.get('keybindings') or {})
            keys.pop('gitbash.admin', None)
            if bindings:
                keys.update(bindings)
            return {'keybindings': keys}

        with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=settings) as t:
            row = admin_row(t)
            t.check(row == expected + ' (New Git Bash as Administrator)', '%s: the Admin shortcut row shows %s'
                    % (name, expected), repr(row))
        failures += t.failures
    return failures


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
