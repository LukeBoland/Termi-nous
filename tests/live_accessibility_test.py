# Live test of Windows UI Automation (screen reader support) against the running Termi-nous window (see live_harness.py):
#   - Queries the live Termi-nous HWND through .NET's System.Windows.Automation (UIAutomationClient), the same Windows
#     UI Automation stack used by Narrator and NVDA
#   - Verifies ControlType == Document, LocalizedControlType == "terminal", AutomationId == "TermiNousTerminal",
#     IsKeyboardFocusable == True, and accessible Name reflects the active session
#   - Prints a unique token in Command Prompt and verifies TextPattern DocumentRange and GetVisibleRanges return it
#
#   python tests\live_accessibility_test.py
import json
import subprocess

from live_harness import Live, pane

PS_PROBE = r"""
$Hwnd = %d
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
$el = [System.Windows.Automation.AutomationElement]::FromHandle([IntPtr]$Hwnd)
$tp = $null
$hasText = $el.TryGetCurrentPattern([System.Windows.Automation.TextPattern]::Pattern, [ref]$tp)
$docText = ''
$visText = ''
if ($hasText -and $tp -ne $null) {
    $docText = $tp.DocumentRange.GetText(-1)
    $vis = $tp.GetVisibleRanges()
    if ($vis.Length -gt 0) {
        $visText = $vis[0].GetText(-1)
    }
}
[PSCustomObject]@{
    name = $el.Current.Name
    controlType = $el.Current.ControlType.ProgrammaticName
    localizedControlType = $el.Current.LocalizedControlType
    automationId = $el.Current.AutomationId
    keyboardFocusable = [bool]$el.Current.IsKeyboardFocusable
    hasTextPattern = [bool]$hasText
    docText = $docText
    visText = $visText
} | ConvertTo-Json -Depth 3
"""


def query_uia(hwnd):
    proc = subprocess.run(
        ['powershell.exe', '-NoProfile', '-Command', PS_PROBE % int(hwnd)],
        capture_output=True,
        text=True,
        timeout=20,
    )
    if proc.returncode != 0:
        raise RuntimeError('PowerShell UIA probe failed: ' + proc.stderr)
    return json.loads(proc.stdout)


def main():
    token = 'uia_screen_reader_token_77'
    with Live(tabs=[pane('Command Prompt')], start_wait=5) as t:
        t.run('echo ' + token, wait=1.5)
        info = query_uia(t.hwnd)
        t.check(info.get('controlType') == 'ControlType.Document',
                'UIA ControlType is Document', repr(info.get('controlType')))
        t.check(info.get('localizedControlType') == 'terminal',
                'UIA LocalizedControlType is terminal', repr(info.get('localizedControlType')))
        t.check(info.get('automationId') == 'TermiNousTerminal',
                'UIA AutomationId is TermiNousTerminal', repr(info.get('automationId')))
        t.check(info.get('keyboardFocusable') is True,
                'UIA IsKeyboardFocusable is True', repr(info.get('keyboardFocusable')))
        name = info.get('name', '')
        t.check(name.startswith('Termi-nous') and 'Command Prompt' in name,
                'UIA Name describes the active session', repr(name))
        t.check(info.get('hasTextPattern') is True,
                'UIA TextPattern (ITextProvider) is available')
        t.check(token in info.get('docText', ''),
                'UIA DocumentRange exposes live terminal text', repr(info.get('docText', '')[:200]))
        t.check(token in info.get('visText', ''),
                'UIA GetVisibleRanges exposes visible viewport text', repr(info.get('visText', '')[:200]))
    return 1 if t.failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
