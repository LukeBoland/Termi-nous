# Live test of the PowerToys Run plugin's side of Termi-nous, in the running program (see live_harness.py):
#
#   - Termi-nous writes %APPDATA%\Termi-nous\launchers.json: its own path, its profiles with their sections, and its
#     named workspaces (one saved for the test);
#   - the plugin's code (tests\powertoys_run_test, "launch") opens a profile from it: a new Command Prompt session
#     starts in the running Termi-nous;
#   - and a workspace: its session starts too;
#   - and a folder (a name with a space) with a profile of the test's own: its Command Prompt starts there (it
#     writes the folder it started in to a file).
#
# PowerToys Run's own window isn't driven (its search box needs the real keyboard); what choosing a result does is the
# same code. workspaces.json and launchers.json are put back afterwards, with settings.json and workspace.json.
#
#   python tests\live_powertoys_run_test.py
import json
import os
import shutil
import subprocess
import time

from live_harness import Live, pane

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.join(os.environ['APPDATA'], 'Termi-nous')
WORKSPACES = os.path.join(DATA, 'workspaces.json')
LAUNCHERS = os.path.join(DATA, 'launchers.json')
NAME = 'PowerToys Run test'


def shells(pid):
    """The Command Prompts Termi-nous has started."""
    r = subprocess.run(['powershell', '-NoProfile', '-Command',
                        "(Get-CimInstance Win32_Process -Filter \"Name='cmd.exe' AND ParentProcessId=%d\" | "
                        "Measure-Object).Count" % pid], capture_output=True, text=True)
    return int(r.stdout.strip() or 0)


def wait_until(condition, seconds=10.0):
    start = time.time()
    while time.time() - start < seconds:
        value = condition()
        if value:
            return value
        time.sleep(0.3)
    return condition()


def launch(title):
    r = subprocess.run(['dotnet', 'run', '--no-build', '--project', os.path.join(HERE, 'powertoys_run_test'), '--',
                        'launch', title], capture_output=True, text=True, timeout=60)
    return r.returncode, (r.stdout + r.stderr).strip()


def launch_folder(folder, profile):
    r = subprocess.run(['dotnet', 'run', '--no-build', '--project', os.path.join(HERE, 'powertoys_run_test'), '--',
                        'folder', folder, profile], capture_output=True, text=True, timeout=60)
    return r.returncode, (r.stdout + r.stderr).strip()


FOLDER = os.path.join(os.environ['TEMP'], 'tn-live', 'powertoys run folder')
PROBE = 'PowerToys folder probe'  # a Command Prompt that writes the folder it started in to here.txt

# Built first, so that "launch" is quick.
subprocess.run(['dotnet', 'build', os.path.join(HERE, 'powertoys_run_test'), '-nologo', '-v:q'], check=True,
               capture_output=True)
saved = {p: (open(p, 'rb').read() if os.path.exists(p) else None) for p in (WORKSPACES, LAUNCHERS)}
book = json.loads(saved[WORKSPACES] or b'{"workspaces": []}')
book.setdefault('workspaces', []).append({'name': NAME, 'tabs': [pane('Command Prompt')], 'activeTab': 0})
os.makedirs(DATA, exist_ok=True)
with open(WORKSPACES, 'w', encoding='utf-8') as f:
    json.dump(book, f, indent=2)
if os.path.exists(LAUNCHERS):
    os.remove(LAUNCHERS)

failures = 1
try:
    with Live(tabs=[pane('Command Prompt')], start_wait=5, keep=[WORKSPACES, LAUNCHERS],
              settings=lambda s: {'profiles': list(s.get('profiles', [])) +
                                  [{'name': PROBE, 'commandline': r'C:\Windows\System32\cmd.exe /k cd > here.txt'}]}) as t:
        index = wait_until(lambda: os.path.exists(LAUNCHERS) and json.load(open(LAUNCHERS, encoding='utf-8')))
        t.check(bool(index), 'launchers.json is written')
        index = index or {}
        profiles = {p.get('name'): p.get('section') for p in index.get('profiles', [])}
        t.check(os.path.normcase(index.get('exe', '')) == os.path.normcase(t.exe), 'it names this Termi-nous',
                index.get('exe', ''))
        t.check(profiles.get('Command Prompt') == 'Command Prompt' and len(profiles) > 2,
                'with its profiles and their sections', ', '.join(list(profiles)[:6]))
        t.check(NAME in index.get('workspaces', []), 'and the named workspaces')

        before = wait_until(lambda: shells(t.proc.pid))
        code, said = launch('Command Prompt')
        t.check(code == 0 and wait_until(lambda: shells(t.proc.pid) == before + 1),
                'a profile opened from it: a new session in the running Termi-nous', said)
        code, said = launch('Workspace: ' + NAME)
        t.check(code == 0 and wait_until(lambda: shells(t.proc.pid) == before + 2),
                'a workspace opened from it: its session starts', said)
        # A folder: the probe profile's Command Prompt there, which writes where it started into a file in it.
        t.check(profiles.get(PROBE) == 'Command Prompt', 'a profile of the test\'s own, in its program\'s section',
                str(profiles.get(PROBE)))
        t.check(any(p.get('name') == PROBE and p.get('folder') for p in index.get('profiles', [])),
                'which can start in a folder')
        os.makedirs(FOLDER, exist_ok=True)
        code, said = launch_folder(FOLDER, PROBE)
        t.check(code == 0 and wait_until(lambda: shells(t.proc.pid) == before + 3),
                'a folder opened from it: a new session', said)
        here = os.path.join(FOLDER, 'here.txt')
        t.check(wait_until(lambda: os.path.exists(here)) and
                open(here, encoding='mbcs').read().strip().lower() == FOLDER.lower(),
                'and it starts in that folder', open(here, encoding='mbcs').read().strip() if os.path.exists(here) else '')
        t.shot('powertoys-run-launched', whole_monitor=True)
        failures = t.failures
finally:
    shutil.rmtree(FOLDER, ignore_errors=True)
    for path, data in saved.items():  # the harness puts them back too; this covers a failed start
        if data is None:
            if os.path.exists(path):
                os.remove(path)
        else:
            with open(path, 'wb') as f:
                f.write(data)
raise SystemExit(1 if failures else 0)
