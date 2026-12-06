# Live test of saving sessions as text with secrets removed, in the running program (see live_harness.py):
#
#   - a Command Prompt prints a GitHub token, a --password option, a PASSWORD= setting, a password in a URL and a
#     private key block; a second tab prints another token;
#   - "Save This Session as Text, Secrets Removed..." saves through Windows' save box: the secrets are [REDACTED], the
#     rest (the commands, other output) as it was;
#   - "Save All Sessions as Text, Secrets Removed..." saves both, each under a heading, neither's secrets in it;
#   - the name each save box offers: <tab name>_<section>_<YYYY-MM-DD>_<HH-MM-SS>.txt ("All sessions" for all), at the
#     moment the command was chosen.
#
# Typed with the real keyboard, Termi-nous in front (Windows brings a file box to the front only for the program in
# front), checking before each key that it still is. Doesn't start if the PC is being used.
#
#   python tests\live_redact_test.py
import ctypes
import datetime
import os
import re
import time
from ctypes import wintypes

from live_harness import CTRL, SHIFT, VK_RETURN, Live, file_box_name, fill_file_box, pane, user32

VK_P, VK_TAB = 0x50, 0x09
WM_HOTKEY, WM_SETTEXT, WM_COMMAND = 0x0312, 0x000C, 0x0111
OUT = os.path.join(os.environ['TEMP'], 'tn-live', 'redact')
os.makedirs(OUT, exist_ok=True)
ONE = os.path.join(OUT, 'one session.txt')
ALL = os.path.join(OUT, 'all sessions.txt')
KEY_FILE = os.path.join(OUT, 'key.txt')
with open(KEY_FILE, 'w') as f:
    f.write('-----BEGIN OPENSSH PRIVATE KEY-----\nb3BlbnNzaC1rZXktdjEAAAAABG5vbmU\n-----END OPENSSH PRIVATE KEY-----\n')

user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.FindWindowExW.restype = wintypes.HWND
user32.FindWindowExW.argtypes = [wintypes.HWND, wintypes.HWND, wintypes.LPCWSTR, wintypes.LPCWSTR]
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = wintypes.LPARAM


class LASTINPUTINFO(ctypes.Structure):
    _fields_ = [('cbSize', ctypes.c_uint), ('dwTime', ctypes.c_uint)]


def assert_idle():
    info = LASTINPUTINFO(ctypes.sizeof(LASTINPUTINFO), 0)
    user32.GetLastInputInfo(ctypes.byref(info))
    idle = (ctypes.windll.kernel32.GetTickCount() - info.dwTime) / 1000
    if idle < 2.0:
        raise SystemExit('The PC is being used (real input %.1f s ago): stopping.' % idle)


def wait_until(condition, seconds=8.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return condition()


def palette(t, text):
    t.press(VK_P, CTRL + SHIFT, 0.8)
    t.send_text(text)
    time.sleep(0.6)
    t.press(VK_RETURN, wait=1.0)




NAME = re.compile(r'^(?P<tab>.+?)(_(?P<section>[^_]+))?_(?P<date>\d{4}-\d\d-\d\d)_(?P<time>\d\d-\d\d-\d\d)\.txt$')


def check_offered(t, offered, chosen_at, what, all_sessions=False):
    """The offered name: its form, and its date and time those of the moment saving was chosen (to a few seconds)."""
    m = NAME.match(offered or '')
    ok = bool(m)
    if m:
        stamp = datetime.datetime.strptime(m.group('date') + ' ' + m.group('time'), '%Y-%m-%d %H-%M-%S')
        ok = abs((stamp - chosen_at).total_seconds()) <= 5
        ok = ok and (m.group('tab') == 'All sessions' and not m.group('section') if all_sessions
                     else bool(m.group('section')) and ':' not in offered and '\\' not in offered)
    t.check(ok, '%s: %s' % (what, offered), repr(offered))


def read(path):
    try:
        return open(path, encoding='utf-8').read()
    except OSError:
        return ''


SECRETS = ['ghp_0123456789abcdefghijABCDEFGHIJ0123', 'hunter2', 's3cr3t', 'b3BlbnNzaC1rZXkt', 'pa55word',
           'glpat-abcdefghij0123456789']
for path in (ONE, ALL):
    if os.path.exists(path):
        os.remove(path)

assert_idle()
with Live(tabs=[pane('Command Prompt', cwd=OUT), pane('Command Prompt', cwd=OUT)], start_wait=5,
          keyboard=True) as t:
    t.run('echo ghp_0123456789abcdefghijABCDEFGHIJ0123')
    t.run('echo mysql -u root --password=hunter2 shop')
    t.run('echo DB_PASSWORD=s3cr3t!')
    t.run('echo git clone https://me:pa55word@example.com/r.git')
    t.run('type key.txt')
    t.run('echo Done, nothing secret here')
    t.shot('redact-session')

    chosen_at = datetime.datetime.now()
    palette(t, 'Save This Session as Text, Secrets')
    check_offered(t, file_box_name('Save as Text, Secrets Removed'), chosen_at, 'the name offered')
    t.check(fill_file_box('Save as Text, Secrets Removed', ONE, check_idle=False), 'the save box took the name')
    time.sleep(1.0)
    one = read(ONE)
    t.check(one != '', 'the file was written', ONE)
    left = [s for s in SECRETS if s in one]
    t.check(not left, 'no secret is in it', repr(left))
    t.check(one.count('[REDACTED') == 9, 'each one replaced: 4 echoed (in the command and its output) and the key',
            str(one.count('[REDACTED')))
    t.check('--password=[REDACTED] shop' in one and '[REDACTED PRIVATE KEY]' in one and
            'https://me:[REDACTED]@example.com' in one, 'in place, the rest of the line kept')
    t.check('echo Done, nothing secret here' in one and 'type key.txt' in one, 'what isn\'t a secret is as it was')

    t.press(VK_TAB, CTRL, 1.0)  # the second tab
    t.run('echo glpat-abcdefghij0123456789')
    chosen_at = datetime.datetime.now()
    palette(t, 'Save All Sessions as Text, Secrets')
    check_offered(t, file_box_name('Save as Text, Secrets Removed'), chosen_at, 'the name offered for all',
                  all_sessions=True)
    t.check(fill_file_box('Save as Text, Secrets Removed', ALL, check_idle=False), 'the save box took the name (all sessions)')
    time.sleep(1.0)
    both = read(ALL)
    left = [s for s in SECRETS if s in both]
    t.check(both.count('=== Tab ') == 2 and not left, 'both sessions saved, each under a heading, no secret in either',
            'headings %d, left %r' % (both.count('=== Tab '), left))
    failures = t.failures
raise SystemExit(1 if failures else 0)
