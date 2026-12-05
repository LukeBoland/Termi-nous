# Live visual test: an AI agent's input box stays on screen in the running program through the text sizes and
# scrolling. Starts Termi-nous, runs the stand-in agent (fake_agent.ps1) in its first pane, and after each Ctrl +,
# Ctrl -, Ctrl 0 and scroll, takes a screenshot of the window and looks for the box: its magenta line between cyan
# borders, with the bottom border above the bottom of the window. Screenshots of failures are kept in %TEMP%.
#
# What it needs and does:
#   - No Termi-nous running (only one runs at a time; starting another would just show it). Close yours first, and
#     run this from another terminal.
#   - It uses the real keyboard, and checks before each key that Termi-nous is the window in front; if anything
#     else comes to the front (the user using the PC), it stops.
#   - settings.json is left as it is; workspace.json is put aside so that it starts with one tab, and put back.
#
#   pwsh -File tests\live_visual_test.ps1 [-Exe path\to\Termi-nous.exe] [-MaxZoom 12]
param(
    [string]$Exe = (Join-Path $PSScriptRoot '..\out\build\windows-x64-release\Termi-nous.exe'),
    [int]$MaxZoom = 12
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -Namespace TnLive -Name Win -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern System.IntPtr FindWindow(string cls, string title);
[DllImport("user32.dll")] public static extern System.IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(System.IntPtr h);
[DllImport("user32.dll")] public static extern bool GetClientRect(System.IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool ClientToScreen(System.IntPtr h, ref POINT p);
[DllImport("user32.dll")] public static extern bool PostMessage(System.IntPtr h, uint msg, System.IntPtr w, System.IntPtr l);
public struct RECT { public int Left, Top, Right, Bottom; }
public struct POINT { public int X, Y; }
'@
[void][TnLive.Win]::SetProcessDPIAware()  # screen coordinates in real pixels

$Exe = (Resolve-Path $Exe).Path
$agent = (Resolve-Path (Join-Path $PSScriptRoot 'fake_agent.ps1')).Path
if (Get-Process Termi-nous -ErrorAction SilentlyContinue) {
    throw 'Termi-nous is running. Close it first (only one runs at a time) and run this from another terminal.'
}

$dataDir = Join-Path $env:APPDATA 'Termi-nous'
$workspace = Join-Path $dataDir 'workspace.json'
$workspaceAside = Join-Path $env:TEMP 'tn-live-visual-workspace.json'
$failures = 0
$checks = 0
$hwnd = [IntPtr]::Zero
$proc = $null
$hadWorkspace = $true

function Assert-InFront {
    if ([TnLive.Win]::GetForegroundWindow() -ne $hwnd) {
        throw 'Another window came to the front (the PC is in use?): stopping before typing into it.'
    }
}

# Keys through SendKeys, with its special characters taken literally.
function Send-Text([string]$text) {
    Assert-InFront
    $escaped = ($text.ToCharArray() | ForEach-Object { if ('+^%~(){}[]'.Contains($_)) { "{$_}" } else { "$_" } }) -join ''
    [System.Windows.Forms.SendKeys]::SendWait($escaped)
}
function Send-Keys([string]$keys, [int]$waitMs = 600) {
    Assert-InFront
    [System.Windows.Forms.SendKeys]::SendWait($keys)
    Start-Sleep -Milliseconds $waitMs
}

# The window's client area as a bitmap (it must be in front and not covered).
function Get-Screenshot {
    $r = New-Object TnLive.Win+RECT
    [void][TnLive.Win]::GetClientRect($hwnd, [ref]$r)
    $p = New-Object TnLive.Win+POINT
    [void][TnLive.Win]::ClientToScreen($hwnd, [ref]$p)
    $bmp = New-Object System.Drawing.Bitmap ([Math]::Max(1, $r.Right)), ([Math]::Max(1, $r.Bottom))
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($p.X, $p.Y, 0, 0, $bmp.Size)
    $g.Dispose()
    return $bmp
}

# Rows of the bitmap where at least a quarter of the pixels (sampled) are near a colour. Tolerant, for opacity and
# backdrops that tint the window.
function Get-ColourRows([System.Drawing.Bitmap]$bmp, [int]$r, [int]$g, [int]$b) {
    $rect = New-Object System.Drawing.Rectangle 0, 0, $bmp.Width, $bmp.Height
    $data = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $bytes = New-Object byte[] ($data.Stride * $bmp.Height)
    [System.Runtime.InteropServices.Marshal]::Copy($data.Scan0, $bytes, 0, $bytes.Length)
    $bmp.UnlockBits($data)
    $rows = New-Object System.Collections.Generic.List[int]
    $samples = [Math]::Max(1, [int]($bmp.Width / 4))
    for ($y = 0; $y -lt $bmp.Height; $y++) {
        $hits = 0
        for ($x = 0; $x -lt $bmp.Width; $x += 4) {
            $i = $y * $data.Stride + $x * 4
            if ([Math]::Abs($bytes[$i + 2] - $r) -lt 70 -and [Math]::Abs($bytes[$i + 1] - $g) -lt 70 -and [Math]::Abs($bytes[$i] - $b) -lt 70) { $hits++ }
        }
        if ($hits * 4 -ge $samples) { $rows.Add($y) }
    }
    return , $rows
}

# The box is on screen: a magenta band (the line typed on), cyan just above it and just below it, all inside the
# window. Allowing for the pane's padding, the bottom border must end at least a pixel above the window's bottom.
function Test-BoxShown([string]$what) {
    $script:checks++
    Start-Sleep -Milliseconds 400  # the agent redraws after the resize reaches it
    $bmp = Get-Screenshot
    try {
        $magenta = Get-ColourRows $bmp 255 0 255
        $cyan = Get-ColourRows $bmp 0 255 255
        $problem = $null
        if ($magenta.Count -eq 0) {
            $problem = 'the line typed on (magenta) is not on screen'
        } else {
            $bandTop = $magenta[0]; $bandBottom = $magenta[$magenta.Count - 1]
            $above = @($cyan | Where-Object { $_ -lt $bandTop -and $_ -ge $bandTop - 3 * ($bandBottom - $bandTop + 1) })
            $below = @($cyan | Where-Object { $_ -gt $bandBottom -and $_ -le $bandBottom + 3 * ($bandBottom - $bandTop + 1) })
            if ($above.Count -eq 0) { $problem = 'the box''s top border (cyan) is not on screen' }
            elseif ($below.Count -eq 0) { $problem = 'the box''s bottom border (cyan) is not on screen' }
            elseif ($below[-1] -ge $bmp.Height - 1) { $problem = 'the box''s bottom border runs off the bottom of the window' }
        }
        if ($problem) {
            $script:failures++
            $file = Join-Path $env:TEMP ("tn-live-visual-fail-{0}.png" -f $script:checks)
            $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
            Write-Host "FAILED $what`: $problem (screenshot $file)"
        } else {
            Write-Host "ok     $what"
        }
    } finally {
        $bmp.Dispose()
    }
}

try {
    $hadWorkspace = Test-Path $workspace
    if ($hadWorkspace) { Move-Item $workspace $workspaceAside -Force }
    $proc = Start-Process $Exe -PassThru
    for ($i = 0; $i -lt 100 -and $hwnd -eq [IntPtr]::Zero; $i++) {
        Start-Sleep -Milliseconds 100
        $hwnd = [TnLive.Win]::FindWindow('TermiNousWindowClass', $null)
    }
    if ($hwnd -eq [IntPtr]::Zero) { throw 'Termi-nous''s window did not appear.' }
    [void][TnLive.Win]::SetForegroundWindow($hwnd)
    Start-Sleep -Seconds 3  # the panel slides in and the shell starts
    Assert-InFront

    Send-Text "powershell -NoProfile -ExecutionPolicy Bypass -File `"$agent`""
    Send-Keys '{ENTER}' 3000
    Test-BoxShown 'agent started'
    Send-Text 'hello'
    Test-BoxShown 'typed'

    for ($z = 1; $z -le $MaxZoom; $z++) { Send-Keys '^=' 300; Test-BoxShown "Ctrl + ($z)" }
    for ($z = $MaxZoom - 1; $z -ge -6; $z--) { Send-Keys '^-' 300; Test-BoxShown "Ctrl - (to $z)" }
    Send-Keys '^0'; Test-BoxShown 'Ctrl 0'

    # Several steps quickly, as Ctrl and a fast wheel make.
    Send-Keys '^=^=^=^=^=^=' 100; Test-BoxShown 'six Ctrl + at once'
    Send-Keys '^0'

    # Scrolled up a few pages, then typing: back at the bottom with the box.
    Send-Keys '+{PGUP}+{PGUP}+{PGUP}' 300
    Send-Keys '^=^=' 300
    Send-Text 'x'
    Test-BoxShown 'scrolled up, zoomed, then typed'
    Send-Keys '{BACKSPACE}^0'
    Test-BoxShown 'text size back to normal'

    Send-Keys '{ESC}' 500  # the agent quits
} finally {
    if ($hwnd -ne [IntPtr]::Zero) { [void][TnLive.Win]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }  # WM_CLOSE
    if ($proc) {
        if (-not $proc.WaitForExit(5000)) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue; $proc.WaitForExit(5000) | Out-Null }
    }
    if (Test-Path $workspaceAside) { Move-Item $workspaceAside $workspace -Force }
    elseif (-not $hadWorkspace -and (Test-Path $workspace)) { Remove-Item $workspace }  # the one this run made
}

Write-Host "$checks checks, $failures failed"
if ($failures -gt 0) { exit 1 }
