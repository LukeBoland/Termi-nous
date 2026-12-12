# Live test of an update's refusals and failures, on the copy the installer put in Program Files, which must be older
# than the newest release (no pretending). Nothing may get installed, and Termi-nous must carry on (or start again):
#   1. the offer closed: nothing downloaded;
#   2. the download can't be saved (a folder where its .part file goes): a banner, no Install now?, nothing left;
#   3. Install now? answered Later: the download kept;
#   4. the kept download changed: the next check downloads it again (not used);
#   5. the download changed while Install now? is open: Install now deletes it and runs nothing; Termi-nous stays.
# (Holding Windows Installer's _MSIExecute mutex doesn't make an install fail: tried, and 0.1.6 was installed.)
#
#   python tests\live_update_failures_test.py --yes
import glob
import hashlib
import os
import shutil
import subprocess
import sys
import time

from live_harness import Live, pane
from live_dialogs import click_button, wait_until
from live_update_install_test import INSTALLED, check_from_about, file_version, press, update_dialog


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def latest_release():
    """(version, asset name, sha256) of the newest release, from GitHub through gh (as the updater sees it)."""
    out = subprocess.run(['gh', 'release', 'view', '--repo', 'LukeBoland/Termi-nous', '--json', 'tagName,assets',
                          '--jq', '.tagName + " " + (.assets[0].name) + " " + (.assets[0].digest)'],
                         capture_output=True, text=True).stdout.split()
    tag, name, digest = out
    return tag.lstrip('v'), name, digest.split(':', 1)[1]


def tamper(path):
    with open(path, 'ab') as f:
        f.write(b'changed')


def dismiss_update_dialog(t):
    found = update_dialog(t.proc.pid)
    if found:
        click_button(found[0], 'Close') or click_button(found[0], 'Later')


def main():
    if '--yes' not in sys.argv:
        raise SystemExit('This tries to update Termi-nous in Program Files (it must fail). Run it with --yes.')
    version, asset, digest = latest_release()
    before = file_version(INSTALLED)
    print('installed %s, newest release %s (%s)' % (before, version, asset), flush=True)
    if not before or before == version:
        raise SystemExit('The installed copy must be older than the newest release.')
    folder = os.path.join(os.environ['TEMP'], 'Termi-nous Update')
    os.makedirs(folder, exist_ok=True)
    for old in glob.glob(os.path.join(folder, 'Termi-nous-*')):
        shutil.rmtree(old) if os.path.isdir(old) else os.remove(old)
    msi = os.path.join(folder, asset)
    os.environ.pop('TN_UPDATE_AS_VERSION', None)
    settings = {'checkForUpdates': False, 'notifications': False}
    with Live(tabs=[pane('Command Prompt')], exe=INSTALLED, start_wait=4, settings=settings) as t:
        # 1. The offer closed.
        check_from_about(t)
        if not press(t, 'Close', 'fail-offer-closed', 20):
            return 1
        time.sleep(3)
        t.check(not glob.glob(os.path.join(folder, 'Termi-nous-*')), 'closing the offer downloads nothing')

        # 2. The download can't be saved.
        os.makedirs(msi + '.part')
        try:
            check_from_about(t)
            if not press(t, 'Download and install', 'fail-offer-blocked', 20):
                return 1
            time.sleep(2.5)
            t.shot('update-fail-download')  # "The update couldn't be downloaded: ..."
            asked = wait_until(lambda: update_dialog(t.proc.pid), 10)
            t.check(not asked, 'a download that can\'t be saved asks nothing more')
            if asked:
                dismiss_update_dialog(t)
            t.check(not os.path.exists(msi), 'and leaves no installer')
        finally:
            shutil.rmtree(msi + '.part', ignore_errors=True)

        # 3. Later keeps it.
        check_from_about(t)
        if not press(t, 'Download and install', 'fail-offer-later', 20):
            return 1
        if not press(t, 'Later', 'fail-install-later', 120):
            return 1
        t.check(os.path.exists(msi) and sha256(msi) == digest, 'Later keeps the download, as GitHub gives it')

        # 4. The kept download changed: downloaded again.
        tamper(msi)
        check_from_about(t)
        if not press(t, 'Download and install', 'fail-offer-tampered', 20):
            return 1
        if not press(t, 'Later', 'fail-redownloaded', 120):
            return 1
        t.check(os.path.exists(msi) and sha256(msi) == digest,
                'a changed download isn\'t used: downloaded again, it is GitHub\'s')

        # 5. Changed while Install now? is open.
        check_from_about(t)
        if not press(t, 'Download and install', 'fail-offer-reuse', 20):
            return 1
        dialog = wait_until(lambda: update_dialog(t.proc.pid), 10)
        t.check(bool(dialog), 'Install now? straight away (the kept download)')
        if not dialog:
            return 1
        tamper(msi)
        if not press(t, 'Install now', 'fail-install-tampered', 5):
            return 1
        time.sleep(1.0)
        t.shot('update-fail-tampered')  # "The downloaded installer has changed since it was checked..."
        t.check(t.proc.poll() is None, 'Termi-nous carries on (nothing run)')
        t.check(not os.path.exists(msi), 'the changed installer is deleted')
        t.check(not glob.glob(os.path.join(folder, '*.log')), 'and no installer ran (no log)')

    return 1 if t.failures else 0


if __name__ == '__main__':
    sys.exit(main())
