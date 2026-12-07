# Live test of inline images (iTerm2's OSC 1337), in the running program (see live_harness.py), in Command Prompt with
# shell integration, each image's sequence in a file that `type` prints. Screenshots of each step, to look at (in
# %TEMP%\tn-live, img-*.png), and after each a check that Termi-nous still answers:
#
#   - PNG, JPEG, GIF and BMP pictures (coloured bands), and a photo (one of Windows' wallpapers);
#   - an image in a command's output folded away, and back when unfolded;
#   - a file that isn't an image;
#   - a PNG of 6000 x 4000 pixels (a small file, 96 MB once decoded);
#   - a sequence over the 32 MB an image may take (the start of a 96 MB BMP);
#   - the images scrolled into the scrollback and back to them; the pane narrowed by a split under them.
#
# The pictures are made by out\make_images.ps1-like code below, with Windows PowerShell's System.Drawing.
#
#   python tests\live_images_test.py
import base64
import glob
import os
import shutil
import subprocess
import time

from live_harness import VK_CONTROL, VK_MENU, VK_SHIFT, Live, pane

VK_OEM_COMMA, VK_HOME, VK_END, VK_OEM_PLUS, VK_W = 0xBC, 0x24, 0x23, 0xBB, 0x57
OUT = os.path.join(os.environ['TEMP'], 'tn-live', 'images')
FOLD = (VK_OEM_COMMA, [VK_CONTROL, VK_SHIFT])

MAKE = r'''
param([string]$Out)
Add-Type -AssemblyName System.Drawing
function New-Bands([int]$w, [int]$h) {
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $colours = @('Red', 'Orange', 'Yellow', 'LimeGreen', 'DodgerBlue', 'MediumPurple')
    for ($i = 0; $i -lt $colours.Count; $i++) {
        $brush = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromName($colours[$i]))
        $g.FillRectangle($brush, 0, [int]($i * $h / $colours.Count), $w, [int]($h / $colours.Count) + 1)
    }
    $g.Dispose()
    return $bmp
}
$small = New-Bands 240 120
$small.Save((Join-Path $Out 'bands.png'), [System.Drawing.Imaging.ImageFormat]::Png)
$small.Save((Join-Path $Out 'bands.jpg'), [System.Drawing.Imaging.ImageFormat]::Jpeg)
$small.Save((Join-Path $Out 'bands.gif'), [System.Drawing.Imaging.ImageFormat]::Gif)
$small.Save((Join-Path $Out 'bands.bmp'), [System.Drawing.Imaging.ImageFormat]::Bmp)
$big = New-Bands 6000 4000
$big.Save((Join-Path $Out 'big.bmp'), [System.Drawing.Imaging.ImageFormat]::Bmp)
$big.Save((Join-Path $Out 'big.png'), [System.Drawing.Imaging.ImageFormat]::Png)
'''


def sequence(name, data, width):
    """The file `type` prints: an OSC 1337 inline image of `data`, `width` cells wide."""
    path = os.path.join(OUT, name + '.txt')
    with open(path, 'wb') as f:
        f.write(b'\x1b]1337;File=name=' + base64.b64encode(name.encode()) + b';size=%d;width=%d;inline=1:' % (len(data), width))
        f.write(base64.b64encode(data))
        f.write(b'\x07\r\n')
    return path


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
script = os.path.join(OUT, 'make.ps1')
open(script, 'w').write(MAKE)
subprocess.run(['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', script, '-Out', OUT], check=True)
files = {}
for ext in ('png', 'jpg', 'gif', 'bmp'):
    files[ext] = sequence('bands-' + ext, open(os.path.join(OUT, 'bands.' + ext), 'rb').read(), 24)
photos = sorted(glob.glob(r'C:\Windows\Web\Wallpaper\*\*.jpg'))
if photos:
    files['photo'] = sequence('photo', open(photos[0], 'rb').read(), 40)
files['notimage'] = sequence('notimage', os.urandom(3000), 24)
files['bigpng'] = sequence('bigpng', open(os.path.join(OUT, 'big.png'), 'rb').read(), 40)
files['toolong'] = sequence('toolong', open(os.path.join(OUT, 'big.bmp'), 'rb').read(30 << 20), 40)  # 40 MB as base64

with Live(tabs=[pane('Command Prompt', OUT)], start_wait=5, settings={'shellIntegration': True}) as t:
    answered = [0]

    def still_answers(what, wait=1.5, patience=10.0):
        answered[0] += 1
        mark = os.path.join(OUT, 'alive-%d.txt' % answered[0])
        t.run('echo alive>"%s"' % mark, wait=wait)
        for _ in range(int(patience / 0.5)):
            if os.path.exists(mark):
                break
            time.sleep(0.5)
        t.check(os.path.exists(mark), 'Termi-nous still answers after ' + what)

    t.run('cls', wait=0.8)
    t.run('type "%s"' % files['png'], wait=1.5)
    t.shot('img-1-png')
    t.press(*FOLD)
    t.shot('img-2-png-folded')
    t.press(*FOLD)
    t.shot('img-3-png-unfolded')

    for ext in ('jpg', 'gif', 'bmp'):
        t.run('type "%s"' % files[ext], wait=1.5)
    t.shot('img-4-jpg-gif-bmp')
    still_answers('JPEG, GIF and BMP')
    if 'photo' in files:
        t.run('cls', wait=0.8)
        t.run('type "%s"' % files['photo'], wait=2.5)
        t.shot('img-5-photo')

    t.run('type "%s"' % files['notimage'], wait=1.5)
    t.shot('img-6-not-an-image')
    still_answers('a file that isn\'t an image')

    t.run('cls', wait=0.8)
    t.run('type "%s"' % files['bigpng'], wait=4.0)
    t.shot('img-7-big-png')
    still_answers('a 6000 x 4000 PNG', wait=3.0)

    t.run('type "%s"' % files['toolong'], wait=10.0)
    t.shot('img-8-too-long')
    # The pseudoconsole passes on about 1 MB a second of what `type` prints (Windows' own and the bundled one alike,
    # measured), so 40 MB takes most of a minute: the echo waits behind it. What counts is that it comes.
    still_answers('a 40 MB sequence, over the limit', wait=5.0, patience=90.0)

    t.run('cls', wait=0.8)
    t.run('type "%s" & type "%s"' % (files['png'], files['jpg']), wait=1.5)
    t.run('for /L %i in (1,1,150) do @echo scroll-%i', wait=2.0)
    t.press(VK_HOME, [VK_CONTROL, VK_SHIFT], 0.8)
    t.shot('img-9-scrolled-back')
    t.press(VK_END, [VK_CONTROL, VK_SHIFT], 0.5)
    t.run('cls', wait=0.8)
    t.run('type "%s" & type "%s"' % (files['png'], files['gif']), wait=1.5)
    t.press(VK_OEM_PLUS, [VK_MENU, VK_SHIFT], 2.5)  # split right: narrower
    t.shot('img-10-split')
    t.press(VK_W, [VK_CONTROL, VK_SHIFT], 1.0)
    t.shot('img-11-unsplit')
    still_answers('the split')
    failures = t.failures
raise SystemExit(1 if failures else 0)
