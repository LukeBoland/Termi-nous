# Live test of uploading and restoring settings with a real, private GitHub repository, in the running program (see
# live_harness.py). git signs in as it does for the user, with what it has saved. Only the test's own settings.json is
# ever uploaded, and that is looked at before each question is answered. It leaves its commits in the repository:
# give it one made for this.
#   - A first upload over https, compared with what GitHub has; the same again makes no commit
#   - Restored on a "second computer", whose settings.json knows of no repository
#   - A commit made on GitHub itself is restored, and an upload afterwards goes on top of it
#   - A repository that isn't there, and git without a saved sign-in: said in words, without waiting for ever
#
#   python tests\live_settings_github_test.py owner/repository
import base64
import ctypes
import glob
import json
import os
import re
import subprocess
import sys
import tempfile
import time
from urllib.parse import quote

from live_dialogs import click_button, dialogs_of, dismiss_box, message_boxes, shot_window, wait_until
from live_harness import Live, VK_CONTROL, VK_ESCAPE, VK_RETURN, VK_SHIFT, pane, user32
from live_settings_repository_test import (BM_GETCHECK, BM_SETCHECK, FOLDER, IDCANCEL, IDOK, ID_ADDRESS, ID_FILES, ID_FOLDER, ID_STATUS, OWN, RESTORE, UPLOAD,
                                           VK_P, WM_SETTEXT, item, press, set_text, status, text_of, words_of)

SETTINGS = '{\n  ' + OWN + ' (%s)\n  "theme": "%s",\n  "checkForUpdates": false\n}\n'


def gh(*arguments, text=None):
    done = subprocess.run(['gh', 'api'] + list(arguments), capture_output=True, input=None if text is None else text.encode('utf-8'))
    if done.returncode:
        raise SystemExit('gh api %s: %s' % (arguments[0], done.stderr.decode('utf-8', 'replace')))
    return json.loads(done.stdout.decode('utf-8'))


class Settings:
    """The two dialogs, for one running Termi-nous."""

    def __init__(self, t):
        self.t, self.pid = t, t.proc.pid

    def put(self, text):
        with open(self.t.settings_path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)

    def here(self):
        return open(self.t.settings_path, encoding='utf-8', newline='').read()

    def only_ours(self):
        """settings.json is the test's: nothing of the user's is about to be uploaded."""
        values = json.loads(''.join(x for x in self.here().splitlines(True) if OWN not in x))
        if OWN not in self.here() or not set(values) <= {'theme', 'checkForUpdates', 'settingsRepository', 'lastUpdateCheck'}:
            raise SystemExit("settings.json isn't the test's: stopping before anything is uploaded.")

    def open(self, title, address):
        for again in range(2):
            self.t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
            self.t.send_text(title + ' ')
            time.sleep(0.4)
            self.t.press(VK_RETURN, wait=0.5)
            dialog = wait_until(lambda: next((h for h, name, b in dialogs_of(self.pid) if name == title and 'Help' in b), None), 6)
            if dialog:
                break
            self.t.press(VK_ESCAPE)
        if not self.t.check(bool(dialog), 'the dialog opens: ' + title):
            raise SystemExit(1)
        set_text(dialog, ID_ADDRESS, address)
        set_text(dialog, ID_FOLDER, FOLDER)
        for i in range(4):
            h = item(dialog, ID_FILES + i)
            if h:
                user32.SendMessageW(h, BM_SETCHECK, 1 if text_of(h).startswith('settings.json') else 0, 0)
        return dialog

    def outcome(self, dialog):
        """Presses OK, and Yes to the question; the status or the box it ends with."""
        user32.SendMessageW(item(dialog, ID_STATUS), WM_SETTEXT, 0, ctypes.addressof(ctypes.create_unicode_buffer('')))  # the last one's
        press(dialog, IDOK)
        question = lambda: next((h for h, title, b in dialogs_of(self.pid) if title in (UPLOAD, RESTORE) and 'Yes' in b), None)
        report = lambda: next((h for h, title, b in dialogs_of(self.pid) if title == RESTORE and 'Help' not in b and 'Yes' not in b), None)
        ended = lambda: next((s for s in [status(dialog)] if re.match('Uploaded to |.*already', s)), None)
        began, asked = time.time(), False
        while time.time() < began + 90:
            box = question()
            if box and not asked:
                asked = True
                time.sleep(0.3)
                shot_window('github_question', box)
                if text_of(dialog) == UPLOAD:
                    self.only_ours()
                click_button(box, 'Yes')
                wait_until(lambda: not question(), 5)
            elif message_boxes(self.pid) or report():
                box = report() or message_boxes(self.pid)[0][0]
                time.sleep(0.3)
                said = words_of(box)
                shot_window('github_said', box)
                dismiss_box(box)
                break
            elif ended():
                said = ended()
                break
            time.sleep(0.2)
        else:
            said = '(nothing in 90 s: %s)' % status(dialog)
        print('       %.1f s: %s' % (time.time() - began, ascii(said)), flush=True)
        return said

    def close(self, dialog):
        if user32.IsWindow(dialog):
            press(dialog, IDCANCEL)
            wait_until(lambda: not user32.IsWindow(dialog), 5)
        self.t.give_back_foreground()


def main():
    if len(sys.argv) != 2:
        raise SystemExit('Name a private repository made for this test: owner/repository')
    name = sys.argv[1]
    if not gh('repos/' + name)['private']:
        raise SystemExit(name + ' is public. Use a private one.')
    address, path = 'https://github.com/%s.git' % name, 'repos/%s/contents/%s/settings.json' % (name, quote(FOLDER))
    commits = lambda: len(gh('repos/%s/commits?per_page=100' % name))
    there = lambda: base64.b64decode(gh(path)['content']).decode('utf-8')
    mark = time.strftime('%Y-%m-%d %H:%M:%S')

    data = os.path.join(os.environ['APPDATA'], 'Termi-nous')
    copies = os.path.join(data, '*.before-restore-*.json')
    earlier = set(glob.glob(copies))
    failures = 0
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'checkForUpdates': False}) as t:
            s = Settings(t)
            s.put(SETTINGS % (mark, 'dark'))
            dialog = s.open(UPLOAD, address)
            t.check(s.outcome(dialog).startswith('Uploaded to '), 'uploaded to GitHub')
            count = commits()
            t.check(('(%s)' % mark) in there(), 'GitHub has it', ascii(there()))
            t.check('already' in s.outcome(dialog) and commits() == count, 'the same again makes no commit')
            sent = there()
            s.close(dialog)

            s.put(SETTINGS % ('second computer', 'light'))
            dialog = s.open(RESTORE, address)
            t.check('settings.json' in s.outcome(dialog), 'restored on a second computer')
            now = s.here()
            t.check(('(%s)' % mark) in now and '"theme": "dark"' in now and 'second computer' not in now, "with the first one's settings", ascii(now))
            t.check(json.loads(now.replace(OWN + ' (%s)' % mark, ''))['settingsRepository']['address'] == address, 'and it knows the repository from now on')
            s.close(dialog)

            on_github = SETTINGS % (mark + ', on GitHub', 'light')
            gh(path, '-X', 'PUT', '--input', '-', text=json.dumps({'message': 'Changed on GitHub', 'sha': gh(path)['sha'],
                                                                  'content': base64.b64encode(on_github.encode('utf-8')).decode()}))
            t.check(there() == on_github != sent, 'a commit is made on GitHub itself')
            count = commits()
            dialog = s.open(RESTORE, address)
            t.check('settings.json' in s.outcome(dialog) and ', on GitHub)' in s.here(), 'it is restored', ascii(s.here()))
            s.close(dialog)
            s.put(SETTINGS % (mark + ', afterwards', 'dark'))
            dialog = s.open(UPLOAD, address)
            t.check(s.outcome(dialog).startswith('Uploaded to ') and ', afterwards)' in there() and commits() == count + 1, 'an upload goes on top of it')

            set_text(dialog, ID_ADDRESS, address.replace('.git', '-is-not-there.git'))
            said = s.outcome(dialog)
            t.check('There is no repository at this address' in said, "a repository that isn't there is said to be", ascii(said))
            s.close(dialog)
        failures += t.failures

        with tempfile.TemporaryDirectory() as folder:
            config = os.path.join(folder, 'gitconfig')
            with open(config, 'w') as f:
                f.write('[credential]\n\thelper =\n[user]\n\tname = Live Test\n\temail = live@example.com\n')
            before = os.environ.get('GIT_CONFIG_GLOBAL')
            os.environ['GIT_CONFIG_GLOBAL'] = config
            try:
                with Live(tabs=[pane('Command Prompt')], start_wait=5, settings={'checkForUpdates': False}) as t:
                    s = Settings(t)
                    s.put(SETTINGS % (mark, 'dark'))
                    count = commits()
                    dialog = s.open(UPLOAD, address)
                    said = s.outcome(dialog)
                    t.check("Git isn't signed in" in said and commits() == count, 'without a saved sign-in it says so', ascii(said))
                    s.close(dialog)
            finally:
                os.environ.pop('GIT_CONFIG_GLOBAL') if before is None else os.environ.update(GIT_CONFIG_GLOBAL=before)
            failures += t.failures
    finally:
        for f in set(glob.glob(copies)) - earlier:
            os.remove(f)
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
