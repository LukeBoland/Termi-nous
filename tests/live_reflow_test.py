# Live test of reflow and the bundled ConPTY in the running program, in a WSL tab: long lines and a long half-typed
# command through bigger and smaller text, `less` on the alternate screen through a resize, and a progress bar drawn
# the way apt draws it (fake_apt_progress.sh). Takes a screenshot after each step, into %TEMP%\tn-live\reflow-*.png,
# to be looked at: the terminal's text can't be read back from outside. See live_harness.py for how it is driven.
#
#   python tests\live_reflow_test.py [--exe path\to\Termi-nous.exe] [--profile "Ubuntu (WSL)"] [--monitor \\.\DISPLAY1]
import argparse
import os
import sys
import time

from live_harness import CTRL, DEFAULT_EXE, HERE, VK_0, VK_OEM_MINUS, VK_OEM_PLUS, Live, pane

parser = argparse.ArgumentParser()
parser.add_argument('--exe', default=DEFAULT_EXE)
parser.add_argument('--profile', default='Ubuntu (WSL)')
parser.add_argument('--monitor', default=r'\\.\DISPLAY1')
args = parser.parse_args()

# The script's path as WSL sees it.
script = os.path.join(HERE, 'fake_apt_progress.sh').replace('\\', '/')
script = '/mnt/' + script[0].lower() + script[2:]


def zoom(t, steps):
    key = VK_OEM_PLUS if steps > 0 else VK_OEM_MINUS
    for _ in range(abs(steps)):
        t.press(key, CTRL, 0.25)
    time.sleep(1.0)  # the shell or program redraws after the resize reaches it


with Live(tabs=[pane(args.profile)], exe=args.exe, monitor=args.monitor, start_wait=6) as t:
    # Long lines of output, then a long command typed but not run.
    t.run('clear; printf "A%.0s" $(seq 1 300); echo; printf "B%.0s" $(seq 1 150); echo " end of B"; seq 1 3')
    t.send_text('echo ' + 'C' * 170 + ' typed-end')
    time.sleep(0.5)
    t.shot('reflow-01-normal')
    zoom(t, 8)
    t.shot('reflow-02-bigger-8')
    zoom(t, -12)
    t.shot('reflow-03-smaller-4')
    t.press(VK_0, CTRL, 1.0)
    t.shot('reflow-04-normal-again')

    # The typed command still all there: run it, and its output is the whole line.
    t.press(0x0D, wait=1.0)
    t.shot('reflow-05-typed-command-run')

    # The alternate screen: less, resized while it shows, then quit.
    t.run('less /etc/services', wait=1.5)
    zoom(t, 4)
    t.shot('reflow-06-less-bigger')
    t.send_text('q')
    time.sleep(1.0)
    t.shot('reflow-07-after-less')
    t.press(VK_0, CTRL, 1.0)

    # apt's progress bar through the text sizes.
    t.run('clear; bash "%s"' % script, wait=2.5)
    t.shot('reflow-08-apt-normal')
    zoom(t, 6)
    t.shot('reflow-09-apt-bigger-6')
    zoom(t, -10)
    t.shot('reflow-10-apt-smaller-4')
    t.press(VK_0, CTRL, 1.5)
    t.shot('reflow-11-apt-normal-again')
    t.press(ord('C'), CTRL, 1.0)  # Ctrl+C ends it
    t.shot('reflow-12-apt-ended')

sys.exit(1 if t.failures else 0)
