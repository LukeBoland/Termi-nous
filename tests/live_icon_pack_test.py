# Live test of Icon Packs in the running program (see live_harness.py):
#   - Starts with a custom icon pack defined in settings.json ("Custom Team") and iconPack "none"
#   - Opens "Choose Icon Pack..." from the command palette and switches to "emoji", "Custom Team", and "minimal"
#   - Verifies each selection persists to settings.json and reloads cleanly
#
#   python tests\live_icon_pack_test.py
import json
import os
import time

from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane

VK_P = 0x50
SETTINGS_PATH = os.path.join(os.environ['APPDATA'], 'Termi-nous', 'settings.json')


def current_icon_pack():
    return json.loads(open(SETTINGS_PATH, encoding='utf-8').read()).get('iconPack', '')


def main():
    custom_pack = {
        'name': 'Custom Team',
        'description': 'Live test icon pack',
        'sections': {'Command Prompt': '[CMD]', 'PowerShell': '[PS]'},
        'fallback': '[*]',
    }
    with Live(tabs=[pane('Command Prompt')], start_wait=5,
              settings={'iconPack': 'none', 'iconPacks': [custom_pack]}) as t:
        def choose(query, expected):
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
            t.send_text('Choose Icon Pack')
            time.sleep(0.4)
            t.press(VK_RETURN, wait=0.5)
            t.send_text(query)
            time.sleep(0.4)
            t.press(VK_RETURN, wait=1.0)
            got = current_icon_pack()
            t.check(got == expected, 'Choose Icon Pack switches to %s' % expected, repr(got))

        choose('emoji', 'emoji')
        choose('Custom Team', 'Custom Team')
        choose('minimal', 'minimal')

    return 1 if t.failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
