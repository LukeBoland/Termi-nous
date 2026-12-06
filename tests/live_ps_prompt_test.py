# Live test of shell integration with a prompt of the profile's own, in Windows PowerShell and PowerShell 7, in the
# running program (see live_harness.py):
#
#   - a prompt like Oh My Posh's (two lines, in colour, set by the profile, and wrapped by Termi-nous's) still sees
#     whether the last command failed: `$?` is False after `cmd /c exit 3` and True after a command that worked;
#   - folding still works under that prompt, and after PSReadLine redraws the line (Esc) and clears the screen
#     (Ctrl+L).
#
# Oh My Posh isn't installed here. The prompt a profile sets is what the wrapper keeps in $global:__tnPrompt and
# calls, so the test sets that. Screenshots in %TEMP%\tn-live (psprompt-*.png).
#
#   python tests\live_ps_prompt_test.py
import os
import shutil
import time

from live_harness import VK_CONTROL, VK_ESCAPE, VK_SHIFT, VK_TAB, Live, pane

VK_L, VK_OEM_COMMA = 0x4C, 0xBC
OUT = os.path.join(os.environ['TEMP'], 'tn-live', 'psprompt')
SHELLS = [('Windows PowerShell', 'winps'), ('PowerShell 7 (Store)', 'pwsh')]

shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)

with Live(tabs=[pane(name) for name, _ in SHELLS], start_wait=8, settings={'shellIntegration': True}) as t:
    for i, (name, tag) in enumerate(SHELLS):
        if i:
            t.press(VK_TAB, [VK_CONTROL], 2.0)
        status = os.path.join(OUT, tag + '.txt')
        # Two lines in colour, as Oh My Posh draws, and what it sees of $? written down.
        t.run("$global:__tnPrompt = { \"$?\" | Out-File -Append -Encoding ascii '%s'; "
              "\"$([char]27)[36m%s$([char]27)[0m on $([char]27)[33mmain$([char]27)[0m`n> \" }" % (status, tag), wait=1.5)
        t.run('cmd /c exit 3', wait=1.5)
        t.run('Write-Output fine', wait=1.5)
        seen = open(status).read().split() if os.path.exists(status) else []
        t.check(seen[-2:] == ['False', 'True'], '%s: the profile\'s prompt sees $? False after a failure, True after' % name,
                str(seen))

        t.run('1..30 | ForEach-Object { "row-$_" }', wait=1.5)
        t.press(VK_OEM_COMMA, [VK_CONTROL, VK_SHIFT], 0.6)
        t.shot('psprompt-%s-1-folded' % tag)

        t.send_text('Get-Date -Format yyyy')
        t.press(VK_ESCAPE, wait=0.5)  # PSReadLine clears the line and draws it again
        t.press(VK_L, [VK_CONTROL], 1.0)  # and the screen
        t.run('1..20 | ForEach-Object { "after-$_" }', wait=1.5)
        t.press(VK_OEM_COMMA, [VK_CONTROL, VK_SHIFT], 0.6)
        t.shot('psprompt-%s-2-after-redraw' % tag)
    failures = t.failures
raise SystemExit(1 if failures else 0)
