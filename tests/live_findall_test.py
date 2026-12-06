# Live test of Find in All Sessions (Ctrl+Alt+Shift+F) in the running program (see live_harness.py): a PowerShell tab
# and a Command Prompt tab each print a word; finding the other tab's word lists it with its session, and choosing it
# goes to that tab. Which shell is in front is told by `echo %COMSPEC%`, which only Command Prompt expands.
#
#   python tests\live_findall_test.py
import os
import time

from live_harness import CTRL, DEFAULT_EXE, VK_CONTROL, VK_ESCAPE, VK_MENU, VK_RETURN, VK_SHIFT, VK_TAB, Live, pane

VK_F = 0x46
OUT = os.path.join(os.environ['TEMP'], 'tn-live')
os.makedirs(OUT, exist_ok=True)


def shell_in_front(t, name):
    path = os.path.join(OUT, name)
    if os.path.exists(path):
        os.remove(path)
    t.run('echo %%COMSPEC%% > "%s"' % path, wait=2.0)  # a space before >, which PowerShell needs
    if not os.path.exists(path):
        return None
    data = open(path, 'rb').read()
    text = data.decode('utf-16', 'replace') if b'\x00' in data else data.decode('utf-8', 'replace')
    return 'cmd' if 'cmd.exe' in text.lower() else 'powershell' if '%comspec%' in text.lower() else text


def find_all(t, word, name):
    t.press(VK_F, [VK_CONTROL, VK_MENU, VK_SHIFT], 0.8)
    t.send_text(word)
    time.sleep(1.0)
    t.shot(name)
    t.press(VK_RETURN, wait=1.0)
    t.shot(name + '-chosen')
    t.press(VK_ESCAPE, wait=0.6)


with Live(tabs=[pane('Windows PowerShell'), pane('Command Prompt')], exe=DEFAULT_EXE, start_wait=5) as t:
    t.check(shell_in_front(t, 'findall-0') == 'powershell', 'PowerShell is in front at first')
    t.run('echo zebra-ps-1', wait=1.0)
    t.press(VK_TAB, CTRL, 1.2)
    t.check(shell_in_front(t, 'findall-1') == 'cmd', 'Ctrl+Tab went to Command Prompt')
    t.run('echo zebra-cmd-2', wait=1.0)
    t.press(VK_TAB, CTRL, 1.2)
    t.check(shell_in_front(t, 'findall-2') == 'powershell', 'and back to PowerShell')

    find_all(t, 'zebra-cmd', 'findall-cmd')
    t.check(shell_in_front(t, 'findall-3') == 'cmd', "choosing the Command Prompt's line went to its tab")
    find_all(t, 'zebra-ps', 'findall-ps')
    t.check(shell_in_front(t, 'findall-4') == 'powershell', "choosing PowerShell's line went back to its tab")
    failures = t.failures
raise SystemExit(1 if failures else 0)
