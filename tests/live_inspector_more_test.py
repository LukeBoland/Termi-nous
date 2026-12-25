# Live test of more of the Output Inspector, in the running program (see live_harness.py), in Command Prompt:
#   - JSON Lines read as JSON Lines, its table, and rows copied as CSV and as tab-separated text from the right-click
#     menu (one cell with a comma and a quote, quoted as CSV quotes it);
#   - several YAML documents read as a list of them;
#   - a Markdown table read as a table;
#   - Selection as the source: only the selected lines read;
#   - Whole session as the source, and the automatic fall back to it once the JSON has scrolled off the screen;
#   - a large output (3,000 CSV rows) read as a table, and a JSON array of 25,000 items read as a tree;
#   - the light and high contrast themes (screenshots).
# Messages are posted or sent to the panel on DISPLAY1; the real mouse and keyboard aren't used. The clipboard is put
# back afterwards.
#
#   python tests\live_inspector_more_test.py
import ctypes
import json
import os
import time
from ctypes import wintypes

from live_harness import Live, pane, VK_CONTROL, VK_SHIFT, user32, get_clipboard, set_clipboard
from live_dialogs import children, class_of, shot_window, wait_until

VK_I, VK_DOWN, VK_RETURN, VK_ESCAPE = 0x49, 0x28, 0x0D, 0x1B
WM_GETTEXT, WM_GETTEXTLENGTH, WM_COMMAND, WM_KEYDOWN, WM_NOTIFY = 0x000D, 0x000E, 0x0111, 0x0100, 0x004E
WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP, MK_LBUTTON = 0x0200, 0x0201, 0x0202, 0x0001
CB_SETCURSEL, CB_GETCOUNT, CBN_SELCHANGE = 0x014E, 0x0146, 1
LVM_GETITEMCOUNT, LVM_SETITEMSTATE, LVM_GETHEADER, HDM_GETITEMCOUNT = 0x1004, 0x102B, 0x101F, 0x1200
TVM_GETCOUNT = 0x1105
MN_GETHMENU = 0x01E1
kIdSource, kIdFormat, kIdView, kIdRefresh = 100, 101, 102, 103
SOURCE_AUTO, SOURCE_SELECTION, SOURCE_ALL = 0, 1, 4

user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]

FOLDER = os.path.join(os.environ['TEMP'], 'tn-live', 'inspector-more')
FILES = {
    'jsonl.txt': '{"name":"web","note":"a, \\"b\\"","n":1}\n{"name":"db","note":"plain","n":2}\n{"name":"cache","note":"x","n":3}\n',
    'yaml.txt': 'name: web\nport: 80\n---\nname: db\nport: 5432\n---\nname: cache\nport: 6379\n',
    'mdtable.txt': '| Name | Port |\n|---|---:|\n| web | 80 |\n| db | 5432 |\n',
    'json.txt': '{"service": "web", "replicas": 3, "ports": [80, 443]}\n',
    'big.csv': 'id,name,value\n' + ''.join('%d,item%d,%d\n' % (i, i, i * 7) for i in range(3000)),
    'bigtree.json': json.dumps(list(range(25000))) + '\n',
}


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


def choose(panel, ctrl_id, index):
    combo = child(panel, ctrl_id=ctrl_id)
    user32.SendMessageW(combo, CB_SETCURSEL, index, None)
    user32.SendMessageW(panel, WM_COMMAND, (CBN_SELCHANGE << 16) | ctrl_id, combo)
    time.sleep(0.8)


def view(panel, name):
    """Chooses a view by its name in the view box (Tree, Table, Text)."""
    combo = child(panel, ctrl_id=kIdView)
    for i in range(user32.SendMessageW(combo, CB_GETCOUNT, 0, None)):
        buf = ctypes.create_unicode_buffer(32)
        user32.SendMessageW(combo, 0x0148, i, ctypes.cast(buf, ctypes.c_void_p).value)  # CB_GETLBTEXT
        if buf.value == name:
            choose(panel, kIdView, i)
            return True
    return False


def menu_window():
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(h, _):
        if class_of(h) == '#32768' and user32.IsWindowVisible(h):
            found.append(h)
        return True
    user32.EnumWindows(each, 0)
    return found[0] if found else None


class NMHDR(ctypes.Structure):
    _fields_ = [('hwndFrom', wintypes.HWND), ('idFrom', ctypes.c_size_t), ('code', ctypes.c_int)]


class LVITEMW(ctypes.Structure):
    _fields_ = [('mask', wintypes.UINT), ('iItem', ctypes.c_int), ('iSubItem', ctypes.c_int), ('state', wintypes.UINT),
                ('stateMask', wintypes.UINT), ('pszText', ctypes.c_void_p), ('cchTextMax', ctypes.c_int),
                ('iImage', ctypes.c_int), ('lParam', ctypes.c_ssize_t), ('iIndent', ctypes.c_int),
                ('iGroupId', ctypes.c_int), ('cColumns', wintypes.UINT), ('puColumns', ctypes.c_void_p),
                ('piColFmt', ctypes.c_void_p), ('iGroup', ctypes.c_int)]


def select_all_rows(pid, lv):
    """Every row of the list selected, as Ctrl+A does (LVM_SETITEMSTATE on item -1, sent with its LVITEM in Termi-nous)."""
    from live_dialogs import Remote
    with Remote(pid, ctypes.sizeof(LVITEMW)) as mem:
        mem.write(LVITEMW(stateMask=0x0002, state=0x0002))  # LVIS_SELECTED
        user32.SendMessageW(lv, LVM_SETITEMSTATE, ctypes.c_size_t(-1).value, mem.addr)


def table_menu(panel, lv, name):
    """A right click posted on the table's first row (the list sends NM_RCLICK itself) and `name` chosen from its menu."""
    y = 30  # below the header
    user32.PostMessageW(lv, 0x0204, 0x0002, (y << 16) | 20)  # WM_RBUTTONDOWN, MK_RBUTTON
    user32.PostMessageW(lv, 0x0205, 0, (y << 16) | 20)  # WM_RBUTTONUP
    menu_hwnd = wait_until(menu_window, 4)
    if not menu_hwnd:
        return None
    menu = user32.SendMessageW(menu_hwnd, MN_GETHMENU, 0, None)
    labels = []
    for i in range(user32.GetMenuItemCount(menu)):
        buf = ctypes.create_unicode_buffer(128)
        user32.GetMenuStringW(menu, i, buf, 128, 0x0400)
        labels.append(buf.value.split('\t')[0])
    for _ in range(labels.index(name) + 1 if name in labels else 0):
        user32.PostMessageW(menu_hwnd, WM_KEYDOWN, VK_DOWN, None)
        time.sleep(0.1)
    user32.PostMessageW(menu_hwnd, WM_KEYDOWN, VK_RETURN if name in labels else VK_ESCAPE, None)
    wait_until(lambda: not menu_window(), 3)
    time.sleep(0.3)
    return labels


def run_dark(paths):
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'theme': 'dark', 'scrollback': 50000}) as t:
        pid = t.proc.pid
        panel = None

        def show(name):
            nonlocal panel
            t.run('cls')
            t.run('type "%s"' % paths[name], wait=2.0)
            if not panel:
                t.press(VK_I, [VK_CONTROL, VK_SHIFT], 2.0)
                panel = wait_until(lambda: panel_of(t.hwnd), 6)
                if not panel:
                    raise RuntimeError('no inspector panel')
            else:
                began = time.time()
                user32.SendMessageW(panel, WM_COMMAND, kIdRefresh, child(panel, ctrl_id=kIdRefresh))
                return time.time() - began
            return 0.0

        status = lambda: text_of(child(panel, cls='Static'))

        # JSON Lines, its table, and copying rows.
        show('jsonl.txt')
        lv = child(panel, cls='SysListView32')
        t.check(status().startswith('JSON Lines'), 'JSON Lines read as JSON Lines', status())
        t.check(view(panel, 'Table') and user32.SendMessageW(lv, LVM_GETITEMCOUNT, 0, None) == 3,
                'JSON Lines: its table has 3 rows', str(user32.SendMessageW(lv, LVM_GETITEMCOUNT, 0, None)))
        select_all_rows(pid, lv)
        set_clipboard('')
        labels = table_menu(panel, lv, 'Copy rows as CSV')
        csv = (get_clipboard() or '').replace('\r\n', '\n')
        t.check(labels == ['Copy rows', 'Copy rows as CSV'], 'the table\'s menu', repr(labels))
        t.check(csv == 'web,"a, ""b""",1\ndb,plain,2\ncache,x,3\n', 'Copy rows as CSV: quoted where needed', ascii(csv))
        set_clipboard('')
        table_menu(panel, lv, 'Copy rows')
        tabbed = (get_clipboard() or '').replace('\r\n', '\n')
        t.check(tabbed == 'web\ta, "b"\t1\ndb\tplain\t2\ncache\tx\t3\n', 'Copy rows: tab-separated, not quoted', ascii(tabbed))
        shot_window('inspector_more_jsonl_table', panel)

        # Several YAML documents: a list of them.
        show('yaml.txt')
        tree = child(panel, cls='SysTreeView32')
        t.check(status().startswith('YAML: 3 items'), 'three YAML documents read as a list of 3', status())
        t.check(user32.SendMessageW(tree, TVM_GETCOUNT, 0, None) >= 3, 'their tree', str(user32.SendMessageW(tree, TVM_GETCOUNT, 0, None)))

        # A Markdown table: a table.
        show('mdtable.txt')
        t.check(status().startswith('CSV') and view(panel, 'Table') and user32.SendMessageW(lv, LVM_GETITEMCOUNT, 0, None) == 2,
                'a Markdown table read as a table of 2 rows', status())

        # Selection as the source: only the selected lines (the YAML's first document, dragged over).
        t.run('cls')
        t.run('type "%s"' % paths['yaml.txt'], wait=2.0)
        r = wintypes.RECT()
        user32.GetClientRect(t.hwnd, ctypes.byref(r))
        at = lambda col, row: ((37 + row * 16) << 16) | (6 + col * 7 + 1)
        user32.PostMessageW(t.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, at(0, 2))  # row 2: "name: web" (row 1 is the command)
        for row in (2, 3):
            user32.PostMessageW(t.hwnd, WM_MOUSEMOVE, MK_LBUTTON, at(12, row))
            time.sleep(0.05)
        user32.PostMessageW(t.hwnd, WM_LBUTTONUP, 0, at(12, 3))
        time.sleep(0.5)
        choose(panel, kIdSource, SOURCE_SELECTION)
        t.check(status().startswith('YAML: 2 keys') and 'the selection' in status(), 'Selection: only the selected lines read',
                status())
        shot_window('inspector_more_selection', panel)

        # Whole session, and the automatic fall back to it once the JSON is off the screen. A click clears the selection.
        user32.PostMessageW(t.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, at(0, 10))
        user32.PostMessageW(t.hwnd, WM_LBUTTONUP, 0, at(0, 10))
        time.sleep(0.3)
        t.run('cls')
        t.run('type "%s"' % paths['json.txt'], wait=1.5)
        t.run('for /l %i in (1,1,80) do @echo filler line %i', wait=3.0)
        t.run('rem', wait=1.0)  # a last command with no output: Automatic reads the screen
        choose(panel, kIdSource, SOURCE_ALL)
        t.check(status().startswith('JSON') and 'the whole session' in status(), 'Whole session: the JSON further up read', status())
        choose(panel, kIdSource, SOURCE_AUTO)
        t.check(status().startswith('JSON') and 'the whole session' in status(),
                'Automatic: nothing on the screen reads, so the whole session is read', status())

        # Large outputs.
        took = show('big.csv')
        view(panel, 'Table')
        rows = user32.SendMessageW(lv, LVM_GETITEMCOUNT, 0, None)
        t.check(status().startswith('CSV') and rows == 3000, '3,000 CSV rows read as a table (%.1f s)' % took, '%s; %d rows' % (status(), rows))
        took = show('bigtree.json')
        t.check(status().startswith('JSON: 25000 items'), 'a JSON array of 25,000 items read (%.1f s)' % took, status())
        view(panel, 'Tree')
        count = user32.SendMessageW(tree, TVM_GETCOUNT, 0, None)
        t.check(count == 20001, 'its tree shows the first 20,000 and a line for the rest (%d)' % count)
        shot_window('inspector_more_bigtree', panel)
        return t.failures


def run_theme(theme, paths):
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'theme': theme}) as t:
        t.run('cls')
        t.run('type "%s"' % paths['jsonl.txt'], wait=2.0)
        t.press(VK_I, [VK_CONTROL, VK_SHIFT], 2.0)
        panel = wait_until(lambda: panel_of(t.hwnd), 6)
        t.check(bool(panel), '%s: the inspector opens' % theme)
        if panel:
            shot_window('inspector_more_%s_tree' % theme, panel)
            view(panel, 'Table')
            shot_window('inspector_more_%s_table' % theme, panel)
        return t.failures


def main():
    os.makedirs(FOLDER, exist_ok=True)
    paths = {}
    for name, text in FILES.items():
        paths[name] = os.path.join(FOLDER, name)
        with open(paths[name], 'w', newline='\r\n') as f:
            f.write(text)
    clip = get_clipboard()
    try:
        failures = run_dark(paths)
        for theme in ('light', 'highContrast'):
            failures += run_theme(theme, paths)
        return failures
    finally:
        set_clipboard(clip)
        for p in paths.values():
            if os.path.exists(p):
                os.remove(p)
        os.rmdir(FOLDER)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
