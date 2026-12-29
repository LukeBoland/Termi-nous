# Python

The Python plugin adds a *Python* tab to Termi-nous, listing every version of Python installed on the PC. Choosing one opens Python's interactive prompt (`>>>`) in that version. It finds Pythons in Windows by itself, and in WSL when you ask.

New to it? Its [help](../../plugins/python/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is `python.dll`, in the `plugins` folder next to `Termi-nous.exe`, and appears in **Settings > Plugins** as *Python* (version 1.0). Its only setting is what it found in WSL.

## Requirements

At least one Python, installed in any of the ways below. Nothing else is needed: the plugin reads the registry and looks in folders, and doesn't run Python to find it.

## Using it

Open the *Python* tab's menu (click the tab, or press its `Ctrl+Alt+F1` to `F12` key). It lists:

- ***+ New Python 3.12.10 (Microsoft Store)*** and the like, one for each Python found: newest version first, the Pythons in Windows before those in WSL. Each opens Python's interactive prompt in a new session, named *Python 3.12* (or *Python 3.14 (Ubuntu)* for WSL).
- Your open Python sessions, as for any tab.
- ***Look for Python in WSL*** at the end (*Looking for Python in WSL...* while it looks).

When no Python is found, the menu says *No Python found. Install one from python.org or the Microsoft Store.*

The list is made again each time the menu opens, so a Python installed or removed while Termi-nous runs is shown at once.

### What it finds in Windows

| Kind | Where it looks | Shown as |
|---|---|---|
| python.org's installer | The registry, as [PEP 514](https://peps.python.org/pep-0514/) says (`Software\Python\PythonCore`, for you and for everyone, 64-bit and 32-bit) | *Python 3.13.1* |
| The Microsoft Store's | The same registry entries; started through its alias in `%LOCALAPPDATA%\Microsoft\WindowsApps`, as the Store's own files can't be run directly | *Python 3.12.10 (Microsoft Store)* |
| Others that register themselves | Other companies under `Software\Python`, such as Anaconda (`ContinuumAnalytics`) and uv (`Astral`) | *Python 3.11.5 (Anaconda)* |
| conda environments | `~\.conda\environments.txt`, `anaconda3`, `miniconda3`, `miniforge3` and `mambaforge` in your user folder, `%LOCALAPPDATA%`, `%ProgramData%` and `C:\`, and each one's `envs` folder | *Python 3.10.11 (conda: Whisper)*, *(conda: base)* for the install itself |
| pyenv-win | `%PYENV%\versions`, or `~\.pyenv\pyenv-win\versions` | *Python 3.12.10 (pyenv)* |
| uv's Pythons | `%UV_PYTHON_INSTALL_DIR%`, or `%APPDATA%\uv\python` | *Python 3.12.10 (uv)* |
| The Python install manager | `%LOCALAPPDATA%\Python` (not its `bin` folder of aliases) | *Python 3.14.0 (Python install manager)* |
| Scoop | `apps\python*\current` under `%SCOOP%`, `~\scoop`, `%SCOOP_GLOBAL%` and `%ProgramData%\scoop` | *Python 3.13.1 (Scoop)* |
| On the PATH | `python.exe` in each folder of the PATH: Termi-nous's own, and yours and the system's as the registry has them now. The Store's aliases and shims (folders named `shims`) are skipped, as what they start is found above | *Python 3.12.1 (on PATH)* |

Each is listed once, by its `python.exe`; conda's entry wins over Anaconda's registered one. One is only listed if its `python.exe` is there: a registry entry or folder left behind by an uninstall, or a conda environment whose folder was deleted, isn't shown.

**The version** shown is the one in `python.exe`'s version information. Where that can't be read, it comes from the registry, conda's record of what it installed (`conda-meta\python-*.json`), the folder's name (pyenv and uv), or `python3XY.dll` beside it (*3.12*). A 32-bit Python says *(32-bit)*, and a free-threaded one (`python3.13t.exe`) *(free-threaded)*. Two that would have the same name are told apart by their folder, such as *[C:\tools\py]*.

**conda environments** start with their folders first on the PATH, as `conda activate` puts them (the environment, `Library\mingw-w64\bin`, `Library\usr\bin`, `Library\bin`, `Scripts` and `bin`), with `CONDA_PREFIX` and `CONDA_DEFAULT_ENV` set. So packages that need their DLLs, such as `ssl`, `numpy` or `torch`, load. This goes through `cmd.exe /d /s /c "set ... && "<env>\python.exe""`, and works even if conda itself was removed. An environment whose folder has a character `cmd.exe` would read specially (`"`, `%`, `^`, `&`, `|`, `<`, `>`, `!`) starts as a plain Python instead.

The icon beside each is its own: `DLLs\py.ico` from python.org's and conda's, the Store package's picture, or IDLE's icon.

### Pythons in WSL

Choose *Look for Python in WSL* in the tab's menu, the command palette, or the plugin's Settings page. A banner says *Looking for Python in N WSL distributions...*, and the plugin runs this in each distribution (Docker Desktop's left out), one at a time, giving each up to 60 seconds:

```
wsl.exe -d <distribution> -- sh -lc '<probe>'
```

The probe looks at `/usr/bin/python3.*`, `/usr/local/bin/python3.*`, `/usr/bin/python3`, `/usr/local/bin/python3`, `~/.pyenv/versions/*/bin/python3`, `~/.local/share/uv/python/*/bin/python3`, and `bin/python3` in `~/miniconda3`, `~/anaconda3`, `~/miniforge3` and `/opt/conda`. It runs each with `-V` for its version, and lists each program once, so `python3` (usually a link to `python3.12`) isn't shown again. It skips `-config`, `-dbg` and `m` builds. It doesn't look in folders on the PATH, so a Windows Python under `/mnt/c` isn't counted.

When it has finished, a banner says *Found 2 Pythons in WSL* (and which distribution didn't answer, if one didn't). What was found is kept in settings.json (see [Settings](#settings)), so WSL isn't started again to show the list. Look again after installing or removing a Python there. A distribution where none was found is removed from the list.

A WSL Python starts with `wsl.exe -d <distribution> --cd ~ -- <path>`, in your home folder there. Starting it starts the distribution if it isn't running.

## Windows and dialogs

The plugin has no windows of its own. What it finds is listed on its page in Settings (see [Its page in Settings](#its-page-in-settings)).

## Commands and shortcuts

| Command (command palette) | Default shortcut | What it does |
|---|---|---|
| *Look for Python in WSL* | none | Looks for Python in each WSL distribution, as above. |

A shortcut can be given to it under **Settings > Shortcuts**, or in `keybindings` in `settings.json`, as `python.scanWsl`. The tab's own `Ctrl+Alt+F1` to `F12` key opens its menu.

## Settings

```json
"python": {
  "wsl": {
    "Ubuntu": [ { "version": "3.14.4", "path": "/usr/bin/python3.14" } ],
    "FedoraLinux-45": [ { "version": "3.15.0", "path": "/usr/bin/python3.15" } ]
  }
}
```

| Key | Type | Default | What it is |
|---|---|---|---|
| `python.wsl` | object | none | The Pythons found in WSL, by distribution: each one's `version` and `path`. Written by *Look for Python in WSL*. You can edit it by hand (then *Reload settings.json*), but an entry is only used if its distribution is still installed, its name has only letters, digits, `.`, `_` and `-` (at most 64), its path starts with `/` and has only letters, digits and `/._+-` (at most 200, no `..`), and its version reads as one. At most 64 distributions and 64 Pythons in each. |

Other keys under `python` are kept as they are.

### Its page in Settings

The *Python* page shows:

| Row | Value |
|---|---|
| *Pythons found* | How many |
| Each Python's name | The command line it starts with |

and two buttons: *Look again in Windows* (the list made again now, as opening the menu does) and *Look for Python in WSL*.

## Files and programs

| What | When | Why |
|---|---|---|
| The registry: `HKCU`/`HKLM\Software\Python` (both views), the user's and system's `Path`, and `HKCU\Software\Microsoft\Windows\CurrentVersion\Lxss` | Each time it looks | To find registered Pythons, the PATH, and the WSL distributions |
| `~\.conda\environments.txt`, and the folders above | Each time it looks | To find conda environments and other Pythons |
| Each `python.exe` | Each time it looks | Its version information, and whether it is 32-bit (from its first 1 KB) |
| `wsl.exe` and `sh` in each distribution | *Look for Python in WSL* | To find Pythons there |
| `python.exe`, `cmd.exe` (conda) or `wsl.exe` | When you open a session | To start the prompt |

It writes only `python.wsl` in settings.json.

## Security

- **Nothing is run to find Pythons in Windows.** Versions come from files and the registry, so a planted `python.exe` on the PATH isn't started by looking. It is only started if you choose it from the menu, as typing `python` in a shell would start it.
- **WSL's answers are checked:** a distribution's name and each path must be in the safe forms above before they go on a `wsl.exe` command line. Anything else in the answer, such as a login greeting, is ignored. The same checks are made on what is read back from settings.json, so a hand-edited `python.wsl` can't add anything to a command line. These are fuzz-tested (see [Tests](#tests)).
- **conda's command line** is made only from folder names without the characters `cmd.exe` reads specially. Otherwise the plain `python.exe` is started.
- **Looking in WSL is a background job:** each `wsl.exe` runs without a window, in a job object that is ended if the plugin unloads, and is given up after 60 seconds.

## Unloading

Untick *Python* in **Settings > Plugins** to unload it at once: its tab, menu rows and command go. A WSL search still running is stopped (its `wsl.exe` ended). Python sessions already open keep running, as they are Python's own. Tick it again to load it; what was found in WSL is read back from settings.json.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| What you see | What it means | What to do |
|---|---|---|
| *No Python found.* in the menu | None of the places above has a `python.exe`. | Install Python, or put the folder with your `python.exe` on the PATH. |
| A Python you have isn't listed | It is somewhere the plugin doesn't look, such as a project's virtual environment. | Add its folder to the PATH, or add a profile for it in settings.json. |
| A version shows as *Python 3.12* or without a version | Its `python.exe` has no version information, so it comes from `python312.dll` or isn't known. | Nothing to do: it still starts. |
| A conda environment fails to import a package with *DLL load failed* | Its folder has a character `cmd.exe` reads specially, so it started without its PATH. | Move or rename the environment, or start it from a shell with `conda activate`. |
| *... didn't answer* after looking in WSL | That distribution took over 60 seconds, or `wsl.exe` failed. | Start it once in its own tab (so it is set up), and look again. |
| A WSL Python still listed after removing it | The list is kept until you look again. | Choose *Look for Python in WSL*. |
| Ctrl+C does nothing in a Python session | Termi-nous was started by a program that ignores Ctrl+C. Termi-nous now turns Ctrl+C back on for its sessions when it starts; an older Termi-nous didn't. | Update Termi-nous. |

## Limitations

- **Virtual environments** (`venv`, Poetry, pipenv) aren't listed: there are too many, in project folders. Start them from a shell.
- **Only the interactive prompt:** a session is Python's `>>>` prompt, not a shell with that Python first on the PATH, and has no command-line flags of its own.
- **WSL** is only looked in when you ask, and only in the folders above. Python 2 in WSL isn't looked for.
- **Windows on ARM:** an x64 Python isn't marked as such; only 32-bit x86 ones are.
- **Not yet tested** (from [remaining_tests.MD](../../remaining_tests.MD)): python.org's installer, the Python install manager, pyenv-win, uv, Scoop and a Python only on the PATH, as none is installed on the test PC; 32-bit and free-threaded builds; a conda base install (the test PC's has been removed); a distribution that doesn't answer.

## For developers

### Source files

| File | Its job |
|---|---|
| [PythonPlugin.cpp](../../plugins/python/PythonPlugin.cpp) | The plugin: finding the Pythons in Windows (`FindRegistered`, `FindConda`, `FindManaged`, `FindOnPath`, with `Finder::Add` reading each one's version, bitness and icon), WSL (`Distros`, `ScanWsl` on a thread with a kill job, `ScanFinished` through a `plugin::Mailbox`), `python.wsl` in settings.json (`LoadSettings`, `SaveSettings`), and its `TnPlugin` table: the *Python* section, a profile for each Python, the menu row and command, and the Settings page. |
| [Pythons.h](../../plugins/python/Pythons.h), [Pythons.cpp](../../plugins/python/Pythons.cpp) | What needs no Windows calls: `CompareVersions`, `VersionIn`, `StoreFamily`, `IsDistroName`, `IsWslPath`, `WslProbeCommand` and `ParseWslProbe`, `ParseCondaEnvironments`, `CondaCommandLine`, `CommandLine`, and `Finish`, which names, orders and gives ids to what was found. |
| [python.vcxproj](../../plugins/python/python.vcxproj) | Builds `python.dll` in the Visual Studio solution. |
| [../../tools/make_python_icon.py](../../tools/make_python_icon.py) | Draws its icon (`src/icons/python.ico`): Python's `>>>` prompt on a blue tile. |

Profile ids are `win-` and a hash of the lower-cased path of `python.exe`, or `wsl-` and a hash of the distribution and path, so restored sessions find their Python again.

### Tests

- **Unit tests:** `TestPython` in [../../tests/core_tests.cpp](../../tests/core_tests.cpp): comparing versions, versions in text and folder names, the Store's family name, safe distribution names and paths (with `;`, `..`, spaces, `$()` and backticks refused), the WSL probe (no single quote in it) and its answer read back (a greeting, a repeat, unsafe paths and extra words left out), conda's list, conda's command line and the characters that make it fall back, the order and names of a mixed list, ids, and alike names told apart.
- **Fuzz target** `pythons` in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h), run by `robustness_tests`: the WSL answer, conda's list and versions, checking that a WSL command line is never more than `wsl.exe -d <name> --cd ~ -- <path>` with a safe name and path.
- **Live test:** [../../tests/live_python_test.py](../../tests/live_python_test.py), with the Pythons on the test PC. The Settings page lists the Store's Python 3.12.10 and the conda environment Whisper, and not a removed miniconda or an empty `Python311` folder. Each opened from the tab answers with its version; the conda one has `CONDA_PREFIX` set and imports `ssl`; Ctrl+C stops a running command and the prompt carries on. *Look for Python in WSL* finds Python 3.14.4 in Ubuntu and 3.15.0 in FedoraLinux-45, keeps them in settings.json, and the Ubuntu one opened from the tab answers. The distributions it started are stopped again.

## License

Copyright © 2026 Luke Boland. The Python plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/python/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [Git Bash](gitbash.md): another shell found on the PC
- [Output Inspector](inspector.md): lays out the values Python prints
- [AI Agents](agents.md): coding agents
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
