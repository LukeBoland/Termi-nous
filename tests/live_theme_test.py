# Live test of looks, in the running program (see live_harness.py):
#
#   - a background picture from settings.json (a magenta PNG at half opacity) shows behind the pane's text;
#   - "Remove the Background Picture" in the palette takes it out of settings.json and off the pane;
#   - "Choose a Background Picture..." opens Windows' file box; the file named there is put in settings.json and shows;
#   - "Export This Pane's Colour Scheme..." writes the scheme as JSON where the save box says;
#   - "Import Colour Schemes from a File..." reads an iTerm2 .itermcolors file into settings.json's schemes, and the
#     same again adds nothing.
#
# The file boxes are filled in by messages (the file name box's text, then OK), not typed. settings.json is put back.
#
#   python tests\live_theme_test.py
import ctypes
import json
import os
import time
from ctypes import wintypes

from live_harness import CTRL, SHIFT, VK_RETURN, Live, save_png, user32

VK_P = 0x50
WM_HOTKEY, WM_SETTEXT, WM_COMMAND = 0x0312, 0x000C, 0x0111
OUT = os.path.join(os.environ['TEMP'], 'tn-live', 'theme')
os.makedirs(OUT, exist_ok=True)
PICTURE = os.path.join(OUT, 'magenta.png')
save_png(PICTURE, 64, 64, bytes([200, 0, 255, 255]) * (64 * 64))  # BGRA: (255, 0, 200)
EXPORTED = os.path.join(OUT, 'exported scheme.json')
ITERM = os.path.join(OUT, 'Live Deep Sea.itermcolors')


def colour_dict(r, g, b):
    return ('<dict><key>Red Component</key><real>%g</real><key>Green Component</key><real>%g</real>'
            '<key>Blue Component</key><real>%g</real></dict>' % (r, g, b))


with open(ITERM, 'w', encoding='utf-8') as f:
    f.write('<?xml version="1.0" encoding="UTF-8"?>\n<plist version="1.0"><dict>\n')
    for i in range(16):
        f.write('<key>Ansi %d Color</key>%s\n' % (i, colour_dict(i / 15, 0.5, 1 - i / 15)))
    f.write('<key>Background Color</key>%s\n' % colour_dict(0.0039, 0.086, 0.153))
    f.write('<key>Foreground Color</key>%s\n</dict></plist>\n' % colour_dict(0.84, 0.87, 0.92))

user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.FindWindowExW.restype = wintypes.HWND
user32.FindWindowExW.argtypes = [wintypes.HWND, wintypes.HWND, wintypes.LPCWSTR, wintypes.LPCWSTR]
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM


def wait_until(condition, seconds=8.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def settings(t):
    try:
        return json.load(open(t.settings_path, encoding='utf-8'))
    except ValueError:
        return {}


def pixel(t, fx=0.75, fy=0.75):
    """A pixel of the pane, well away from the text at its top."""
    w, h, data = t.screenshot()
    x, y = int(w * fx), int(h * fy)
    b, g, r = data[(y * w + x) * 4:(y * w + x) * 4 + 3]
    return r, g, b


def magenta(rgb):
    r, g, b = rgb
    return r > 80 and b > 60 and g < 40


def palette(t, text):
    t.press(VK_P, CTRL + SHIFT, 0.8)
    t.send_text(text)
    time.sleep(0.6)
    t.press(VK_RETURN, wait=1.0)


def fill_file_box(title, path):
    """Windows' open or save box, by its title: the file name put in its box, then OK."""
    box = wait_until(lambda: user32.FindWindowW('#32770', title))
    if not box:
        return False
    combo = user32.GetDlgItem(box, 1148)  # the file name box (a ComboBoxEx, or an Edit in a save box)
    edit = combo and (user32.FindWindowExW(user32.FindWindowExW(combo, None, 'ComboBox', None), None, 'Edit', None)
                      or user32.FindWindowExW(combo, None, 'Edit', None) or combo)
    if not edit:
        return False
    user32.SendMessageW(edit, WM_SETTEXT, 0, ctypes.cast(ctypes.c_wchar_p(path), ctypes.c_void_p).value)
    time.sleep(0.3)
    user32.PostMessageW(box, WM_COMMAND, 1, 0)  # IDOK
    return wait_until(lambda: not user32.FindWindowW('#32770', title))


with Live(start_wait=5, settings={'backgroundImage': PICTURE, 'backgroundImageOpacity': 0.5}) as t:
    def give_back():
        """If the file box left Termi-nous in front: dismissed, it gives the focus back (the show-or-hide hotkey's
        message)."""
        if user32.GetForegroundWindow() in (t.hwnd, t.bar()):
            user32.PostMessageW(t.hwnd, WM_HOTKEY, 1, 0)
            wait_until(lambda: user32.GetForegroundWindow() not in (t.hwnd, t.bar()), 3.0)
            time.sleep(0.8)

    shown = pixel(t)
    t.shot('theme-background')
    t.check(magenta(shown), 'the background picture shows behind the pane', repr(shown))

    palette(t, 'Remove the Background Picture')
    time.sleep(0.8)
    gone = pixel(t)
    t.shot('theme-removed')
    t.check(settings(t).get('backgroundImage') == '' and not magenta(gone), 'removing it from the palette',
            repr(gone))

    palette(t, 'Choose a Background Picture')
    t.check(fill_file_box('Choose a Background Picture', PICTURE), 'the open box took the picture')
    time.sleep(1.0)
    t.check(settings(t).get('backgroundImage') == PICTURE, 'settings.json names it',
            repr(settings(t).get('backgroundImage')))
    give_back()

    if os.path.exists(EXPORTED):
        os.remove(EXPORTED)
    palette(t, "Export This Pane's Colour Scheme")
    t.check(fill_file_box('Export Colour Scheme', EXPORTED), 'the save box took the name')
    time.sleep(0.8)
    give_back()
    try:
        exported = json.load(open(EXPORTED, encoding='utf-8'))
    except (OSError, ValueError):
        exported = {}
    t.check(exported.get('name') and len(exported.get('brightWhite', '')) == 7 and exported.get('background'),
            'the scheme was exported as JSON', json.dumps(exported)[:200])

    palette(t, 'Import Colour Schemes from a File')
    t.check(fill_file_box('Import Colour Schemes', ITERM), 'the open box took the .itermcolors file')
    time.sleep(1.0)
    give_back()
    names = [s.get('name') for s in settings(t).get('schemes', [])]
    t.check(names.count('Live Deep Sea') == 1, 'the iTerm2 scheme is in settings.json, named after its file',
            repr(names))
    deep = next((s for s in settings(t).get('schemes', []) if s.get('name') == 'Live Deep Sea'), {})
    t.check(deep.get('background') == '#011627' and deep.get('brightWhite') == '#FF8000',
            'with its colours', json.dumps(deep)[:200])
    palette(t, 'Import Colour Schemes from a File')
    fill_file_box('Import Colour Schemes', ITERM)
    time.sleep(1.0)
    give_back()
    names = [s.get('name') for s in settings(t).get('schemes', [])]
    t.check(names.count('Live Deep Sea') == 1, 'importing it again adds nothing', repr(names))

    # Shown again, with the picture chosen through the box.
    again = pixel(t)
    if not magenta(again):  # dismissed: shown again
        user32.PostMessageW(t.hwnd, WM_HOTKEY, 1, 0)
        time.sleep(1.5)
        again = pixel(t)
    t.shot('theme-chosen')
    t.check(magenta(again), 'the picture chosen in the box shows', repr(again))
    give_back()
    failures = t.failures
raise SystemExit(1 if failures else 0)
