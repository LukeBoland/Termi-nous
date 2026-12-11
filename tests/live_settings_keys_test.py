# Live test of keyboard navigation in the Settings dialog, in the running program (see live_harness.py):
#
#   - Tab goes through the controls of the page shown and the dialog's own (tabs, Save, Cancel), and comes round again;
#   - Ctrl+Tab and Ctrl+Shift+Tab change page, as in other Windows dialogs with tabs;
#   - Alt and a letter ticks a box (Alt+A, Auto-hide), and again unticks it;
#   - the arrow keys move between the "Show on" choices (and pick them, as such choices do);
#   - Esc closes the dialog without saving: settings.json and the sign-in entry as they were.
#
# Typed with the real keyboard, checking before each key that the dialog is in front. Doesn't start if the PC is in use.
#
#   python tests\live_settings_keys_test.py
import ctypes
import time
from ctypes import wintypes

from live_harness import KEYEVENTF_KEYUP, Live, _key, _send, user32

VK_TAB, VK_SHIFT, VK_CONTROL, VK_MENU, VK_ESCAPE, VK_DOWN, VK_UP = 0x09, 0x10, 0x11, 0x12, 0x1B, 0x28, 0x26
VK_A = 0x41
WM_HOTKEY, BM_GETCHECK, TCM_GETCURSEL = 0x0312, 0x00F0, 0x130B


class GUITHREADINFO(ctypes.Structure):
    _fields_ = [('cbSize', wintypes.DWORD), ('flags', wintypes.DWORD), ('hwndActive', wintypes.HWND),
                ('hwndFocus', wintypes.HWND), ('hwndCapture', wintypes.HWND), ('hwndMenuOwner', wintypes.HWND),
                ('hwndMoveSize', wintypes.HWND), ('hwndCaret', wintypes.HWND), ('rcCaret', wintypes.RECT)]


class LASTINPUTINFO(ctypes.Structure):
    _fields_ = [('cbSize', ctypes.c_uint), ('dwTime', ctypes.c_uint)]


user32.GetGUIThreadInfo.argtypes = [wintypes.DWORD, ctypes.POINTER(GUITHREADINFO)]
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.GetDlgItem.restype = wintypes.HWND
user32.IsWindowVisible.argtypes = [wintypes.HWND]
EnumProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.EnumChildWindows.argtypes = [wintypes.HWND, EnumProc, wintypes.LPARAM]


def text_of(hwnd):
    buf = ctypes.create_unicode_buffer(256)
    user32.GetWindowTextW(hwnd, buf, 256)
    return buf.value.replace('&', '')


def class_of(hwnd):
    buf = ctypes.create_unicode_buffer(64)
    user32.GetClassNameW(hwnd, buf, 64)
    return buf.value


def wait_until(condition, seconds=6.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def find_child(parent, cls, text=None):
    found = []

    def each(h, _):
        if class_of(h) == cls and (text is None or text_of(h).startswith(text)):
            found.append(h)
        return True

    user32.EnumChildWindows(parent, EnumProc(each), 0)
    return found[0] if found else None


info = LASTINPUTINFO(ctypes.sizeof(LASTINPUTINFO), 0)
user32.GetLastInputInfo(ctypes.byref(info))
if (ctypes.windll.kernel32.GetTickCount() - info.dwTime) < 3000:
    raise SystemExit('The PC is being used: not starting (the test types with the real keyboard).')

with Live(start_wait=5, keyboard=True) as t:
    before = open(t.settings_path, 'rb').read()
    user32.PostMessageW(t.hwnd, WM_HOTKEY, 2, 0)  # the Settings hotkey
    dialog = wait_until(lambda: user32.FindWindowW('#32770', 'Termi-nous Settings'))
    if not dialog:
        raise SystemExit('The Settings dialog did not open.')
    wait_until(lambda: user32.GetForegroundWindow() == dialog, 3.0)
    thread = user32.GetWindowThreadProcessId(dialog, None)

    def focused():
        gi = GUITHREADINFO()
        gi.cbSize = ctypes.sizeof(gi)
        user32.GetGUIThreadInfo(thread, ctypes.byref(gi))
        return gi.hwndFocus

    def key(vk, mods=()):
        if user32.GetForegroundWindow() != dialog:
            raise SystemExit('The Settings dialog is not in front: stopping before typing.')
        _send([_key(m) for m in mods] + [_key(vk), _key(vk, 0, KEYEVENTF_KEYUP)] +
              [_key(m, 0, KEYEVENTF_KEYUP) for m in reversed(mods)])
        time.sleep(0.35)

    tabs = find_child(dialog, 'SysTabControl32')  # (by id 0 would find a page: they have none)
    t.check(user32.GetForegroundWindow() == dialog, 'the dialog came to the front')

    # Tab round the dialog.
    seen = []
    start = focused()
    for _ in range(30):
        key(VK_TAB)
        f = focused()
        seen.append('%s "%s"' % (class_of(f), text_of(f)[:30]))
        if f == start:
            break
    print('       Tab went through: ' + ' | '.join(seen), flush=True)
    names = ' '.join(seen)
    t.check(focused() == start, 'Tab comes round again (%d stops)' % len(seen))
    # (Move Up is skipped while the first tab is selected, as it is then turned off.)
    t.check(all(n in names for n in ('Auto-hide', 'Start Termi-nous', 'Add "Open in', 'Move Down', 'The monitor', 'Save',
                                     'Cancel', 'SysListView32', 'SysTabControl32')),
            'Tab reaches the list, the buttons, the boxes, a choice of monitor, the tabs, Save and Cancel')

    # Ctrl+Tab and Ctrl+Shift+Tab: another page (General, Shortcuts, Plugins, plus one vertical tab per loaded plugin).
    TCM_GETITEMCOUNT = 0x1304
    tab_count = user32.SendMessageW(tabs, TCM_GETITEMCOUNT, 0, 0)
    t.check(tab_count >= 3, 'vertical settings tabs include core and loaded plugin tabs (%d total)' % tab_count)
    page = user32.SendMessageW(tabs, TCM_GETCURSEL, 0, 0)
    key(VK_TAB, [VK_CONTROL])
    after = user32.SendMessageW(tabs, TCM_GETCURSEL, 0, 0)
    t.check(after == (page + 1) % tab_count, 'Ctrl+Tab goes to the next page', 'page %d to %d' % (page, after))
    f = focused()
    t.check(user32.IsWindowVisible(f), 'with the focus on a control that shows (%s "%s")' % (class_of(f), text_of(f)[:30]))
    key(VK_TAB, [VK_CONTROL, VK_SHIFT])
    t.check(user32.SendMessageW(tabs, TCM_GETCURSEL, 0, 0) == page, 'Ctrl+Shift+Tab comes back',
            'page %d' % user32.SendMessageW(tabs, TCM_GETCURSEL, 0, 0))
    # Wrap around backwards from page 0 to the last plugin tab and forward again to page 0.
    key(VK_TAB, [VK_CONTROL, VK_SHIFT])
    t.check(user32.SendMessageW(tabs, TCM_GETCURSEL, 0, 0) == (page - 1) % tab_count,
            'Ctrl+Shift+Tab wraps to the last vertical plugin tab')
    key(VK_TAB, [VK_CONTROL])
    t.check(user32.SendMessageW(tabs, TCM_GETCURSEL, 0, 0) == page, 'Ctrl+Tab wraps back to the first page')

    # Alt+A: Auto-hide ticked and unticked.
    box = find_child(dialog, 'Button', 'Auto-hide')
    was = user32.SendMessageW(box, BM_GETCHECK, 0, 0)
    key(VK_A, [VK_MENU])
    now = user32.SendMessageW(box, BM_GETCHECK, 0, 0)
    t.check(now != was, 'Alt+A changes Auto-hide', 'from %d to %d' % (was, now))
    key(VK_A, [VK_MENU])
    t.check(user32.SendMessageW(box, BM_GETCHECK, 0, 0) == was, 'and again changes it back')

    # The arrow keys between the monitor choices.
    radios = [find_child(dialog, 'Button', 'The monitor with the focused'),
              find_child(dialog, 'Button', 'The monitor with the mouse'),
              find_child(dialog, 'Button', 'The monitor Termi-nous is on')]
    for _ in range(20):
        if focused() in radios:
            break
        key(VK_TAB)
    on_radio = focused() in radios
    if on_radio:
        first = focused()
        key(VK_UP)  # from the last choice (the one set for the test) to the one before it
        moved = focused()
        t.check(moved in radios and moved != first and user32.SendMessageW(moved, BM_GETCHECK, 0, 0) == 1,
                'Up moves to the monitor choice before and picks it',
                'from "%s" to %s "%s"' % (text_of(first), class_of(moved), text_of(moved)))
        key(VK_DOWN)
        back = focused()
        t.check(back == first and user32.SendMessageW(first, BM_GETCHECK, 0, 0) == 1, 'Down moves back',
                '%s "%s"' % (class_of(back), text_of(back)))
    else:
        t.check(False, 'Tab reaches the monitor choices')

    # Esc: closed, nothing saved.
    key(VK_ESCAPE)
    t.check(wait_until(lambda: not user32.FindWindowW('#32770', 'Termi-nous Settings'), 3.0), 'Esc closes the dialog')
    time.sleep(0.5)
    t.check(open(t.settings_path, 'rb').read() == before, 'without saving anything')
    failures = t.failures
raise SystemExit(1 if failures else 0)
