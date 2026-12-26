# Reading and driving Termi-nous's dialogs from outside, for the live tests: child windows, list boxes, list views
# (whose text and state live in Termi-nous's process, so they are read and written through memory there), the
# Settings dialog's pages, message boxes, and screenshots of one window.
import ctypes
import os
import time
from ctypes import wintypes

from live_harness import KEYEVENTF_KEYUP, VK_RETURN, _key, _send, save_png, screenshot_rect, user32

kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
kernel32.OpenProcess.restype = wintypes.HANDLE
kernel32.VirtualAllocEx.restype = ctypes.c_void_p
kernel32.VirtualAllocEx.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD, wintypes.DWORD]
kernel32.VirtualFreeEx.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD]
kernel32.WriteProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
kernel32.ReadProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.GetDlgCtrlID.argtypes = [wintypes.HWND]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
EnumProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.EnumChildWindows.argtypes = [wintypes.HWND, EnumProc, wintypes.LPARAM]
user32.EnumWindows.argtypes = [EnumProc, wintypes.LPARAM]

WM_HOTKEY, WM_COMMAND = 0x0312, 0x0111
LB_GETCOUNT, LB_GETTEXT, LB_GETTEXTLEN, LB_SETCURSEL, LBN_SELCHANGE = 0x018B, 0x0189, 0x018A, 0x0186, 1
BM_CLICK, IDOK, IDCANCEL = 0x00F5, 1, 2
LVM_GETITEMCOUNT, LVM_GETITEMTEXTW, LVM_SETITEMSTATE, LVM_GETITEMSTATE = 0x1004, 0x1073, 0x102B, 0x102C
LVIS_STATEIMAGEMASK = 0xF000
ID_TABS = 90  # the Settings dialog's list of pages
SETTINGS_TITLE = 'Termi-nous Settings'


def wait_until(condition, seconds=6.0, step=0.2):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(step)
    return condition()


def children(parent):
    found = []

    def each(h, _):
        found.append(h)
        return True

    user32.EnumChildWindows(parent, EnumProc(each), 0)
    return found


def text_of(h):
    buf = ctypes.create_unicode_buffer(1024)
    user32.GetWindowTextW(h, buf, 1024)
    return buf.value


def class_of(h):
    buf = ctypes.create_unicode_buffer(64)
    user32.GetClassNameW(h, buf, 64)
    return buf.value


def visible_child(parent, ctrl_id=None, cls=None, text=None):
    for h in children(parent):
        if not user32.IsWindowVisible(h):
            continue
        if ctrl_id is not None and user32.GetDlgCtrlID(h) != ctrl_id:
            continue
        if cls is not None and class_of(h) != cls:
            continue
        if text is not None and text_of(h).replace('&', '') != text:
            continue
        return h
    return None


def listbox_items(lb):
    items = []
    for i in range(user32.SendMessageW(lb, LB_GETCOUNT, 0, 0)):
        n = user32.SendMessageW(lb, LB_GETTEXTLEN, i, 0)
        buf = ctypes.create_unicode_buffer(max(n, 0) + 1)
        user32.SendMessageW(lb, LB_GETTEXT, i, ctypes.cast(buf, ctypes.c_void_p).value)
        items.append(buf.value)
    return items


class LVITEMW(ctypes.Structure):
    _fields_ = [('mask', wintypes.UINT), ('iItem', ctypes.c_int), ('iSubItem', ctypes.c_int),
                ('state', wintypes.UINT), ('stateMask', wintypes.UINT), ('pszText', ctypes.c_void_p),
                ('cchTextMax', ctypes.c_int), ('iImage', ctypes.c_int), ('lParam', ctypes.c_void_p),
                ('iIndent', ctypes.c_int), ('iGroupId', ctypes.c_int), ('cColumns', wintypes.UINT),
                ('puColumns', ctypes.c_void_p), ('piColFmt', ctypes.c_void_p), ('iGroup', ctypes.c_int)]


class Remote:
    """A block of memory in another process, for messages whose arguments are pointers."""

    def __init__(self, pid, size):
        self.proc = kernel32.OpenProcess(0x0008 | 0x0010 | 0x0020, False, pid)  # VM_OPERATION, VM_READ, VM_WRITE
        self.size = size
        self.addr = kernel32.VirtualAllocEx(self.proc, None, size, 0x3000, 0x04)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        kernel32.VirtualFreeEx(self.proc, self.addr, 0, 0x8000)
        kernel32.CloseHandle(self.proc)

    def write(self, obj, offset=0):
        kernel32.WriteProcessMemory(self.proc, self.addr + offset, ctypes.byref(obj), ctypes.sizeof(obj), None)

    def read_text(self, offset, chars):
        buf = ctypes.create_unicode_buffer(chars)
        kernel32.ReadProcessMemory(self.proc, self.addr + offset, buf, chars * 2, None)
        return buf.value


def listview_rows(lv, pid, columns=2):
    size, chars = ctypes.sizeof(LVITEMW), 1024
    rows = []
    with Remote(pid, size + chars * 2) as mem:
        for row in range(user32.SendMessageW(lv, LVM_GETITEMCOUNT, 0, 0)):
            cells = []
            for col in range(columns):
                mem.write(LVITEMW(mask=1, iItem=row, iSubItem=col, pszText=mem.addr + size, cchTextMax=chars))
                user32.SendMessageW(lv, LVM_GETITEMTEXTW, row, mem.addr)
                cells.append(mem.read_text(size, chars))
            rows.append(cells)
    return rows


def listview_checked(lv, row):
    return (user32.SendMessageW(lv, LVM_GETITEMSTATE, row, LVIS_STATEIMAGEMASK) >> 12) == 2


def listview_set_checked(lv, pid, row, checked):
    with Remote(pid, ctypes.sizeof(LVITEMW)) as mem:
        mem.write(LVITEMW(state=(2 if checked else 1) << 12, stateMask=LVIS_STATEIMAGEMASK))
        user32.SendMessageW(lv, LVM_SETITEMSTATE, row, mem.addr)


def listview_select(lv, pid, row):
    """Selects a row of a list in another process (selected and focused), as a click would."""
    with Remote(pid, ctypes.sizeof(LVITEMW)) as mem:
        mem.write(LVITEMW(state=3, stateMask=3))  # LVIS_FOCUSED | LVIS_SELECTED
        user32.SendMessageW(lv, LVM_SETITEMSTATE, row, mem.addr)


def open_settings(t):
    user32.PostMessageW(t.hwnd, WM_HOTKEY, 2, 0)  # the Settings hotkey
    return wait_until(lambda: user32.FindWindowW('#32770', SETTINGS_TITLE))


def settings_pages(dialog):
    return listbox_items(user32.GetDlgItem(dialog, ID_TABS))


def show_page(dialog, title):
    """Shows the Settings page `title`; False if there is none by that name."""
    tabs = user32.GetDlgItem(dialog, ID_TABS)
    names = listbox_items(tabs)
    if title not in names:
        return False
    user32.SendMessageW(tabs, LB_SETCURSEL, names.index(title), 0)
    user32.SendMessageW(dialog, WM_COMMAND, (LBN_SELCHANGE << 16) | ID_TABS, tabs)
    time.sleep(0.8)
    return True


def close_dialog(dialog):
    user32.SendMessageW(dialog, WM_COMMAND, IDCANCEL, 0)
    return bool(wait_until(lambda: not user32.IsWindow(dialog), 4))


def pick_folder(title, path):
    """Windows' folder box: the path typed as fill_file_box does, which goes into that folder, then Enter again to
    choose it, the box checked to be in front before each key. True once it has closed."""
    box = wait_until(lambda: user32.FindWindowW('#32770', title), 8.0)
    if not box:
        return False
    time.sleep(0.8)
    if user32.GetForegroundWindow() != box:
        user32.SetForegroundWindow(box)
        time.sleep(0.5)

    def key(inputs):
        if user32.GetForegroundWindow() != box:
            user32.PostMessageW(box, 0x0111, 2, 0)
            raise SystemExit('The folder box is not in front: stopping before typing.')
        _send(inputs)
        time.sleep(0.01)

    enter = [_key(VK_RETURN), _key(VK_RETURN, 0, KEYEVENTF_KEYUP)]
    key([_key(0x11), _key(0x41), _key(0x41, 0, KEYEVENTF_KEYUP), _key(0x11, 0, KEYEVENTF_KEYUP)])  # Ctrl+A
    for ch in path:
        key([_key(0, ord(ch), 0x0004), _key(0, ord(ch), 0x0004 | KEYEVENTF_KEYUP)])  # KEYEVENTF_UNICODE
    time.sleep(0.3)
    key(enter)
    if wait_until(lambda: not user32.FindWindowW('#32770', title), 1.5):
        return True
    key(enter)  # in the folder now: choose it
    if wait_until(lambda: not user32.FindWindowW('#32770', title), 5.0):
        return True
    user32.PostMessageW(box, 0x0111, 2, 0)
    return False


def message_boxes(pid, title='Termi-nous'):
    """The visible message boxes of process `pid` with `title`: [(hwnd, its text)]."""
    found = []

    def each(h, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(h, ctypes.byref(owner))
        if owner.value == pid and class_of(h) == '#32770' and text_of(h) == title and user32.IsWindowVisible(h):
            texts = [text_of(c) for c in children(h) if class_of(c) == 'Static' and text_of(c)]
            found.append((h, '\n'.join(texts)))
        return True

    user32.EnumWindows(EnumProc(each), 0)
    return found


def dialogs_of(pid):
    """Every visible dialog-class window of process `pid`: [(hwnd, title, [its buttons' texts])]."""
    found = []

    def each(h, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(h, ctypes.byref(owner))
        if owner.value == pid and class_of(h) == '#32770' and user32.IsWindowVisible(h):
            buttons = [text_of(c).replace('&', '') for c in children(h) if class_of(c) == 'Button']
            found.append((h, text_of(h), buttons))
        return True

    user32.EnumWindows(EnumProc(each), 0)
    return found


def click_button(box, text):
    """Clicks the button labelled `text` (ignoring &) in `box`; False if it has none."""
    for c in children(box):
        if class_of(c) == 'Button' and text_of(c).replace('&', '') == text:
            user32.PostMessageW(c, BM_CLICK, 0, 0)
            return True
    return False


def dismiss_box(box):
    """Clicks a message box's first button (its only one, for MB_OK): a WM_COMMAND posted to the box is ignored."""
    buttons = [c for c in children(box) if class_of(c) == 'Button' and user32.IsWindowVisible(c)]
    if buttons:
        user32.PostMessageW(buttons[0], BM_CLICK, 0, 0)
    return bool(wait_until(lambda: not user32.IsWindow(box) or not user32.IsWindowVisible(box), 4))


def shot_window(name, hwnd):
    r = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    w, h, data = screenshot_rect(r.left, r.top, r.right - r.left, r.bottom - r.top)
    folder = os.path.join(os.environ['TEMP'], 'tn-live')
    os.makedirs(folder, exist_ok=True)
    path = os.path.join(folder, name + '.png')
    save_png(path, w, h, data)
    print('shot   %s (%s)' % (name, path), flush=True)
    return path
