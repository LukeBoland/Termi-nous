# Live test of folding command output, in the running program (see live_harness.py), in Command Prompt with shell
# integration. Screenshots of each step, to look at (in %TEMP%\tn-live, fold-*.png):
#
#   1. 60 lines of output folded (Ctrl+Shift+,), then a search for a line inside it: the fold opens at the match;
#   2. folded again, the view scrolled up a page, and a command printing a line a second below: the view stays;
#   3. Fold All over 12 commands, then the pane split (narrower, so the lines are wrapped again): still folded;
#   4. `shellIntegration` off (a second run): Ctrl+Shift+, says the shell doesn't mark its commands.
#
#   python tests\live_folding_test.py
import subprocess
import sys
import time

from live_harness import VK_CONTROL, VK_ESCAPE, VK_MENU, VK_PRIOR, VK_RETURN, VK_SHIFT, Live, pane

VK_OEM_COMMA, VK_F, VK_P, VK_W, VK_OEM_PLUS = 0xBC, 0x46, 0x50, 0x57, 0xBB
FOLD = (VK_OEM_COMMA, [VK_CONTROL, VK_SHIFT])


def palette(t, words):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.6)
    t.send_text(words)
    time.sleep(0.4)
    t.press(VK_RETURN, wait=0.8)


def top_half(shot):
    """The upper half of the pane below its header (whose timer runs while a command does), its left half (not the
    scroll bar, which shrinks as output comes)."""
    w, h, data = shot
    return b''.join(data[w * 4 * y:w * 4 * y + (w // 2) * 4] for y in range(40, h // 2))


def main():
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'shellIntegration': True}) as t:
        t.run('for /L %i in (1,1,60) do @echo line-%i', wait=2.0)
        t.press(*FOLD)
        t.shot('fold-1-folded')
        t.press(VK_F, [VK_CONTROL, VK_SHIFT], 0.6)
        t.send_text('line-37')
        time.sleep(0.5)
        t.press(VK_RETURN, wait=0.8)
        t.shot('fold-2-search-opened')
        t.press(VK_ESCAPE, wait=0.5)

        t.press(*FOLD)
        t.run('for /L %i in (1,1,200) do @echo filler-%i', wait=2.5)
        t.run('ping -n 9 127.0.0.1', wait=1.5)  # a line a second, below
        t.press(VK_PRIOR, [VK_SHIFT], 0.6)  # a page up while it runs
        t.shot('fold-3-scrolled-up')
        before = t.screenshot()
        time.sleep(4)
        t.shot('fold-4-scrolled-up-output-below')
        t.check(top_half(t.screenshot()) == top_half(before), 'scrolled up, the view stays while output comes below')
        time.sleep(4)
        t.press(VK_ESCAPE, wait=0.3)

        for i in range(12):
            # Long enough to be wrapped once the pane is split.
            t.run('echo cmd-%d-a-%s & echo cmd-%d-b & echo cmd-%d-c' % (i, 'x' * 190, i, i), wait=0.6)
        palette(t, 'Fold All Command')
        t.shot('fold-5-fold-all')
        t.press(VK_OEM_PLUS, [VK_MENU, VK_SHIFT], 2.5)  # split right: this pane narrower
        t.shot('fold-6-split')
        t.press(VK_W, [VK_CONTROL, VK_SHIFT], 1.0)  # the new pane closed
        t.shot('fold-7-unsplit')
        palette(t, 'Unfold All Command')
        t.shot('fold-8-unfold-all')
        failures = t.failures
    return failures


def without_integration():
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'shellIntegration': False}) as t:
        t.run('for /L %i in (1,1,20) do @echo line-%i', wait=1.5)
        t.press(*FOLD, wait=0.4)
        t.shot('fold-9-no-integration')
        return t.failures


if __name__ == '__main__':
    if sys.argv[1:] == ['--without']:
        raise SystemExit(1 if without_integration() else 0)
    failures = main()
    # Another process for the second run: Termi-nous started straight after one closed can't be kept from the front.
    failures += subprocess.call([sys.executable, __file__, '--without'])
    raise SystemExit(1 if failures else 0)
