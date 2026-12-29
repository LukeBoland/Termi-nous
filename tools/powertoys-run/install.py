# Builds the Termi-nous plugin for PowerToys Run and puts it in PowerToys Run's folder for your own plugins
# (%LOCALAPPDATA%\Microsoft\PowerToys\PowerToys Run\Plugins\Termi-nous). PowerToys loads plugins as it starts, and keeps
# them open, so with --restart it is closed while the plugin is copied and started again; without, the plugin is only
# copied while PowerToys isn't running. --remove takes the plugin away again.
#
#   python tools\powertoys-run\install.py [--restart] [--remove]
#
# Needs the .NET 10 SDK (PowerToys 0.102 and later run on .NET 10) and PowerToys installed.
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TARGET = os.path.join(os.environ['LOCALAPPDATA'], 'Microsoft', 'PowerToys', 'PowerToys Run', 'Plugins', 'Termi-nous')
POWERTOYS = os.path.join(os.environ.get('ProgramFiles', r'C:\Program Files'), 'PowerToys', 'PowerToys.exe')
OUT = os.path.join(HERE, '..', '..', 'out', 'powertoys-run')
FILES = ('Community.PowerToys.Run.Plugin.TermiNous.dll', 'Community.PowerToys.Run.Plugin.TermiNous.deps.json',
         'plugin.json', os.path.join('Images', 'termi-nous.png'))


def running(image):
    r = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq ' + image, '/NH'], capture_output=True, text=True)
    return image.lower() in r.stdout.lower()


def stop_powertoys():
    """Closes PowerToys, and PowerToys Run with it. True if it was running."""
    if not running('PowerToys.exe'):
        return False
    subprocess.run(['taskkill', '/IM', 'PowerToys.exe'], capture_output=True)
    for _ in range(75):
        if not running('PowerToys.exe') and not running('PowerToys.PowerLauncher.exe'):
            break
        time.sleep(0.2)
    return True


def start_powertoys():
    if os.path.exists(POWERTOYS):
        subprocess.Popen([POWERTOYS], close_fds=True)
        print('PowerToys started again.')
    else:
        print('PowerToys is not at %s: start it yourself.' % POWERTOYS)


def main():
    restart = '--restart' in sys.argv
    if not restart and running('PowerToys.PowerLauncher.exe'):
        print('PowerToys Run is running and keeps its plugins open: run with --restart, or exit PowerToys first.')
        return 1
    if '--remove' not in sys.argv:
        r = subprocess.run(['dotnet', 'build', os.path.join(HERE, 'TermiNous.PowerToysRun.csproj'), '-c', 'Release',
                            '-o', OUT, '-nologo', '-v:q'])
        if r.returncode != 0:
            print('The build failed.')
            return r.returncode
    was_running = stop_powertoys() if restart else False
    shutil.rmtree(TARGET, ignore_errors=True)
    if '--remove' in sys.argv:
        print('Removed %s.' % TARGET)
    else:
        os.makedirs(os.path.join(TARGET, 'Images'), exist_ok=True)
        for name in FILES:
            shutil.copy2(os.path.join(OUT, name), os.path.join(TARGET, name))
        print('Installed in %s. In PowerToys Run (Alt+Space), type "tn" and part of a profile\'s or workspace\'s name.'
              % TARGET)
    if restart or was_running:
        start_powertoys()
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
