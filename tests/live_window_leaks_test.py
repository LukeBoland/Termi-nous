# Live leak check of Termi-nous's own windows (see live_harness.py). Tabs, panes, the settings dialog, the find
# overlay and detached windows are opened and closed many times, and the program's GDI objects, USER objects, kernel
# handles and top-level windows must not grow:
#
#   - a tab opened and closed;
#   - a pane split right and down, both closed;
#   - the settings dialog opened and cancelled;
#   - the command palette and Find in Scrollback opened and dismissed;
#   - a pane detached into its own window and merged back; a tab detached, and its window closed.
#
# Handles left open by other software loaded into the process (NVIDIA's capture module; see FOREIGN) aren't counted.
# When handles grow, the test says which types and named objects there are more of (handle_types.py).
#
# Every round is run twice first (fonts, caches and the like are made once), then the counts are taken, then ROUNDS
# more rounds. Keys are posted to the panel; nothing is typed for real. settings.json and workspace.json are put back
# by the harness.
#
#   python tests\live_window_leaks_test.py [rounds]
import ctypes
import sys
import time
from ctypes import wintypes

from handle_types import grown, handle_names, handle_types
from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane, press_button, user32

ROUNDS = int(sys.argv[1]) if len(sys.argv) > 1 else 15
CHOSEN_NAMES = sys.argv[2:]  # parts to run (see PARTS); all of them by default
# Named objects that other software in the process opens and doesn't close. NVIDIA's capture module (nvspcap64.dll,
# for its overlay and ShadowPlay) hooks Direct3D in every process and opens this section and its mutex again for
# each Direct3D device: one for each detached window's render target.
FOREIGN = ['{2627E361-24E2-4F14-99ED-A20D0685D8DD}']
VK_P, VK_ESCAPE = 0x50, 0x1B
IDCANCEL = 2
WM_SYSCOMMAND, WM_CLOSE = 0x0112, 0x0010
SYS_MERGE_PANE = 0x0020

kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
kernel32.OpenProcess.restype = wintypes.HANDLE
user32.FindWindowW.restype = wintypes.HWND
user32.GetGuiResources.argtypes = [wintypes.HANDLE, wintypes.DWORD]


def wait_until(condition, seconds=8.0, step=0.1):
    end = time.time() + seconds
    while time.time() < end:
        value = condition()
        if value:
            return value
        time.sleep(step)
    return condition()


def windows_of(pid, cls=None, visible_only=False):
    found = []
    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def each(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value != pid or (visible_only and not user32.IsWindowVisible(hwnd)):
            return True
        if cls:
            name = ctypes.create_unicode_buffer(128)
            user32.GetClassNameW(hwnd, name, 128)
            if name.value != cls:
                return True
        found.append(hwnd)
        return True
    user32.EnumWindows(proc(each), 0)
    return found


class Counts:
    def __init__(self, pid):
        self.pid = pid
        self.process = kernel32.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION

    def take(self):
        handles = wintypes.DWORD()
        kernel32.GetProcessHandleCount(self.process, ctypes.byref(handles))
        return {'gdi': user32.GetGuiResources(self.process, 0), 'user': user32.GetGuiResources(self.process, 1),
                'handles': handles.value, 'windows': len(windows_of(self.pid))}

    def close(self):
        kernel32.CloseHandle(self.process)


def palette(t, action, wait=1.0):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.45)
    t.send_text(action)
    time.sleep(0.35)
    t.press(VK_RETURN, wait=wait)


def tab(t, pid, problems):
    """A tab, opened and closed."""
    palette(t, 'New Default Tab', 1.5)
    palette(t, 'Close Active Pane', 1.0)


def splits(t, pid, problems):
    """Two splits, both closed."""
    palette(t, 'Split Pane Right', 1.2)
    palette(t, 'Split Pane Down', 1.2)
    palette(t, 'Close Active Pane', 0.8)
    palette(t, 'Close Active Pane', 0.8)


def settings_dialog(t, pid, problems):
    """The settings dialog, cancelled."""
    palette(t, 'Settings...', 0.3)
    box = wait_until(lambda: user32.FindWindowW('#32770', 'Termi-nous Settings'), 6.0)
    if box:
        press_button(box, IDCANCEL)
        if not wait_until(lambda: not user32.IsWindow(box), 6.0):
            problems.append('the settings dialog stayed open')
    else:
        problems.append('no settings dialog')


def overlays(t, pid, problems):
    """The palette and the find overlay, dismissed."""
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.4)
    t.press(VK_ESCAPE, wait=0.3)
    palette(t, 'Find in Scrollback', 0.5)
    t.send_text('nothing like this')
    t.press(VK_ESCAPE, wait=0.4)


def detached_pane(t, pid, problems):
    """A pane detached and merged back."""
    palette(t, 'Split Pane Right', 1.2)
    palette(t, 'Detach Active Pane into New Window', 0.3)
    detached = wait_until(lambda: windows_of(pid, 'TermiNousDetachedWindowClass', True), 6.0)
    if detached:
        user32.PostMessageW(detached[0], WM_SYSCOMMAND, SYS_MERGE_PANE, 0)
        if not wait_until(lambda: not user32.IsWindow(detached[0]), 6.0):
            problems.append('the detached pane did not merge back')
        time.sleep(0.5)
        palette(t, 'Close Active Pane', 0.8)
    else:
        problems.append('no window for the detached pane')


def detached_tab(t, pid, problems):
    """A tab detached, and its window closed."""
    palette(t, 'New Default Tab', 1.5)
    palette(t, 'Detach Active Tab into New Window', 0.3)
    detached = wait_until(lambda: windows_of(pid, 'TermiNousDetachedWindowClass', True), 6.0)
    if detached:
        user32.PostMessageW(detached[0], WM_CLOSE, 0, 0)
        if not wait_until(lambda: not user32.IsWindow(detached[0]), 6.0):
            problems.append('the detached tab\'s window stayed open')
    else:
        problems.append('no window for the detached tab')
    time.sleep(0.5)


PARTS = {f.__name__: f for f in (tab, splits, settings_dialog, overlays, detached_pane, detached_tab)}
CHOSEN = [PARTS[n] for n in CHOSEN_NAMES] if CHOSEN_NAMES else list(PARTS.values())


def round_of(t, pid, problems):
    for part in CHOSEN:
        part(t, pid, problems)


def main():
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'defaultProfile': 'Command Prompt'}) as t:
        pid = t.proc.pid
        counts = Counts(pid)
        try:
            problems = []
            for _ in range(2):
                round_of(t, pid, problems)
            time.sleep(2.0)
            before = counts.take()
            types_before, names_before = handle_types(pid), handle_names(pid)
            print('after two rounds: %s' % before, flush=True)
            for i in range(ROUNDS):
                round_of(t, pid, problems)
                if (i + 1) % 5 == 0:
                    print('after %d more: %s' % (i + 1, counts.take()), flush=True)
            time.sleep(2.0)
            after = counts.take()
            print('handles there are more of: %s' % grown(types_before, handle_types(pid)), flush=True)
            names_after = handle_names(pid)
            foreign = 0
            for (kind, name), n in names_after.items():
                more = n - names_before.get((kind, name), 0)
                if more > 0:
                    print('  %s %r +%d' % (kind, name, more), flush=True)
                    if any(f in name for f in FOREIGN):
                        foreign += more
            if foreign:
                print('  (%d of them opened by other software in the process, not counted)' % foreign, flush=True)
                after['handles'] -= foreign
            t.check(not problems, 'every round opened and closed what it should', '; '.join(problems[:5]))
            t.check(len(windows_of(pid, 'TermiNousDetachedWindowClass')) == 0, 'no detached window is left')
            # A little slack: a shell's console host, or a thread pool's handles, come and go on their own.
            t.check(after['windows'] <= before['windows'], 'top-level windows don\'t grow', '%s -> %s' % (before, after))
            t.check(after['gdi'] <= before['gdi'] + 10, 'GDI objects don\'t grow', '%s -> %s' % (before, after))
            t.check(after['user'] <= before['user'] + 10, 'USER objects don\'t grow', '%s -> %s' % (before, after))
            t.check(after['handles'] <= before['handles'] + 30, 'kernel handles don\'t grow',
                    '%s -> %s' % (before, after))
            t.check(bool(user32.IsWindow(t.hwnd)), 'and Termi-nous still runs')
        finally:
            counts.close()
    return 1 if t.failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
