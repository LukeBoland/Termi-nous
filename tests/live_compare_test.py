# Live test of comparing two panes, in the running program (see live_harness.py):
#
#   - two Command Prompt tabs each print a file, the two files differing in one line;
#   - "Compare This Pane with Another..." in the command palette lists the other pane, and choosing it opens a tab
#     holding the diff (screenshot: the line taken out red, the one put in green, the rest dim, a hunk heading);
#   - the comparison tab is left out when the sessions are saved as a workspace (it has no program to start again).
#
# workspaces.json is put back as it was.
#
#   python tests\live_compare_test.py
import json
import os
import time

from live_harness import CTRL, SHIFT, VK_RETURN, Live, pane

VK_P, VK_TAB = 0x50, 0x09
OUT = os.path.join(os.environ['TEMP'], 'tn-live', 'compare')
os.makedirs(OUT, exist_ok=True)
BOOK = os.path.join(os.environ['APPDATA'], 'Termi-nous', 'workspaces.json')
lines = ['line %d' % i for i in range(1, 21)]
with open(os.path.join(OUT, 'one.txt'), 'w') as f:
    f.write('\n'.join(lines) + '\n')
lines[9] = 'line ten, changed'
with open(os.path.join(OUT, 'two.txt'), 'w') as f:
    f.write('\n'.join(lines) + '\n')


def palette(t, text):
    t.press(VK_P, CTRL + SHIFT, 0.8)
    t.send_text(text)
    time.sleep(0.6)
    t.press(VK_RETURN, wait=1.0)


with Live(tabs=[pane('Command Prompt', cwd=OUT), pane('Command Prompt', cwd=OUT)], start_wait=5, keep=[BOOK]) as t:
    t.run('type one.txt', wait=1.5)
    t.press(VK_TAB, CTRL, 1.0)  # the second tab
    t.run('type two.txt', wait=1.5)
    t.press(VK_P, CTRL + SHIFT, 0.8)
    t.send_text('Compare This Pane')
    time.sleep(0.5)
    t.press(VK_RETURN, wait=1.0)
    t.shot('compare-choose')
    t.press(VK_RETURN, wait=2.0)  # the only other pane
    t.shot('compare-diff')

    if os.path.exists(BOOK):
        os.remove(BOOK)
    palette(t, 'Save the Open Sessions')
    t.send_text('compare check')
    t.press(VK_RETURN, wait=1.2)
    try:
        saved = json.load(open(BOOK, encoding='utf-8'))['workspaces'][0]
    except (OSError, ValueError, KeyError, IndexError):
        saved = {}
    t.check(len(saved.get('tabs', [])) == 2, 'the comparison tab is left out of a saved workspace',
            str(len(saved.get('tabs', []))))
    t.check(saved.get('activeTab') == 1, 'the tab saved as active is the one before it', str(saved.get('activeTab')))
    palette(t, 'Delete Workspace: compare check')
    failures = t.failures
raise SystemExit(1 if failures else 0)
