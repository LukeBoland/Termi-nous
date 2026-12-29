# Git Bash

The Git Bash plugin adds a *Git Bash* tab to Termi-nous, with sessions of Git for Windows' bash, and a way to open one as administrator.

New to it? Its [help](../../plugins/gitbash/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is `gitbash.dll`, in the `plugins` folder next to `Termi-nous.exe`, and appears in **Settings > Plugins** as *Git Bash* (version 1.0). It has no settings of its own.

## Requirements

[Git for Windows](https://gitforwindows.org/), installed in one of the two places its installer uses:

| Where | Found as | Can run as administrator |
|---|---|---|
| For everyone: `%ProgramFiles%\Git\bin\bash.exe` | *Git Bash* | Yes |
| For you only: `%LOCALAPPDATA%\Programs\Git\bin\bash.exe` | *Git Bash* when it is the only one, otherwise *Git Bash (for this user)* | No |

Git for Windows in any other folder (such as under `%ProgramFiles(x86)%`, Scoop, or a folder you chose) isn't found; add it as a custom profile in settings.json instead.

The plugin looks when it loads, when settings.json is read again, and with *Rescan Git Bash* on its Settings page. Installing Git for Windows while Termi-nous runs needs one of those before the tab sees it.

## Using it

Open the *Git Bash* tab's menu (click the tab, or press its `Ctrl+Alt+F1` to `F12` key). It lists:

- ***+ New Git Bash*** for each install found. The session runs `"<path>\bash.exe" --login -i`, as a login shell, so `~/.bash_profile` and `~/.bashrc` run.
- ***+ New Git Bash (Administrator)***, for the install under Program Files. Windows asks for approval, depending on its User Account Control settings, and the session is marked **ADMIN** in the menu and the pane's header.
- Your open Git Bash sessions, as for any tab.

When Git for Windows isn't found, the menu says *Git for Windows is not installed*.

Find Files' *Insert path* puts paths into Git Bash sessions in its own form (`/c/work` for `C:\work`).

Termi-nous adds its [shell integration](../using.md#shell-integration-and-folding-output) (folding output, exit statuses, going from command to command) to PowerShell and Command Prompt only. In Git Bash those work if your prompt sends the same marks (OSC 133) itself, as Oh My Posh and Starship can.

### As administrator

Termi-nous stays unelevated. An administrator session is run by a hidden elevated copy of Termi-nous, which finds bash itself, in `Program Files\Git\bin\bash.exe`, and runs it with `--login -i`. The plugin only asks for it by name; it can't choose what runs elevated. Only the install under Program Files is offered. If Termi-nous itself is running as administrator, the session simply starts as an ordinary one, already elevated. Administrator sessions come back as ordinary ones after a restart. See [Administrator shells](../using.md#administrator-shells) for what to know before relying on this.

## Windows and dialogs

The plugin has no windows or dialogs.

## Commands and shortcuts

| Command palette | Command name (for `keybindings`) | Default shortcut | What it does |
|---|---|---|---|
| *New Git Bash as Administrator* | `gitbash.admin` | `Ctrl+Shift+G` | Opens Git Bash from Program Files as administrator |

The shortcut works while the terminal is shown. Change it under **Settings > Shortcuts**, or in `keybindings` in `settings.json`: `"gitbash.admin": "ctrl+alt+g"`, or `"none"` for no shortcut.

## Settings

The plugin has no key in settings.json.

### Its page in Settings

The *Git Bash* page (`Ctrl+Alt+Space`, then *Git Bash* on the left) says *Auto-discovers Git for Windows bash.exe installations under Program Files and LocalAppData.* and *Program Files installations can also be launched elevated as Administrator.* Its rows:

| Row | Shows |
|---|---|
| *Detected Git Bash installs* | How many were found (0, 1 or 2) |
| *Git Bash*, *Git Bash (for this user)* | Each one's command line, with *(elevatable)* after the one that can run as administrator |
| *Admin shortcut* | The shortcut for *New Git Bash as Administrator*, as set in `keybindings` (*Ctrl+Shift+G* unless changed; *None* if removed) |

Its button, ***Rescan Git Bash***, looks for Git for Windows again and updates the tab.

## Files and programs

- **Looks for** `%ProgramFiles%\Git\bin\bash.exe` and `%LOCALAPPDATA%\Programs\Git\bin\bash.exe`.
- **Runs** `bash.exe --login -i` in a terminal session, like any shell.
- It reads and writes no files and nothing in settings.json, and runs nothing in the background.

## Security

- **Administrator sessions** are never started by the plugin itself. It asks Termi-nous for "Git Bash as administrator", and Termi-nous's elevated helper decides what that is (`Program Files\Git\bin\bash.exe`, from Windows' own Program Files folder) and checks the request. A per-user install is never run as administrator.
- **Your `~/.bashrc` and `~/.bash_profile`** run with administrator rights in an administrator session, as in any elevated shell.

## Unloading

Untick *Git Bash* in **Settings > Plugins** to unload it. It can always unload at once, as it runs nothing itself. The tab, its menu, the command and the Settings page go; Git Bash sessions already open keep running, including administrator ones.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| Message | What it means and what to do |
|---|---|
| *Git for Windows is not installed* (in the menu) | Neither folder has `bash.exe`. Install Git for Windows, then *Rescan Git Bash* on the plugin's Settings page (or restart Termi-nous) |
| *Git for Windows isn't installed under Program Files, where it can run as administrator.* | `Ctrl+Shift+G` (*New Git Bash as Administrator*) needs the install for everyone. Install Git for Windows for all users, or use an ordinary Git Bash session |
| No *(Administrator)* row in the menu | Only the install under Program Files offers one |

## Limitations

- **Only the two usual folders** are looked in; Git for Windows elsewhere isn't found.
- **Untested** (see [remaining_tests.MD](../../remaining_tests.MD)): Windows' approval prompt for administrator shells, as the development PC has User Account Control turned off. No test covers a per-user install of Git for Windows.

## For developers

### Source files

| File | Its job |
|---|---|
| [GitBashPlugin.cpp](../../plugins/gitbash/GitBashPlugin.cpp) | The whole plugin: finding the installs (`Discover`), the *Git Bash* section and its profiles (the Program Files one marked `TN_ELEVATED_GIT_BASH`, so that Termi-nous offers it as administrator), the `admin` command (`OpenProfileElevated`), and the Settings page (`GetSettingsTab`, `RunSettingsAction`) |
| [gitbash.vcxproj](../../plugins/gitbash/gitbash.vcxproj) | The Visual Studio project. In CMake, `plugin_gitbash` builds the DLL |

What runs as administrator is decided by Termi-nous, not the plugin: see `kShells` in [../../src/Elevated.cpp](../../src/Elevated.cpp).

### Tests

- **Unit tests** in [../../tests/core_tests.cpp](../../tests/core_tests.cpp): `TestSections` (a `bash.exe --login -i` command line belongs to the *Git Bash* section), `TestHiddenSections` (hiding the *Git Bash* tab) and `TestShellPaths` (paths for Git Bash, such as `/c/work`).
- **Live tests:** [../../tests/live_everything_test.py](../../tests/live_everything_test.py) inserts a path into a Git Bash session and checks bash finds the file. [../../tests/live_gitbash_shortcut_row_test.py](../../tests/live_gitbash_shortcut_row_test.py) checks the Settings page's *Admin shortcut* row. Administrator shells, Git Bash among them, and Git Bash sessions surviving the plugin being unloaded, were tested in the running program (see `progress.MD` (kept locally, not in the repository)).
- **Plugin contract tests** ([../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp)) load `gitbash.dll` against a stand-in host, call each function with null pointers, small buffers and unknown ids, and check for leaks over repeated loading and unloading.

## License

Copyright © 2026 Luke Boland. The Git Bash plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/gitbash/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [Python](python.md): the other plugin that starts programs found on the PC
- [AI Agents](agents.md): coding agents, some of which need Git Bash
- [Administrator shells](../using.md#administrator-shells): how they work, and what to know first
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
