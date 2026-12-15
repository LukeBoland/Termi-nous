# Live test of the cursor showing where typing goes (see live_harness.py): a solid block in the terminal that has the
# keyboard, an empty box in every terminal that hasn't (another program in front, or another pane):
#
#   - the panel in front: its cursor is solid (it blinks, so several screenshots are taken and the brightest kept);
#   - a small window of the test's own takes the focus: the same cell now holds an empty box, its border lit and its
#     inside the background;
#   - the panel given the focus again: solid again;
#   - a pane detached into its own window, the same in it;
#   - a program that draws its own cursor (an inverse space, the real one hidden, as AI agents do): the same.
#
# The cursor's cell is found as the place where the focused and unfocused screenshots differ. This needs the panel in
# front and the focus moved for real (Termi-nous and a tkinter window take turns), so it only runs when the PC is idle.
#
#   python tests\live_cursor_focus_test.py [profile, such as "Windows PowerShell"; Command Prompt by default]
import ctypes
import os
import sys
import time
import tkinter
from ctypes import wintypes

from handle_types import wait_until, windows_of
from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane, user32

VK_P = 0x50
AGENT = os.path.join(os.environ['TEMP'], 'tn_cursor_agent.py')
# A stand-in for an AI agent's input box: the screen cleared, the real cursor hidden, "> hello" and an inverse space
# after it; the cursor shown again when it ends.
AGENT_SCRIPT = (
    "import sys, time\n"
    "sys.stdout.write('\\x1b[2J\\x1b[H\\x1b[?25l\\r\\n> hello\\x1b[7m \\x1b[27m')\n"
    "sys.stdout.flush()\n"
    "time.sleep(40)\n"
    "sys.stdout.write('\\x1b[?25h\\r\\n')\n"
)


def idle_seconds():
    class LastInput(ctypes.Structure):
        _fields_ = [('cbSize', ctypes.c_uint), ('dwTime', ctypes.c_uint)]
    li = LastInput()
    li.cbSize = ctypes.sizeof(li)
    user32.GetLastInputInfo(ctypes.byref(li))
    return (ctypes.windll.kernel32.GetTickCount() - li.dwTime) / 1000.0


def grab(hwnd):
    """The window's client area: (width, height, BGRA bytes)."""
    r = wintypes.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(r))
    p = wintypes.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(p))
    from live_harness import screenshot_rect
    return screenshot_rect(p.x, p.y, r.right, r.bottom)


def pixel(shot, x, y):
    w, _, data = shot
    i = (y * w + x) * 4
    return data[i + 2], data[i + 1], data[i]


def differ(a, b):
    return sum(abs(p - q) for p, q in zip(a, b)) > 60


def diff_box(a, b, top_rows, right_margin=0):
    """Bounding box (x0, y0, x1, y1) of the pixels that differ between two shots, within the top rows and short of
    the right margin, or None."""
    w, h, da = a
    db = b[2]
    xs, ys = [], []
    for y in range(min(h, top_rows)):
        row = slice(y * w * 4, (y * w + w - right_margin) * 4)
        if da[row] == db[row]:
            continue  # a whole screen is compared quickly
        for x in range(0, w - right_margin):
            if differ(pixel(a, x, y), pixel(b, x, y)):
                xs.append(x)
                ys.append(y)
    return (min(xs), min(ys), max(xs), max(ys)) if xs else None


def lit_count(shot, box):
    x0, y0, x1, y1 = box
    return sum(1 for y in range(y0, y1 + 1) for x in range(x0, x1 + 1) if sum(pixel(shot, x, y)) > 240)


def judge(shot, box, bare):
    """'solid', 'hollow' or 'none', from the cursor cell's inside and border: what differs from the cell without a
    cursor (bare: a shot of it, as the cursor blinks off, so a letter under the cursor isn't taken for it; or a
    background colour)."""
    x0, y0, x1, y1 = box
    inside = [(x, y) for y in range(y0 + 3, y1 - 2) for x in range(x0 + 3, x1 - 2)]
    border = ([(x, y0) for x in range(x0, x1 + 1)] + [(x, y1) for x in range(x0, x1 + 1)] +
              [(x0, y) for y in range(y0, y1 + 1)] + [(x1, y) for y in range(y0, y1 + 1)])
    is_shot = not isinstance(bare[2], int)  # (width, height, pixels) rather than a colour
    plain = (lambda x, y: pixel(bare, x, y)) if is_shot else (lambda x, y: bare)
    lit_inside = sum(1 for x, y in inside if differ(pixel(shot, x, y), plain(x, y))) / max(1, len(inside))
    lit_border = sum(1 for x, y in border if differ(pixel(shot, x, y), plain(x, y))) / max(1, len(border))
    if lit_inside > 0.6:
        return 'solid'
    if lit_border > 0.5 and lit_inside < 0.2:
        return 'hollow'
    return 'none (inside %.0f%%, border %.0f%% lit)' % (lit_inside * 100, lit_border * 100)


class Other:
    """A small window of the test's own, to take the focus from Termi-nous, away from the cursor (bottom right of the
    panel's monitor)."""

    def __init__(self, near):
        self.root = tkinter.Tk()
        self.root.title('tn cursor focus test')
        r = wintypes.RECT()
        user32.GetWindowRect(near, ctypes.byref(r))
        self.root.geometry('160x60+%d+%d' % (r.right - 200, r.bottom - 100))
        self.root.attributes('-topmost', True)
        self.root.update()
        self.hwnd = user32.GetParent(self.root.winfo_id()) or self.root.winfo_id()

    def take_focus(self):
        self.root.deiconify()
        self.root.lift()
        self.root.focus_force()
        self.root.update()
        user32.SetForegroundWindow(self.hwnd)
        for _ in range(10):
            self.root.update()
            time.sleep(0.05)

    def close(self):
        self.root.destroy()


def cursor_states(t, hwnd, other, top_rows, right_margin=0):
    """Focused shots (the brightest of several, as the cursor blinks), then unfocused ones; the cursor's cell, and
    what it is in each. Only the top rows are compared, short of the right margin (where the test's own window is)."""
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.4)
    if user32.GetForegroundWindow() != hwnd:
        return None, 'Termi-nous could not be brought to the front'
    other.take_focus()
    time.sleep(0.5)
    if user32.GetForegroundWindow() == hwnd:
        return None, 'the test window could not take the focus'
    unfocused = grab(hwnd)
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.3)
    best, best_lit, box = None, -1, None
    shots = []
    for _ in range(10):  # over more than one blink
        shot = grab(hwnd)
        shots.append(shot)
        b = diff_box(shot, unfocused, top_rows, right_margin)
        if b and (b[2] - b[0]) < 60 and (b[3] - b[1]) < 80:
            lit = lit_count(shot, b)
            if lit > best_lit:
                best, best_lit, box = shot, lit, b
        time.sleep(0.12)
    if not box:
        return None, 'no cell changed between the focused and unfocused shots'
    # The cell without a cursor: the dimmest focused shot, if the cursor blinked off in one; else the background.
    bare = min(shots, key=lambda s: lit_count(s, box))
    if lit_count(bare, box) >= best_lit:
        bare = pixel(unfocused, unfocused[0] - 40, box[1] + (box[3] - box[1]) // 2)
    background = bare
    focused_kind = judge(best, box, background)
    other.take_focus()
    time.sleep(0.5)
    again = grab(hwnd)
    return (box, focused_kind, judge(unfocused, box, background), judge(again, box, background)), ''


def palette(t, action, wait=1.0):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.45)
    t.send_text(action)
    time.sleep(0.35)
    t.press(VK_RETURN, wait=wait)


def main():
    if idle_seconds() < 60:
        raise SystemExit('The PC is in use: this test moves the focus for real, so it waits until it is idle.')
    profile = sys.argv[1] if len(sys.argv) > 1 else 'Command Prompt'
    with Live(tabs=[pane(profile), pane(profile)], keyboard=True, start_wait=8) as t:
        other = Other(t.hwnd)
        try:
            user32.SetForegroundWindow(t.hwnd)
            time.sleep(0.4)
            t.send_text('clear\r' if 'WSL' in profile or 'bash' in profile.lower() else 'cls\r')
            time.sleep(3.0)  # the prompt drawn again (bash takes a moment after clear)
            found, problem = cursor_states(t, t.hwnd, other, 200)
            t.check(bool(found), 'the cursor\'s cell is found in the panel', problem)
            if found:
                box, focused, unfocused, again = found
                print('       cursor at %s' % (box,), flush=True)
                t.check(focused == 'solid', 'the panel in front: a solid cursor', focused)
                t.check(unfocused == 'hollow', 'another window in front: an empty box', unfocused)
                t.check(again == 'hollow', 'and again after the focus came and went', again)
            t.shot('cursor-unfocused')

            # A detached window: the same.
            user32.SetForegroundWindow(t.hwnd)
            time.sleep(0.4)
            palette(t, 'Detach Active Tab into New Window', 1.5)
            detached = wait_until(lambda: windows_of(t.proc.pid, 'TermiNousDetachedWindowClass', True), 8.0)
            t.check(bool(detached), 'a detached window opens')
            if detached:
                found, problem = cursor_states(t, detached[0], other, 200)
                t.check(bool(found), 'the cursor\'s cell is found in it', problem)
                if found:
                    _, focused, unfocused, again = found
                    t.check(focused == 'solid', 'detached window in front: a solid cursor', focused)
                    t.check(unfocused == 'hollow', 'another window in front: an empty box', unfocused)
                    t.check(again == 'hollow', 'and again after the focus came and went', again)

            # A program that draws its own cursor, as Claude Code and Gemini CLI do: the real one hidden, and an
            # inverse space where typing goes. Termi-nous draws that as an empty box too when it hasn't the keyboard.
            # TN_CURSOR_AGENT=claude (or gemini) starts that agent instead of the stand-in; nothing is sent to it.
            real_agent = os.environ.get('TN_CURSOR_AGENT', '')
            if 'WSL' not in profile:
                user32.SetForegroundWindow(t.hwnd)
                time.sleep(0.4)
                if real_agent:
                    t.send_text(real_agent + '\r')
                    time.sleep(20.0)
                else:
                    with open(AGENT, 'w', encoding='utf-8') as f:
                        f.write(AGENT_SCRIPT)
                    t.send_text('python "%s"\r' % AGENT)
                    time.sleep(3.0)
                # An agent's input box is at the bottom: the whole height, clear of the test's window.
                found, problem = cursor_states(t, t.hwnd, other, 100000, 320)
                t.check(bool(found), 'a program\'s own cursor is found', problem)
                if found:
                    box, focused, unfocused, again = found
                    print('       its cursor at %s' % (box,), flush=True)
                    t.check(focused == 'solid', 'the panel in front: the program\'s cursor is solid', focused)
                    t.check(unfocused == 'hollow', 'another window in front: an empty box', unfocused)
                    t.check(again == 'hollow', 'and again after the focus came and went', again)
                t.shot('agent-cursor-unfocused')
        finally:
            other.close()
            if os.path.exists(AGENT):
                os.remove(AGENT)
    return 1 if t.failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
