# Live visual test: an AI agent's input box stays on screen in the running program through the text sizes and
# scrolling. Starts Termi-nous on one monitor (see live_harness.py for how it is driven and what it puts back), runs
# the stand-in agent (fake_agent.ps1) in its first pane, and after each Ctrl +, Ctrl -, Ctrl 0 and scroll, takes a
# screenshot of the window and looks for the box: its magenta line between cyan borders, with the bottom border above
# the bottom of the window, and nothing of earlier boxes above it. Screenshots of failures are kept in %TEMP%\tn-live.
#
#   python tests\live_visual_test.py [--exe path\to\Termi-nous.exe] [--max-zoom 12] [--monitor \\.\DISPLAY1] [--keyboard]
import argparse
import os
import sys
import time

from live_harness import (CTRL, DEFAULT_EXE, HERE, SHIFT, VK_0, VK_BACK, VK_ESCAPE, VK_OEM_MINUS, VK_OEM_PLUS, VK_PRIOR,
                          VK_RETURN, Live, colour_rows, save_png)

parser = argparse.ArgumentParser()
parser.add_argument('--exe', default=DEFAULT_EXE)
parser.add_argument('--max-zoom', type=int, default=12)
parser.add_argument('--monitor', default=r'\\.\DISPLAY1')
parser.add_argument('--keyboard', action='store_true')
args = parser.parse_args()
agent = os.path.join(HERE, 'fake_agent.ps1')


def box_shown(t, what):
    """The box is on screen: a magenta band (the line typed on), cyan just above and just below it, all inside the
    window, the bottom border ending at least a pixel above the window's bottom. Returns the band's height."""
    time.sleep(0.4)  # the agent redraws after the resize reaches it
    w, h, data = t.screenshot()
    magenta = colour_rows(w, h, data, 255, 0, 255)
    cyan = colour_rows(w, h, data, 0, 255, 255)
    problem = None
    band = 0
    if not magenta:
        problem = 'the line typed on (magenta) is not on screen'
    else:
        # The bottom-most band: the box last drawn.
        bottom = magenta[-1]
        top = bottom
        while top - 1 in magenta:
            top -= 1
        band = bottom - top + 1
        above = [y for y in cyan if top - 3 * band <= y < top]
        below = [y for y in cyan if bottom < y <= bottom + 3 * band]
        if not above:
            problem = "the box's top border (cyan) is not on screen"
        elif not below:
            problem = "the box's bottom border (cyan) is not on screen"
        elif below[-1] >= h - 1:
            problem = "the box's bottom border runs off the bottom of the window"
        elif magenta[0] < top or (cyan and cyan[0] < above[0]):
            # Copies of earlier boxes above it, which Windows' own pseudoconsole re-wraps into bars across the screen.
            problem = 'pieces of earlier boxes are left above the box'
    if problem:
        folder = os.path.join(os.environ['TEMP'], 'tn-live')
        os.makedirs(folder, exist_ok=True)
        path = os.path.join(folder, 'visual-fail-%d.png' % (t.checks + 1))
        save_png(path, w, h, data)
        problem += ' (screenshot %s)' % path
    t.check(not problem, '%s (line %d px high)' % (what, band) if not problem else what, problem or '')
    return band if not problem else None


def size_changed(t, what, height, previous, bigger):
    """The box's line (a row of text) taller after each Ctrl +, shorter after each Ctrl -. Otherwise the keys didn't
    work as Ctrl ones (and were typed into the agent instead)."""
    if height is None or previous is None:
        return
    t.check(height > previous if bigger else height < previous, what + ': the text size changed',
            'line %d px high, %d before' % (height, previous))


with Live(exe=args.exe, monitor=args.monitor, keyboard=args.keyboard) as t:
    t.run('powershell -NoProfile -ExecutionPolicy Bypass -File "%s"' % agent, wait=3)
    box_shown(t, 'agent started')
    t.send_text('hello')

    normal = previous = box_shown(t, 'typed')
    for z in range(1, args.max_zoom + 1):
        t.press(VK_OEM_PLUS, CTRL, 0.3)
        height = box_shown(t, 'Ctrl + (%d)' % z)
        size_changed(t, 'Ctrl + (%d)' % z, height, previous, True)
        previous = height
    for z in range(args.max_zoom - 1, -7, -1):
        t.press(VK_OEM_MINUS, CTRL, 0.3)
        height = box_shown(t, 'Ctrl - (to %d)' % z)
        size_changed(t, 'Ctrl - (to %d)' % z, height, previous, False)
        previous = height
    t.press(VK_0, CTRL)
    height = box_shown(t, 'Ctrl 0')
    if height is not None and normal is not None:
        t.check(height == normal, 'Ctrl 0: back to the first size', 'line %d px high, not %d' % (height, normal))

    t.press_many(VK_OEM_PLUS, CTRL, 6)
    box_shown(t, 'six Ctrl + at once')
    t.press(VK_0, CTRL)

    # Scrolled up a few pages, then typing: back at the bottom with the box.
    t.press_many(VK_PRIOR, SHIFT, 3)
    t.press(VK_OEM_PLUS, CTRL, 0.1)
    t.press(VK_OEM_PLUS, CTRL, 0.3)
    t.send_text('x')
    box_shown(t, 'scrolled up, zoomed, then typed')
    t.press(VK_BACK, wait=0.1)
    t.press(VK_0, CTRL)
    box_shown(t, 'text size back to normal')

    t.press(VK_ESCAPE, wait=0.5)  # the agent quits

sys.exit(1 if t.failures else 0)
