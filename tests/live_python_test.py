# Live test of the Python plugin (see live_harness.py), with the Pythons installed on this PC:
#   - the Python page in Settings lists each version found in Windows, with its command line; a conda environment
#     whose conda was removed, and a Python folder with no python.exe left in it, aren't listed;
#   - each one, opened from the Python tab (its profile, plugin:python:<id>), starts Python's interactive prompt, which
#     writes its version, its program and CONDA_PREFIX to a file: the version is the one listed, a conda environment
#     has its folders on the PATH (ssl, which needs Library\bin, imports), Ctrl+C gives a KeyboardInterrupt and the
#     prompt carries on;
#   - Look for Python in WSL (command palette) finds the Pythons in each WSL distribution, keeps them in settings.json
#     (put back afterwards), and one of them started from the tab says its version. The distributions this test started
#     are stopped again.
# Keys are posted to the panel on DISPLAY1; the real mouse and keyboard aren't used.
#
#   python tests\live_python_test.py
import json
import re
import os
import subprocess
import sys
import time

from live_dialogs import close_dialog, listview_rows, open_settings, show_page, visible_child, wait_until
from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane

VK_C, VK_P = 0x43, 0x50
ID_PLUG_LIST = 222
FOLDER = os.path.join(os.environ['TEMP'], 'tn-live')
SETTINGS = os.path.join(os.environ['APPDATA'], 'Termi-nous', 'settings.json')


def fnv(text):
    h = 1469598103934665603
    for b in text.encode('utf-8'):
        h ^= b
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return '%016x' % h


def exe_of(command_line):
    """The python.exe a Windows entry runs: the last quoted path on its line."""
    found = re.findall(r'"([^"]+\.exe)"', command_line, re.IGNORECASE)
    return found[-1] if found else ''


def python_rows(t):
    dialog = open_settings(t)
    if not dialog or not show_page(dialog, 'Python'):
        if dialog:
            close_dialog(dialog)
        return {}
    lv = visible_child(dialog, ctrl_id=ID_PLUG_LIST)
    rows = dict(listview_rows(lv, t.proc.pid)) if lv else {}
    t.shot('python-settings-page')
    close_dialog(dialog)
    t.give_back_foreground()
    return rows


def palette(t, command):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.6)
    t.send_text(command)
    time.sleep(0.5)
    t.press(VK_RETURN, (), 1.0)


def ask_python(t, out, wsl=False):
    """Has the Python prompt write its version, program and CONDA_PREFIX to `out`, and ssl's import."""
    path = out if not wsl else '/mnt/' + out[0].lower() + out[2:].replace('\\', '/')
    t.send_text("import sys, os; exec('try:\\n import ssl; ok = \\'ssl\\'\\nexcept Exception as e: ok = repr(e)'); "
                "open(r'%s', 'w').write('|'.join([sys.version.split()[0], sys.executable, os.environ.get('CONDA_PREFIX', ''), str(ok)]))\r" % path)
    return wait_until(lambda: os.path.exists(out) and open(out).read().count('|') == 3, 15)


def check_one(name, command_line, profile, wsl=False):
    out = os.path.join(FOLDER, 'python_%s.txt' % profile.split(':')[-1])
    again = out + '.again.txt'
    for p in (out, again):
        if os.path.exists(p):
            os.remove(p)
    version = name.split()[1] if len(name.split()) > 1 and name.split()[1][0].isdigit() else ''
    live = Live(tabs=[pane(profile)], start_wait=8 if wsl else 5)
    with live as t:
        time.sleep(3 if wsl else 1)
        got = ask_python(t, out, wsl)
        text = open(out).read() if got else ''
        parts = text.split('|') if text else ['', '', '', '']
        t.check(got, '%s: the prompt started and answered' % name, command_line)
        t.check(parts[0] == version, '%s: its version is the one listed' % name, 'got %r' % parts[0])
        if 'conda:' in name:
            env = exe_of(command_line).rsplit('\\', 1)[0]
            t.check(parts[2].lower() == env.lower(), '%s: CONDA_PREFIX is its folder' % name, parts[2])
            t.check(parts[3] == 'ssl', '%s: ssl imports (Library\\bin on the PATH)' % name, parts[3])
        # Ctrl+C: a KeyboardInterrupt, and the prompt carries on.
        t.send_text('import time; time.sleep(30)\r')
        time.sleep(1.5)
        t.press(VK_C, [VK_CONTROL], 1.5)
        ok = ask_python(t, again, wsl)
        t.check(ok, '%s: Ctrl+C stops what runs, and the prompt carries on' % name)
        t.shot('python-%s' % profile.split(':')[-1])
        t.send_text('exit()\r')
        time.sleep(1)
    for p in (out, again):
        if os.path.exists(p):
            os.remove(p)
    return live.failures or (0 if live.checks else 1)


def running_distros():
    try:
        out = subprocess.run(['wsl.exe', '--list', '--running', '--quiet'], capture_output=True, timeout=30).stdout
        return {line.strip() for line in out.decode('utf-16-le', 'replace').splitlines() if line.strip()}
    except (OSError, subprocess.SubprocessError):
        return set()


def main():
    os.makedirs(FOLDER, exist_ok=True)
    failures = 0
    live = Live(tabs=[pane('Command Prompt')], start_wait=5)
    with live as t:
        rows = python_rows(t)
        for k, v in rows.items():
            print('       %s = %s' % (k, v))
        found = int(rows.get('Pythons found', '0') or 0)
        t.check(found >= 2, 'the Python page lists the Pythons found', str(found))
        names = [k for k in rows if k.startswith('Python ')]
        t.check(any('(Microsoft Store)' in n for n in names), 'the Microsoft Store\'s Python is listed')
        t.check(any('(conda: Whisper)' in n for n in names), 'the conda environment Whisper is listed')
        t.check(not any('miniconda3' in rows[n].lower() for n in names), 'the removed miniconda isn\'t listed')
        t.check(not any('python311' in rows[n].lower() for n in names), 'the empty Python311 folder isn\'t listed')
    failures += live.failures
    windows = [(n, rows[n]) for n in rows if n.startswith('Python') and n != 'Pythons found' and '(WSL:' not in n]
    for name, line in windows:
        profile = 'plugin:python:win-' + fnv(exe_of(line).lower())
        failures += check_one(name, line, profile)

    # WSL: looked in when asked.
    before = running_distros()
    live = Live(tabs=[pane('Command Prompt')], start_wait=5)
    wsl_rows, wsl_saved = {}, {}
    with live as t:
        palette(t, 'Look for Python in WSL')
        saved = lambda: json.load(open(SETTINGS, encoding='utf-8-sig')).get('python', {}).get('wsl', {})
        got = wait_until(lambda: saved() or None, 180)
        print('       saved: %s' % json.dumps(saved()))
        t.check(bool(got), 'Look for Python in WSL found Pythons and kept them in settings.json')
        rows = python_rows(t)
        wsl_rows = {n: v for n, v in rows.items() if '(WSL:' in n}
        for k, v in wsl_rows.items():
            print('       %s = %s' % (k, v))
        t.check(len(wsl_rows) >= 1, 'the Python page lists them', str(len(wsl_rows)))
        wsl_saved = saved()
    failures += live.failures
    # One of them opened from the tab, with what was found (settings.json was put back when the last run ended).
    if wsl_rows:
        name, line = sorted(wsl_rows.items())[0]
        distro, path = line.split(' -d ')[1].split()[0], line.split(' -- ')[1]
        out = os.path.join(FOLDER, 'python_wsl.txt')
        if os.path.exists(out):
            os.remove(out)
        live = Live(tabs=[pane('plugin:python:wsl-' + fnv(distro + ':' + path))], start_wait=8,
                    settings={'python': {'wsl': wsl_saved}})
        with live as t:
            time.sleep(3)
            ok = ask_python(t, out, wsl=True)
            text = open(out).read() if ok else ''
            t.check(ok and text.split('|')[0] == name.split()[1], '%s: started from the tab, its version' % name, text)
            t.check(ok and text.split('|')[1] == path, '%s: runs %s in %s' % (name, path, distro), text)
            t.shot('python-wsl')
            t.send_text('exit()\r')
            time.sleep(1)
        if os.path.exists(out):
            os.remove(out)
        failures += live.failures
    for d in running_distros() - before:
        subprocess.run(['wsl.exe', '--terminate', d], capture_output=True, timeout=60)
        print('       stopped %s again' % d)
    print('FAILED %d' % failures if failures else 'all passed')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
