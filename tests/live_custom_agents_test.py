# Live test of agents added by hand to the AI Agents tab (see live_harness.py), with stand-ins: fake_ollama.exe copied
# as "my tool.exe" (a folder and a name with a space), and scripttool.cmd on the PATH that runs it. Each prints and logs
# (TN_FAKE_OLLAMA_LOG) the arguments it was given and answers what is typed.
#
#   add        "AI Agents: Add an Agent..." from the command palette: an empty name and a name already taken refused
#              with a message box, the window staying open; what it would run shown as the boxes are filled in; one
#              by its path with options, one by its name on the PATH (a script, run through cmd), one whose program
#              isn't there. Saved in settings.json; the AI Agents page in Settings lists the first two and the third as
#              not found. In Command Lines and Flags, flags of the first one's own go after its options.
#   manage     "Your Agents...": one removed, one changed.
#   run        opening each from the AI Agents tab runs its program with its options and flags, and what is typed
#              reaches it.
#
# Nothing is typed for real: keys are posted to Termi-nous.
#
#   python tests\live_custom_agents_test.py
import ctypes
import json
import os
import shutil
import sys
import tempfile
import time

from live_dialogs import BM_CLICK, dismiss_box, listview_rows, listview_select, message_boxes
from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane, user32
from live_local_models_test import (EM_REPLACESEL, EM_SETSEL, ID_CL_FLAGS, ID_CL_FLAGS_LABEL, ID_CL_LIST, CL_TITLE,
                                    SETTINGS, agents_rows, read, text_of, wait_until)

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(HERE, '..', 'out', 'build', 'windows-x64-release')
WORK = os.path.join(tempfile.gettempdir(), 'tn_live_custom_agents')
TOOLS = os.path.join(WORK, 'my tools')  # a space in the folder's name
TOOL = os.path.join(TOOLS, 'my tool.exe')
LOG = os.path.join(WORK, 'tool.log')
MISSING = os.path.join(WORK, 'nowhere', 'missing.exe')

ID_NAME, ID_PATH, ID_BROWSE, ID_OPTIONS, ID_FOLDER, ID_PREVIEW = 500, 501, 502, 503, 504, 505
ID_LIST, ID_ADD, ID_EDIT, ID_REMOVE = 520, 521, 522, 523
ADD_TITLE, YOURS_TITLE = 'AI Agents: Add an Agent', 'AI Agents: Your Agents'
BM_GETCHECK, BST_CHECKED = 0x00F0, 1
VK_P = 0x50


def setup():
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(TOOLS)
    shutil.copyfile(os.path.join(BUILD, 'fake_ollama.exe'), TOOL)
    with open(os.path.join(TOOLS, 'scripttool.cmd'), 'w') as f:
        f.write('@"%~dp0my tool.exe" from-cmd %*\r\n')
    os.environ['PATH'] = TOOLS + ';' + os.environ.get('PATH', '')
    os.environ['TN_FAKE_OLLAMA_LOG'] = LOG


def palette(t, command, title):
    t.give_back_foreground()  # a window of Termi-nous's just closed: Windows put Termi-nous in front
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
    t.send_text(command)
    time.sleep(0.5)
    t.press(VK_RETURN, wait=1.0)
    return wait_until(lambda: user32.FindWindowW('#32770', title), 6.0)


def fill(box, text):
    """As typing does: everything in the box replaced (its EN_CHANGE sent)."""
    user32.SendMessageW(box, EM_SETSEL, 0, -1)
    user32.SendMessageW(box, EM_REPLACESEL, 1, ctypes.create_unicode_buffer(text))
    time.sleep(0.3)


def refused_box(t, dialog):
    """The message box over `dialog` (the same title), or 0."""
    title = text_of(dialog)
    boxes = wait_until(lambda: [b for b in message_boxes(t.proc.pid, title) if b[0] != dialog], 4.0)
    return boxes[0] if boxes else (0, '')


def add_agent(t, name, path, options, folder=True, dialog=None):
    """Fills in the Add an Agent window (opening it from the palette unless given) and presses OK. The window."""
    dialog = dialog or palette(t, 'AI Agents: Add an Agent', ADD_TITLE)
    if not dialog:
        return 0
    item = lambda i: user32.GetDlgItem(dialog, i)
    fill(item(ID_NAME), name)
    fill(item(ID_PATH), path)
    fill(item(ID_OPTIONS), options)
    if (user32.SendMessageW(item(ID_FOLDER), BM_GETCHECK, 0, 0) == BST_CHECKED) != folder:
        user32.SendMessageW(item(ID_FOLDER), BM_CLICK, 0, 0)
    return dialog


def ok(dialog):
    user32.PostMessageW(user32.GetDlgItem(dialog, 1), BM_CLICK, 0, 0)


def saved_custom():
    try:
        return json.loads(read(SETTINGS)).get('aiAgents', {})
    except ValueError:
        return {}


def test_add_and_manage():
    failures = 0
    with Live(tabs=[pane('Command Prompt')], start_wait=6) as t:
        # Refused: no name, then a name already taken; the window stays open each time.
        dialog = palette(t, 'AI Agents: Add an Agent', ADD_TITLE)
        t.check(bool(dialog), 'the command palette opens the Add an Agent window')
        if not dialog:
            return t.failures
        t.check(user32.SendMessageW(user32.GetDlgItem(dialog, ID_FOLDER), BM_GETCHECK, 0, 0) == BST_CHECKED,
                'it asks for a project folder unless told not to')
        ok(dialog)
        box, text = refused_box(t, dialog)
        t.check(bool(box) and 'name' in text, 'OK with no name: a message box says to give one', text)
        if box:
            dismiss_box(box)
        t.check(user32.IsWindowVisible(dialog), 'and the window stays open')

        add_agent(t, 'My Tool', ' "%s" ' % TOOL, '--alpha 1   --beta', folder=False, dialog=dialog)
        preview = text_of(user32.GetDlgItem(dialog, ID_PREVIEW))
        t.check(preview == '"%s" --alpha 1   --beta' % TOOL, 'it shows what it will run, the path quoted', preview)
        t.shot('custom-agents-add')
        ok(dialog)
        t.check(wait_until(lambda: not user32.IsWindow(dialog), 4.0), 'OK added it')

        dialog = add_agent(t, 'my TOOL', 'scripttool', '--gamma')
        ok(dialog)
        box, text = refused_box(t, dialog)
        t.check(bool(box) and 'already' in text, 'a name already taken (in another case) is refused', text)
        if box:
            dismiss_box(box)
        fill(user32.GetDlgItem(dialog, ID_NAME), 'Script Tool')
        preview = text_of(user32.GetDlgItem(dialog, ID_PREVIEW))
        script = os.path.join(TOOLS, 'scripttool.cmd')
        t.check(preview.lower() == ('cmd.exe /d /s /c ""%s" --gamma"' % script).lower(),
                'a name on the PATH is found, a script run through cmd', preview)
        ok(dialog)
        t.check(wait_until(lambda: not user32.IsWindow(dialog), 4.0), 'OK added that one')

        dialog = add_agent(t, 'Missing', MISSING, '')
        preview = text_of(user32.GetDlgItem(dialog, ID_PREVIEW))
        t.check(preview.startswith('There is no such program'), 'a program that isn\'t there is said so', preview)
        ok(dialog)
        t.check(wait_until(lambda: not user32.IsWindow(dialog), 4.0), 'and can still be added (installed later)')

        custom = saved_custom().get('custom', [])
        t.check(custom == [
            {'id': 'my-tool', 'name': 'My Tool', 'path': TOOL, 'options': '--alpha 1   --beta', 'projectFolder': False},
            {'id': 'script-tool', 'name': 'Script Tool', 'path': 'scripttool', 'options': '--gamma'},
            {'id': 'missing', 'name': 'Missing', 'path': MISSING}], 'all three saved, tidied', json.dumps(custom))

        rows = agents_rows(t)
        t.check(rows.get('Agent: My Tool') == '"%s" --alpha 1   --beta' % TOOL, 'the AI Agents page lists My Tool',
                rows.get('Agent: My Tool', ''))
        t.check(rows.get('Agent: Script Tool', '').lower().endswith('scripttool.cmd" --gamma"'),
                'and Script Tool', rows.get('Agent: Script Tool', ''))
        t.check('Broken: Missing' in rows and 'Agent: Missing' not in rows, 'and Missing as not found',
                rows.get('Broken: Missing', ''))
        t.check(rows.get('Agents you added') == '3', 'three added', rows.get('Agents you added', ''))

        # Flags of its own, in Command Lines and Flags: after its options.
        lines = palette(t, 'AI Agents: Command Lines', CL_TITLE)
        t.check(bool(lines), 'Command Lines and Flags opens')
        if lines:
            lv = user32.GetDlgItem(lines, ID_CL_LIST)
            names = [r[0] for r in listview_rows(lv, t.proc.pid)]
            t.check('My Tool' in names and 'Script Tool' in names and 'Missing' not in names,
                    'it lists the two it can run', ' | '.join(names))
            if 'My Tool' in names:
                listview_select(lv, t.proc.pid, names.index('My Tool'))
                time.sleep(0.4)
                t.check('My Tool' in text_of(user32.GetDlgItem(lines, ID_CL_FLAGS_LABEL)), 'with flags for My Tool')
                fill(user32.GetDlgItem(lines, ID_CL_FLAGS), '--verbose')
                row = dict(listview_rows(lv, t.proc.pid)).get('My Tool', '')
                t.check(row.endswith('--alpha 1   --beta --verbose'), 'its flags go after its options', row)
            ok(lines)
            t.check(wait_until(lambda: not user32.IsWindow(lines), 4.0), 'OK closed it')

        # Your Agents: Missing removed, Script Tool changed.
        yours = palette(t, 'AI Agents: Your Agents', YOURS_TITLE)
        t.check(bool(yours), 'the command palette opens Your Agents')
        if yours:
            lv = user32.GetDlgItem(yours, ID_LIST)
            rows3 = listview_rows(lv, t.proc.pid, 3)
            t.check([r[0] for r in rows3] == ['My Tool', 'Script Tool', 'Missing'], 'it lists the three',
                    json.dumps(rows3))
            listview_select(lv, t.proc.pid, 2)
            time.sleep(0.3)
            user32.PostMessageW(user32.GetDlgItem(yours, ID_REMOVE), BM_CLICK, 0, 0)
            time.sleep(0.5)
            listview_select(lv, t.proc.pid, 1)
            time.sleep(0.3)
            user32.PostMessageW(user32.GetDlgItem(yours, ID_EDIT), BM_CLICK, 0, 0)
            change = wait_until(lambda: user32.FindWindowW('#32770', 'AI Agents: Change Script Tool'), 4.0)
            t.check(bool(change), 'Change... opens Script Tool in its window')
            if change:
                t.check(text_of(user32.GetDlgItem(change, ID_OPTIONS)) == '--gamma', 'with its options')
                fill(user32.GetDlgItem(change, ID_OPTIONS), '--delta')
                user32.SendMessageW(user32.GetDlgItem(change, ID_FOLDER), BM_CLICK, 0, 0)  # no folder now
                ok(change)
                t.check(wait_until(lambda: not user32.IsWindow(change), 4.0), 'OK changed it')
            rows3 = listview_rows(lv, t.proc.pid, 3)
            t.check([r[0] for r in rows3] == ['My Tool', 'Script Tool'] and rows3[1][2] == '--delta',
                    'the list shows one removed and one changed', json.dumps(rows3))
            t.shot('custom-agents-yours')
            ok(yours)
            t.check(wait_until(lambda: not user32.IsWindow(yours), 4.0), 'OK closed Your Agents')
        saved = saved_custom()
        t.check(saved.get('custom') == [
            {'id': 'my-tool', 'name': 'My Tool', 'path': TOOL, 'options': '--alpha 1   --beta', 'projectFolder': False},
            {'id': 'script-tool', 'name': 'Script Tool', 'path': 'scripttool', 'options': '--delta',
             'projectFolder': False}], 'saved as left', json.dumps(saved.get('custom')))
        t.check(saved.get('flags', {}).get('custom:my-tool') == '--verbose', 'with My Tool\'s flags',
                json.dumps(saved.get('flags')))
    failures += t.failures
    return failures


def test_run():
    failures = 0
    settings = {'aiAgents': {
        'custom': [{'id': 'my-tool', 'name': 'My Tool', 'path': TOOL, 'options': '--alpha 1', 'projectFolder': False},
                   {'id': 'script-tool', 'name': 'Script Tool', 'path': 'scripttool', 'options': '--delta "two words"',
                    'projectFolder': False},
                   {'id': 'bad', 'name': 'Bad Quote', 'path': 'C:\\a"b.exe'}],  # written wrongly by hand
        'flags': {'custom:my-tool': '--verbose'},
        'futureField': {'kept': True}}}
    for profile, expect in (('my-tool', 'fake-ollama: --alpha 1 --verbose'),
                            ('script-tool', 'fake-ollama: from-cmd --delta two words')):
        open(LOG, 'w').close()
        with Live(tabs=[pane('plugin:agents:custom:' + profile)], start_wait=6, settings=settings) as t:
            t.check(wait_until(lambda: expect + '\n' in read(LOG), 10.0),
                    'opening %s runs it with its options and flags' % profile, read(LOG))
            t.send_text('hello there\r')
            t.check(wait_until(lambda: 'fake-ollama reply: hello there' in read(LOG), 10.0),
                    'what is typed reaches it', read(LOG))
            t.shot('custom-agents-run-' + profile)
            if profile == 'my-tool':
                rows = agents_rows(t)
                t.check('quotes' in rows.get('Broken: Bad Quote', ''),
                        'an entry written wrongly by hand is shown as such, saying why', rows.get('Broken: Bad Quote', ''))
                # A save (a folder remembered) keeps it, and what else is under aiAgents.
                lines = palette(t, 'AI Agents: Command Lines', CL_TITLE)
                if lines:
                    ok(lines)
                    wait_until(lambda: not user32.IsWindow(lines), 4.0)
                saved = saved_custom()
                t.check(any(c.get('id') == 'bad' for c in saved.get('custom', [])) and
                        saved.get('futureField') == {'kept': True},
                        'saving keeps it, and other fields under aiAgents', json.dumps(saved))
        failures += t.failures
    return failures


def test_other_kinds():
    """Flags for a native agent (claude.exe) and a script one (gemini.cmd), both stand-ins first on the PATH; an agent
    added that is wsl.exe with a distribution in its options; and one that takes a project folder, started in it."""
    folder = os.path.join(WORK, 'a project')
    os.makedirs(folder, exist_ok=True)
    shutil.copyfile(TOOL, os.path.join(TOOLS, 'claude.exe'))
    for name, first in (('gemini.cmd', ''), ('foldertool.cmd', '@cd > "%s"\n' % os.path.join(WORK, 'cwd.txt'))):
        with open(os.path.join(TOOLS, name), 'w', newline='\r\n') as f:
            f.write(first + '@"%~dp0my tool.exe" ' + name + ' %*\n')
    from_wsl = os.path.join(WORK, 'wsl.txt')
    there = '/mnt/' + from_wsl[0].lower() + from_wsl[2:].replace('\\', '/')
    settings = {'aiAgents': {
        'custom': [{'id': 'in-wsl', 'name': 'In WSL', 'path': 'wsl.exe', 'projectFolder': False,
                    'options': '-d Ubuntu -- bash -c "uname -s > \'%s\'; sleep 30"' % there},
                   {'id': 'folder', 'name': 'Folder Tool', 'path': 'foldertool'}],
        'flags': {'claude': '--live-one', 'gemini': '--live-two "2 words"'}}}
    expected = [('native:claude', lambda: 'fake-ollama: --live-one\n' in read(LOG), 'flags reach a native agent (claude.exe)'),
                ('native:gemini', lambda: 'fake-ollama: gemini.cmd --live-two 2 words\n' in read(LOG),
                 'and a script one (gemini.cmd)'),
                ('custom:in-wsl', lambda: read(from_wsl).strip() == 'Linux', 'wsl.exe with a distribution runs there'),
                ('custom:folder', lambda: read(os.path.join(WORK, 'cwd.txt')).strip().lower() == folder.lower(),
                 'one that takes a project folder starts in it')]
    open(LOG, 'w').close()
    with Live(tabs=[pane('plugin:agents:' + e[0], folder) for e in expected], start_wait=8, settings=settings) as t:
        for profile, done, what in expected:
            t.check(wait_until(done, 15.0), what, ascii(read(LOG)))
    return t.failures


def main():
    setup()
    try:
        failures = test_add_and_manage() + test_run() + test_other_kinds()
    finally:
        shutil.rmtree(WORK, ignore_errors=True)
    print('custom agents: %d failed' % failures)
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
