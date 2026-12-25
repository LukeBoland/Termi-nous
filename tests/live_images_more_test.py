# Live test of the rest of inline images, in the running program (see live_harness.py), in Command Prompt, each one a
# file that `type` prints and each checked by its colours on the screen:
#
#   - an animated GIF shows its first frame, and stays on it;
#   - Sixel with HLS colours;
#   - Kitty graphics: raw RGBA with clear pixels; deleting by id (d=i) and with another key (d=c, which deletes all on
#     the screen); an image shown again by its id, and one pushed out by the 256 kept since, whatever their ids;
#   - an image on the alternate screen, gone on leaving it, with the one before it back;
#   - an image pushed out of the scrollback altogether;
#   - with --long: a Kitty image sent in pieces, over the 64 MB limit (over a minute, as the pseudoconsole passes on
#     about 1 MB a second).
#
#   python tests\live_images_more_test.py [--long]
import base64
import os
import shutil
import struct
import sys
import time

from live_harness import VK_CONTROL, VK_SHIFT, Live, pane

VK_HOME, VK_END = 0x24, 0x23
OUT = os.path.join(os.environ['TEMP'], 'tn-live', 'images-more')
RED, GREEN, BLUE, MAGENTA, CYAN = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 0, 255), (0, 255, 255)


def gif(size, colours):
    """An animated GIF, one plain frame of each colour, a fifth of a second each."""
    out = b'GIF89a' + struct.pack('<HHBBB', size, size, 0xF7, 0, 0)
    table = b''.join(bytes(c) for c in colours)
    out += table + bytes(768 - len(table)) + b'\x21\xFF\x0BNETSCAPE2.0\x03\x01\x00\x00\x00'
    for index in range(len(colours)):
        out += b'\x21\xF9\x04\x04' + struct.pack('<H', 20) + b'\x00\x00'
        out += b'\x2C' + struct.pack('<HHHHB', 0, 0, size, size, 0) + b'\x08'
        # LZW with a clear code before the codes grow past 9 bits: each pixel as it is.
        codes = []
        for p in range(size * size):
            if p % 250 == 0:
                codes.append(256)
            codes.append(index)
        codes.append(257)
        bits = sum(code << (9 * i) for i, code in enumerate(codes))
        data = bits.to_bytes((9 * len(codes) + 7) // 8, 'little')
        for i in range(0, len(data), 255):
            out += bytes([len(data[i:i + 255])]) + data[i:i + 255]
        out += b'\x00'
    return out + b'\x3B'


def kitty(control, payload=b''):
    return b'\x1b_G' + control.encode() + b';' + base64.b64encode(payload) + b'\x1b\\'


def rgba(control, colour, w=8, h=8):
    return kitty('f=32,s=%d,v=%d,q=2,%s' % (w, h, control), bytes(colour + (255,)) * (w * h))


def write(name, data):
    path = os.path.join(OUT, name)
    with open(path, 'wb') as f:
        f.write(data + b'\r\n')
    return path


def make():
    picture = gif(64, [RED, BLUE])
    files = {
        'gif': b'\x1b]1337;File=size=%d;width=12;inline=1:' % len(picture) + base64.b64encode(picture) + b'\x07',
        # Sixel's hues start at blue: 120 is red and 240 is green.
        'hls': b'\x1bPq#1;1;120;50;100#2;1;240;50;100' + b'-'.join([b'#1!100~#2!100~'] * 12) + b'\x1b\\',
        # Left half magenta, right half clear.
        'clear': kitty('a=T,f=32,s=80,v=80,q=2', (bytes(MAGENTA + (255,)) * 40 + bytes(CYAN + (0,)) * 40) * 80),
        'two': rgba('a=T,i=1,c=10,r=4', RED) + b'\r\n' + rgba('a=T,i=2,c=10,r=4', GREEN),
        'delete-1': kitty('a=d,d=i,i=1,q=2'),
        'delete-c': kitty('a=d,d=c,q=2'),
        'again': kitty('a=p,i=2,c=10,r=4,q=2'),
        'up': b''.join(rgba('a=t,i=%d' % i, RED if i == 1 else CYAN) for i in range(1, 258)) +
              kitty('a=p,i=1,c=10,r=4,q=2') + b'\r\n' + kitty('a=p,i=257,c=10,r=4,q=2'),
        'down': b''.join(rgba('a=t,i=%d' % i, MAGENTA) for i in range(9000, 8743, -1)) +
                rgba('a=t,i=500', GREEN) + kitty('a=p,i=500,c=10,r=4,q=2'),
        'green': rgba('a=T,c=10,r=4', GREEN),
        'alt': b'\x1b[?1049h\x1b[H' + rgba('a=T,c=10,r=4', RED),
        'leave': b'\x1b[?1049l',
    }
    return {name: write(name + '.txt', data) for name, data in files.items()}


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    files = make()
    try:
        with Live(tabs=[pane('Command Prompt', OUT)], start_wait=5,
                  settings={'scrollback': 200, 'theme': 'dark', 'triggers': []}) as t:

            def seen(colour):
                """How many of the window's pixels (one in 9) are of a colour."""
                w, h, data = t.screenshot()
                n = 0
                for y in range(0, h, 3):
                    row = data[y * w * 4:(y + 1) * w * 4]
                    b, g, r = row[0::12], row[1::12], row[2::12]
                    n += sum(abs(x - colour[0]) < 40 and abs(y_ - colour[1]) < 40 and abs(z - colour[2]) < 40
                             for x, y_, z in zip(r, g, b))
                return n

            def show(name, cls=True, wait=1.5):
                if cls:
                    t.run('cls', wait=0.6)
                t.run('type "%s"' % files[name], wait=wait)

            def colours():
                return {n: seen(c) for n, c in (('red', RED), ('green', GREEN), ('blue', BLUE), ('magenta', MAGENTA),
                                                ('cyan', CYAN))}

            t.run('cls', wait=0.6)
            none = colours()
            t.check(max(none.values()) < 60, 'none of the colours looked for shows beforehand', repr(none))

            show('gif')
            first = colours()
            time.sleep(1.0)
            later = colours()
            t.check(first['red'] > 300 and later['red'] > 300 and not first['blue'] and not later['blue'],
                    'an animated GIF shows its first frame and stays on it', '%r then %r' % (first, later))

            show('hls')
            got = colours()
            t.check(got['red'] > 300 and got['green'] > 300, 'Sixel with HLS colours: red and green', repr(got))
            t.shot('images-more-hls')

            show('clear')
            got = colours()
            t.check(got['magenta'] > 200 and not got['cyan'], 'Kitty raw RGBA: its clear pixels are not drawn', repr(got))
            t.shot('images-more-clear')

            show('two')
            got = colours()
            t.check(got['red'] > 200 and got['green'] > 200, 'Kitty: two images shown', repr(got))
            show('delete-1', cls=False)
            got = colours()
            t.check(not got['red'] and got['green'] > 200, 'd=i deletes the one with that id', repr(got))
            show('delete-c', cls=False)
            got = colours()
            t.check(not got['red'] and not got['green'], 'd=c deletes all on the screen', repr(got))
            show('again')
            t.check(seen(GREEN) > 200, 'and the image is shown again by its id')

            show('up', wait=3.0)
            got = colours()
            t.check(not got['red'] and got['cyan'] > 200, '257 images: the first is let go, the last can be shown', repr(got))
            show('down', wait=3.0)
            got = colours()
            t.check(got['green'] > 200, 'an image just sent can be shown when 256 with higher ids are kept', repr(got))
            t.shot('images-more-kept')

            show('green')
            show('alt', cls=False)
            got = colours()
            t.check(got['red'] > 200 and not got['green'], 'on the alternate screen: its own image only', repr(got))
            show('leave', cls=False)
            got = colours()
            t.check(not got['red'] and got['green'] > 200, 'leaving it: that image gone, the one before back', repr(got))

            t.run('for /L %i in (1,1,60) do @echo line-%i', wait=2.0)
            t.press(VK_HOME, [VK_CONTROL, VK_SHIFT], 0.8)
            t.check(seen(GREEN) > 200, 'an image in the scrollback is there scrolled back')
            t.press(VK_END, [VK_CONTROL, VK_SHIFT], 0.4)
            t.run('for /L %i in (1,1,400) do @echo line-%i', wait=3.0)
            t.press(VK_HOME, [VK_CONTROL, VK_SHIFT], 0.8)
            t.check(not seen(GREEN), 'and gone once pushed out of the scrollback')
            t.shot('images-more-pushed-out')
            t.press(VK_END, [VK_CONTROL, VK_SHIFT], 0.4)

            if '--long' in sys.argv:
                piece = base64.b64encode(bytes(3 << 20))
                with open(os.path.join(OUT, 'huge.txt'), 'wb') as f:
                    f.write(b'\x1b_Ga=T,f=32,s=4096,v=4096,q=2,m=1;' + piece + b'\x1b\\')
                    for _ in range(17):
                        f.write(b'\x1b_Gm=1;' + piece + b'\x1b\\')
                    f.write(b'\x1b_Gm=0;\x1b\\\r\n')
                t.run('type huge.txt', wait=5.0)

            mark = os.path.join(OUT, 'alive.txt')
            t.run('echo alive>"%s"' % mark)
            deadline = time.time() + (180 if '--long' in sys.argv else 10)
            while not os.path.exists(mark) and time.time() < deadline:
                time.sleep(0.5)
            t.check(os.path.exists(mark), 'Termi-nous still answers')
        return t.failures
    finally:
        shutil.rmtree(OUT, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
