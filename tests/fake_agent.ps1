# A stand-in for an AI agent's command line, for live_visual_test.py: pages of conversation, and at the bottom an
# input box redrawn in place after each key and whenever the window's size changes, as Claude Code, Gemini CLI and
# Codex draw theirs. The box is drawn in solid colours the test looks for in a screenshot: the line typed on with a
# magenta background, between borders with a cyan one. Esc quits.
$ErrorActionPreference = 'Stop'

# Escape sequences are passed on to the terminal only with virtual terminal processing on.
Add-Type -Namespace TnFake -Name Console -MemberDefinition @'
[DllImport("kernel32.dll")] public static extern System.IntPtr GetStdHandle(int which);
[DllImport("kernel32.dll")] public static extern bool GetConsoleMode(System.IntPtr h, out uint mode);
[DllImport("kernel32.dll")] public static extern bool SetConsoleMode(System.IntPtr h, uint mode);
'@
$out = [TnFake.Console]::GetStdHandle(-11)
$mode = 0
[void][TnFake.Console]::GetConsoleMode($out, [ref]$mode)
[void][TnFake.Console]::SetConsoleMode($out, $mode -bor 0x0004)  # ENABLE_VIRTUAL_TERMINAL_PROCESSING

$esc = [char]27
$cyan = "$esc[48;2;0;255;255m$esc[38;2;0;0;0m"
$magenta = "$esc[48;2;255;0;255m$esc[38;2;0;0;0m"
$plain = "$esc[0m"

$w = [Console]::Out
$history = New-Object System.Collections.Generic.List[string]  # the conversation, for redrawing it
for ($i = 1; $i -le 200; $i++) { $history.Add("  conversation line $i"); $w.Write("  conversation line $i`r`n") }

$typed = ''
$lastSize = ''
$dirty = $true
while ($true) {
    $width = [Console]::WindowWidth
    $height = [Console]::WindowHeight
    $size = "$width x $height"
    $resized = $lastSize -ne '' -and $size -ne $lastSize
    if ($size -ne $lastSize) { $lastSize = $size; $dirty = $true }
    if ($dirty) {
        $dirty = $false
        $frame = ''
        if ($resized) {
            # As Claude Code does: the whole screen cleared and drawn again, the end of the conversation above the
            # box. Clearing only from the box down would leave the old box higher up, which the pseudoconsole then
            # re-wraps on the next resize into bars across the screen (it marks the box's full-width rows wrapped).
            $frame = "$esc[H$esc[2J"
            $above = [Math]::Max(0, $height - 4)
            $first = [Math]::Max(0, $history.Count - $above)
            for ($i = $first; $i -lt $history.Count; $i++) {
                $text = $history[$i]
                if ($text.Length -gt $width) { $text = $text.Substring(0, $width) }
                $frame += "$esc[$($i - $first + 1);1H" + $text
            }
        }
        # The box on the bottom rows: top border, the line typed on, bottom border, hints.
        $rows = [Math]::Min(4, $height)
        $top = $height - $rows + 1
        $shown = $typed
        $room = [Math]::Max(0, $width - 4)
        if ($shown.Length -gt $room) { $shown = $shown.Substring($shown.Length - $room) }
        $line = (' > ' + $shown).PadRight($width).Substring(0, $width)
        $frame += "$esc[$top;1H$esc[J"
        $lines = @()
        if ($rows -ge 2) { $lines += $cyan + (' ' * $width) + $plain }
        $inputIndex = $lines.Count
        $lines += $magenta + $line + $plain
        if ($rows -ge 3) { $lines += $cyan + (' ' * $width) + $plain }
        if ($rows -ge 4) { $lines += '  ? for shortcuts' }
        for ($i = 0; $i -lt $lines.Count; $i++) { $frame += "$esc[$($top + $i);1H" + $lines[$i] }
        $frame += "$esc[$($top + $inputIndex);$([Math]::Min($width, 4 + $shown.Length))H"
        $w.Write($frame)
        $w.Flush()
    }
    if ([Console]::KeyAvailable) {
        $k = [Console]::ReadKey($true)
        if ($k.Key -eq 'Escape') { break }
        if ($k.Key -eq 'Backspace') { if ($typed.Length) { $typed = $typed.Substring(0, $typed.Length - 1) } }
        elseif ($k.Key -eq 'Enter') {
            $w.Write("$esc[$($height - 3);1H$esc[J`r`n> $typed`r`n  an answer`r`n`r`n`r`n`r`n")
            $history.AddRange([string[]]@('', "> $typed", '  an answer'))
            $typed = ''
        }
        elseif ($k.KeyChar -ge ' ') { $typed += $k.KeyChar }
        $dirty = $true
    } else {
        Start-Sleep -Milliseconds 30
    }
}
$w.Write("$plain`r`n")
