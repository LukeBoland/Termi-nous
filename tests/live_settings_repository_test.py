# Live test of "Upload Settings to a Git Repository..." and "Restore Settings from a Git Repository..." in the running
# program (see live_harness.py), with bare repositories in a temp folder and never another one. The settings.json that
# is uploaded is the test's own, written over the harness's copy of the user's once Termi-nous runs, and looked at
# again before a question is answered. The copies a restore leaves are deleted again.
#   - The dialog from the command palette, its boxes and its Help button
#   - A refused address; the question answered with No, then with Yes; the commit; nothing to upload the second time
#   - A secret stops it and is named by its place only
#   - Restoring: No changes nothing; Yes replaces, copies the old files, reloads, keeps this computer's own values and
#     the open sessions; broken JSON changes nothing; an upload afterwards has nothing to send
#   - Stopped while git waits for a server that never answers, and Termi-nous closed while it does
#   - A restored workspace.json is still the restored one after Termi-nous has closed
#
#   python tests\live_settings_repository_test.py
import ctypes
import glob
import json
import os
import shutil
import stat
import subprocess
import tempfile
import time

from live_dialogs import children, class_of, click_button, dialogs_of, dismiss_box, message_boxes, shot_window, text_of, wait_until
from live_harness import Live, VK_CONTROL, VK_ESCAPE, VK_RETURN, VK_SHIFT, pane, user32

VK_P = 0x50
WM_COMMAND, WM_SETTEXT, BM_GETCHECK, BM_SETCHECK, WM_CLOSE, WM_GETTEXT = 0x0111, 0x000C, 0x00F0, 0x00F1, 0x0010, 0x000D
IDOK, IDCANCEL, IDHELP = 1, 2, 9
ID_ADDRESS, ID_BRANCH, ID_FOLDER, ID_STATUS, ID_FILES = 540, 541, 542, 543, 544
UPLOAD, RESTORE = 'Upload Settings', 'Restore Settings'
FOLDER = 'pcs/r\u00e9glages'
OWN = "// the live test's own"

SETTINGS = '{\n  ' + OWN + '\n  "theme": "dark",\n  "checkForUpdates": false\n}\n'
SECRET = ('{\n  "checkForUpdates": false,\n  "profiles": [{"name": "Live", "commandline": "cmd.exe", '
          '"environment": {"API_KEY": "LiveSecret987"}}]\n}\n')
THEIRS = ('{\n  ' + OWN + ', from elsewhere\n  "theme": "light",\n  "checkForUpdates": false,\n'
          '  "lastUpdateCheck": "9999-01-01T00:00:00Z",\n  "settingsRepository": {"address": "https://example.org/other.git"},\n'
          '  "profiles": [{"name": "Live Restored", "commandline": "cmd.exe", "environment": {"API_KEY": "vault:tn_live_not_saved"}}]\n}\n')
TABS = '{"activeTab": 0, "tabs": [{"title": "restored", "category": "local", "tree": {"type": "pane", "profile": "Command Prompt", "cwd": "C:\\\\"}}]}\n'


def item(dialog, control):
    return user32.GetDlgItem(dialog, control)


def set_text(dialog, control, text):
    buffer = ctypes.create_unicode_buffer(text)
    user32.SendMessageW(item(dialog, control), WM_SETTEXT, 0, ctypes.addressof(buffer))


def get_text(dialog, control):
    buffer = ctypes.create_unicode_buffer(1024)  # GetWindowText can't read another program's edit box
    user32.SendMessageW(item(dialog, control), WM_GETTEXT, 1024, ctypes.addressof(buffer))
    return buffer.value


def press(dialog, control):
    user32.PostMessageW(dialog, WM_COMMAND, control, item(dialog, control))


def status(dialog):
    return text_of(item(dialog, ID_STATUS))


def words_of(box):
    buffer = ctypes.create_unicode_buffer(8192)  # text_of stops at 1024
    out = []
    for c in children(box):
        if class_of(c) == 'Static':
            user32.GetWindowTextW(c, buffer, 8192)
            out.append(buffer.value)
    return '\n'.join(out)


def main():
    root = os.path.join(tempfile.gettempdir(), 'tn_live_repository_%d' % os.getpid())
    os.makedirs(root)
    repository, late = os.path.join(root, 'r\u00e9glages.git'), os.path.join(root, 'late.txt')
    config = os.path.join(root, 'gitconfig')
    with open(config, 'w') as f:
        f.write('[user]\n\tname = Live Test\n\temail = live@example.com\n[init]\n\tdefaultBranch = main\n')
    # For the git that Termi-nous runs too. The "ssh" never goes to a server.
    os.environ['GIT_CONFIG_GLOBAL'] = config
    os.environ['GIT_SSH_COMMAND'] = 'sleep 20; echo late >> "%s"; true' % late.replace('\\', '/')

    def git(*arguments, text=None):
        return subprocess.run(['git', '--git-dir=' + repository] + list(arguments), capture_output=True,
                              input=None if text is None else text.encode('utf-8')).stdout

    def commits():
        return git('rev-list', '--count', '--all').decode().strip()

    def theirs(files):
        """A commit made elsewhere: these files in the folder."""
        tree = ''.join('100644 blob %s\t%s\n' % (git('hash-object', '-w', '--stdin', text=t).decode().strip(), n) for n, t in files.items())
        for part in reversed(FOLDER.split('/')):
            tree = '040000 tree %s\t%s\n' % (git('mktree', text=tree).decode().strip(), part)
        commit = git('commit-tree', git('mktree', text=tree).decode().strip(), '-p', 'main', '-m', 'theirs').decode().strip()
        git('update-ref', 'refs/heads/main', commit)

    subprocess.run(['git', 'init', '--quiet', '--bare', repository], check=True)
    data = os.path.join(os.environ['APPDATA'], 'Termi-nous')
    copies = os.path.join(data, '*.before-restore-*.json')
    earlier = set(glob.glob(copies))  # the user's own, if any
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5,
                  settings={'checkForUpdates': False},  # it writes lastUpdateCheck while the test runs
                  keep=[os.path.join(data, 'launchers.json'), os.path.join(data, 'workspaces.json')]) as t:
            pid = t.proc.pid

            def put(text):
                with open(t.settings_path, 'w', encoding='utf-8', newline='\n') as f:
                    f.write(text)

            def here():
                return open(t.settings_path, encoding='utf-8', newline='').read()

            def values():
                return json.loads(''.join(x for x in here().splitlines(True) if OWN not in x))

            def only_ours():
                """settings.json is the test's: nothing of the user's is about to be uploaded."""
                if OWN not in here() or not set(values()) <= {'theme', 'checkForUpdates', 'settingsRepository', 'profiles', 'lastUpdateCheck'}:
                    raise SystemExit("settings.json isn't the test's: stopping before anything is uploaded.")
                return here()

            def copied():
                return sorted(set(glob.glob(copies)) - earlier)

            def open_dialog(title):
                for again in range(2):  # a posted chord loses its modifiers when the real keyboard is used just then
                    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
                    t.send_text(title + ' ')
                    time.sleep(0.4)
                    t.press(VK_RETURN, wait=0.5)
                    found = wait_until(lambda: next((h for h, name, b in dialogs_of(pid) if name == title and 'Help' in b), None), 6)
                    if found:
                        break
                    t.shot('repository_not_open')
                    print('       (the palette or the dialog did not open, try %d)' % (again + 1), flush=True)
                    t.press(VK_ESCAPE)
                if not t.check(bool(found), 'the dialog opens from the palette: ' + title):
                    raise SystemExit(1)
                time.sleep(0.5)
                return found

            def question():
                return next((h for h, title, b in dialogs_of(pid) if title in (UPLOAD, RESTORE) and 'Yes' in b), None)

            def ask(dialog):
                press(dialog, IDOK)
                box = wait_until(question, 30)
                if not t.check(bool(box), 'the question comes', status(dialog)):
                    raise SystemExit(1)
                time.sleep(0.3)
                return box

            def box(what):
                found = wait_until(lambda: message_boxes(pid), 20)
                text = words_of(found[0][0]) if found else ''
                if found:
                    dismiss_box(found[0][0])
                print('       %s: %s' % (what, ascii(text)), flush=True)
                return text

            def ticks(dialog):
                found = {}
                for i in range(4):
                    h = item(dialog, ID_FILES + i)
                    if h:
                        found[text_of(h).split(' ')[0]] = h
                return found

            def tick(dialog, names):
                for name, h in ticks(dialog).items():
                    user32.SendMessageW(h, BM_SETCHECK, 1 if name in names else 0, 0)

            def ticked(dialog):
                return [n for n, h in ticks(dialog).items() if user32.SendMessageW(h, BM_GETCHECK, 0, 0) == 1]

            # --- Uploading ---
            put(SETTINGS)
            dialog = open_dialog(UPLOAD)
            t.check('settings.json' in ticked(dialog) and 'workspace.json' in ticks(dialog) and 'workspace.json' not in ticked(dialog),
                    'settings.json is ticked and workspace.json is not', repr(ticked(dialog)))
            t.check(all(get_text(dialog, c) == '' for c in (ID_ADDRESS, ID_BRANCH, ID_FOLDER)), 'the boxes start empty')
            tick(dialog, ['settings.json'])  # the others are the user's, by their contents

            press(dialog, IDHELP)
            help_window = wait_until(lambda: user32.FindWindowW('TermiNousHelp', None), 5)
            t.check(bool(help_window), 'Help opens the help')
            if help_window:
                time.sleep(0.8)
                shot_window('repository_help', help_window)
                user32.PostMessageW(help_window, WM_CLOSE, 0, 0)

            for address, word in (('http://example.com/me/settings.git', 'https://'), ('https://me:pw@example.com/me/settings.git', 'password')):
                set_text(dialog, ID_ADDRESS, address)
                press(dialog, IDOK)
                t.check(word in box('refused'), 'refused: ' + address.split(':')[0])
            t.check('settingsRepository' not in here(), 'neither is saved')

            set_text(dialog, ID_ADDRESS, repository)
            set_text(dialog, ID_FOLDER, FOLDER)
            asked = ask(dialog)
            shot_window('repository_upload_question', asked)
            shot_window('repository_upload', dialog)
            words = words_of(asked)
            t.check(all(w in words for w in ('- %s/settings.json' % FOLDER, repository, 'Branch: main', 'private', 'host names')),
                    'it says what goes where, and that the repository should be private', ascii(words))
            t.check('workspace' not in words and 'launchers' not in words, 'and names no other file')
            click_button(asked, 'No')
            t.check(wait_until(lambda: status(dialog) == 'Nothing was uploaded.', 5) and commits() == '0', 'No uploads nothing')

            asked = ask(dialog)
            sent = only_ours()
            click_button(asked, 'Yes')
            t.check(wait_until(lambda: status(dialog).startswith('Uploaded to '), 30), 'Yes uploads', status(dialog))
            shot_window('repository_uploaded', dialog)
            there = git('cat-file', 'blob', 'main:%s/settings.json' % FOLDER).decode('utf-8')
            t.check(there == sent, 'settings.json is there, comments and all', ascii((there, sent)))
            log = git('log', '--format=%s|%an|%ae', '--name-only', '-z', 'main').decode('utf-8')
            t.check(commits() == '1' and 'Termi-nous settings|Live Test|live@example.com' in log and log.count('.json') == 1,
                    "as one commit, of one file, by git's own user", ascii(log))
            t.check(values()['settingsRepository'] == {'address': repository, 'branch': '', 'folder': FOLDER, 'files': ['settings.json']},
                    'the choices are in settings.json', ascii(values()))

            asked = ask(dialog)
            only_ours()
            click_button(asked, 'Yes')
            t.check(wait_until(lambda: 'has the same files already' in status(dialog), 30) and commits() == '1', 'the same again makes no commit',
                    status(dialog))

            put(SECRET)
            press(dialog, IDOK)
            words = box('secret')
            t.check('settings.json: profiles[0].environment.API_KEY (line ' in words and 'Secret Vault' in words and 'LiveSecret987' not in words,
                    'a secret stops it, named by its place only')
            t.check(commits() == '1' and not question(), 'and nothing is uploaded')
            put(sent)
            press(dialog, IDCANCEL)
            t.check(wait_until(lambda: not user32.IsWindow(dialog), 5), 'the dialog closes')
            t.give_back_foreground()

            # --- Restoring ---
            dialog = open_dialog(RESTORE)
            t.check(get_text(dialog, ID_ADDRESS) == repository and get_text(dialog, ID_FOLDER) == FOLDER, 'it knows the repository')
            t.check('launchers.json' not in ticks(dialog) and ticked(dialog) == ['settings.json'], "launchers.json isn't offered", repr(ticks(dialog)))
            press(dialog, IDOK)
            t.check(wait_until(lambda: 'the same already' in status(dialog), 30) and here() == sent and not copied(),
                    'the same files as here: nothing to restore', status(dialog))

            theirs({'settings.json': '{"theme": '})
            press(dialog, IDOK)
            t.check("isn't valid JSON" in box('broken') and here() == sent and not copied(), 'broken JSON changes nothing')

            theirs({'settings.json': THEIRS, 'workspace.json': TABS})
            count = commits()
            tick(dialog, ['settings.json', 'workspaces.json', 'workspace.json'])
            asked = ask(dialog)
            shot_window('repository_restore_question', asked)
            shot_window('repository_restore', dialog)
            words = words_of(asked)
            t.check(all(w in words for w in ('- settings.json', '- workspace.json', 'Not there: workspaces.json', repository, 'Branch: main, commit ',
                                             'start programs', 'profiles: Live Restored', 'started with Termi-nous (1): Command Prompt')),
                    'it says what comes from where, and what it can start', ascii(words))
            workspace = open(t.workspace_path, 'rb').read()
            click_button(asked, 'No')
            t.check(wait_until(lambda: status(dialog) == 'Nothing was changed.', 5) and here() == sent and not copied() and
                    open(t.workspace_path, 'rb').read() == workspace, 'No changes nothing')

            # A file that can't be replaced: none is.
            with open(t.workspace_path, 'rb'):  # Python's open lets nobody delete or replace it
                click_button(ask(dialog), 'Yes')
                t.check('Nothing was changed' in box('held') and here() == sent and not copied(), 'a file that is held open: all as it was')

            click_button(ask(dialog), 'Yes')
            done = wait_until(lambda: next((h for h, title, b in dialogs_of(pid) if title == RESTORE and 'Help' not in b and 'Yes' not in b), None), 30)
            if not t.check(bool(done), 'Yes restores', status(dialog)):
                return 1
            time.sleep(0.5)
            shot_window('repository_restored', done)
            words = words_of(done)
            t.check(all(w in words for w in ('settings.json and workspace.json', 'the next time', 'settings.before-restore-', 'never in the repository',
                                             '- vault:tn_live_not_saved')), 'it says what it did, and which password is missing', ascii(words))
            now = values()
            t.check(now['theme'] == 'light' and now['profiles'][0]['name'] == 'Live Restored' and 'from elsewhere' in here(), 'the settings are the repository\'s')
            t.check(now['settingsRepository'] == {'address': repository, 'branch': '', 'folder': FOLDER, 'files': ['settings.json']} and
                    not now['lastUpdateCheck'].startswith('9999'), "but for this computer's own", ascii(now))
            files = copied()
            t.check(len(files) == 2 and open(files[0], encoding='utf-8', newline='').read() == sent and open(files[1], 'rb').read() == workspace,
                    'the copies are the files as they were', repr([os.path.basename(f) for f in files]))
            t.check(commits() == count, 'and nothing was committed')
            dismiss_box(done)
            t.check(wait_until(lambda: not user32.IsWindow(dialog), 5), 'the dialog closes')
            t.give_back_foreground()
            time.sleep(1)
            t.shot('repository_reloaded')
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
            t.send_text('Live Restored')
            time.sleep(0.4)
            t.shot('repository_reloaded_palette')
            t.press(VK_ESCAPE)
            index = open(os.path.join(data, 'launchers.json'), encoding='utf-8').read()
            t.check('Live Restored' in index, 'the settings are loaded: the new profile is there')

            out = os.path.join(root, 'open.txt')
            t.run('echo still open > "%s"' % out, wait=1.5)
            t.check(os.path.exists(out) and t.proc.poll() is None, 'the open session is still open')

            # --- Stopping, and closing ---
            dialog = open_dialog(UPLOAD)
            tick(dialog, ['settings.json'])
            asked = ask(dialog)
            only_ours()
            click_button(asked, 'Yes')
            t.check(wait_until(lambda: status(dialog).startswith('Uploaded to '), 30), "the kept values are all that differs", status(dialog))
            changed = [x[1:].strip() for x in git('diff', '--unified=0', 'main~1', 'main', '--', FOLDER + '/settings.json').decode().split('\n')
                       if x[:1] in '+-' and x[:3] not in ('+++', '---') and x]
            t.check(all('"theme"' not in x and '"profiles"' not in x for x in changed) and any('lastUpdateCheck' in x for x in changed), 'as the commit shows', ascii(changed))
            asked = ask(dialog)
            only_ours()
            click_button(asked, 'Yes')
            t.check(wait_until(lambda: 'has the same files already' in status(dialog), 30), 'then nothing does', status(dialog))
            press(dialog, IDCANCEL)
            wait_until(lambda: not user32.IsWindow(dialog), 5)
            t.give_back_foreground()

            for title in (UPLOAD, RESTORE):
                dialog = open_dialog(title)
                before = here()
                set_text(dialog, ID_ADDRESS, 'git@example.com:me/settings.git')
                tick(dialog, ['settings.json'])
                press(dialog, IDOK)
                t.check(wait_until(lambda: 'Asking the repository' in status(dialog), 10), 'it waits for a server', status(dialog))
                time.sleep(1)
                shot_window('repository_waiting', dialog)
                press(dialog, IDCANCEL)
                t.check(wait_until(lambda: status(dialog) == 'Stopped.', 5) and user32.IsWindowEnabled(item(dialog, IDOK)), 'Stop stops it', status(dialog))
                if title == UPLOAD:
                    press(dialog, IDCANCEL)
                    wait_until(lambda: not user32.IsWindow(dialog), 5)
                    t.give_back_foreground()
                else:
                    t.check(here() == before, 'and nothing changed')
            press(dialog, IDOK)
            wait_until(lambda: 'Asking the repository' in status(dialog), 10)
            time.sleep(1)
            user32.PostMessageW(t.hwnd, WM_CLOSE, 0, 0)
            try:
                code = t.proc.wait(20)
            except subprocess.TimeoutExpired:
                code = 'still running'
            t.check(code == 0, 'Termi-nous closes while git waits', str(code))
            t.check(open(t.workspace_path, encoding='utf-8').read() == TABS, 'workspace.json is still the restored one')
            time.sleep(21)
            t.check(not os.path.exists(late), 'git and what it started ended too')
            t.check(not os.path.exists(os.path.join(os.environ['LOCALAPPDATA'], 'Termi-nous', 'settings-upload')), 'the work folder is gone')
        return 1 if t.failures else 0
    finally:
        for path in set(glob.glob(copies)) - earlier:
            os.remove(path)

        def writable(remove, path, _):  # git's objects are read-only
            os.chmod(path, stat.S_IWRITE)
            remove(path)
        shutil.rmtree(root, onerror=writable)


if __name__ == '__main__':
    raise SystemExit(main())
