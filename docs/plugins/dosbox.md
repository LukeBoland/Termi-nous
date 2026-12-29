# DOSBox

The DOSBox plugin adds a *DOSBox* tab to Termi-nous. It offers each of DOSBox Staging, DOSBox-X and the original DOSBox that it finds installed, and the games you have saved. Starting one mounts a folder as `C:` and, for a saved game, runs the DOS commands that start it. DOSBox's window is shown in the session's pane in place of a terminal, and can be popped out into a window of its own and put back.

New to it? Its [help](../../plugins/dosbox/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is the plugin `dosbox.dll`, listed as *DOSBox* in **Settings > Plugins**. It adds the *DOSBox* tab (with *Add a game...* in its menu), the command *Add a DOSBox Game...*, a page in Settings, and the `dosbox` key in `settings.json`.

## Requirements

- Termi-nous with `dosbox.dll` in its `plugins` folder, loaded (ticked in **Settings > Plugins**).
- At least one of DOSBox Staging, DOSBox-X or DOSBox (0.74). The plugin looks for them in this order, and uses the first copy of each it finds:

| DOSBox | Looked for at |
|---|---|
| DOSBox Staging | `%LOCALAPPDATA%\Programs\DOSBox Staging\dosbox.exe`, `%ProgramFiles%\DOSBox Staging\dosbox.exe`, `%ProgramFiles%\DOSBox-Staging\dosbox.exe` |
| DOSBox-X | `%ProgramFiles%\DOSBox-X\dosbox-x.exe`, `%SystemDrive%\DOSBox-X\dosbox-x.exe`, `%LOCALAPPDATA%\Programs\DOSBox-X\dosbox-x.exe` |
| DOSBox | `%ProgramFiles(x86)%\DOSBox-0.74-3\DOSBox.exe`, `%ProgramFiles(x86)%\DOSBox-0.74\DOSBox.exe`, `%ProgramFiles%\DOSBox-0.74-3\DOSBox.exe` |

  Then in Windows' list of installed programs (for all users and for you, 64- and 32-bit): an entry whose name has `DOSBox` in it is taken as DOSBox Staging if the name has `Staging`, DOSBox-X if it has `DOSBox-X`, and DOSBox otherwise, using the program its icon points to, if that is a `dosbox*.exe` (any program can add an entry to that list, so nothing else is run). Last, `dosbox-x.exe` and `dosbox.exe` on the `PATH` (as DOSBox-X and DOSBox).

- A copy that is in none of these places can be named in `settings.json` under `emulators` (see [Settings](#settings)).

With none found, the *DOSBox* tab says *DOSBox, DOSBox-X and DOSBox Staging aren't installed*.

## Using it

### Starting DOSBox with a folder as C:

1. Open the *DOSBox* tab. It lists each DOSBox found (such as *DOSBox Staging*), and your saved games.
2. Choose a DOSBox. It asks which folder to mount as `C:`:
   - the folder of the session you are in (marked *current*), shown as *C:\Games as C:* (a WSL session's folder is turned into its Windows path);
   - your recent folders (marked *recent*), up to eight, the latest first;
   - *Choose a folder...*, which asks for one (*The folder to mount as C:*).
3. A new session opens with DOSBox in its pane, `C:` mounted and made the current drive, at the DOS prompt.

The folder chosen goes to the top of the recent folders, saved under `recentFolders`.

### Saved games

A saved game starts in one step from the tab, with its own folder as `C:` and its commands run.

- *Add a game...* in the *DOSBox* tab's menu, *Add a DOSBox Game...* in the command palette, or *Add DOSBox Game...* on the plugin's Settings page opens [Add a DOSBox Game](#add-a-dosbox-game).
- Games can also be written in `settings.json`, with a DOSBox configuration file, more drives (a folder, a folder as a CD-ROM, or a CD image), a DOSBox of their own, and `exitAfter` (see [Settings](#settings)).

Saved games are shown in the tab only while at least one DOSBox is found. A game with no `emulator` uses the first DOSBox in the list: the ones named under `emulators` first, then Staging, DOSBox-X and DOSBox, as found.

When a game starts, DOSBox is given, in order: the game's configuration file (`-conf`), then commands that mount its folder as `C:`, mount its other drives, change to `C:`, run its commands one after another, and, with `exitAfter`, `exit`, which closes DOSBox when the last command ends.

### DOSBox in its pane

DOSBox's window is shown in its pane, in place of a terminal. While it starts, the pane says *Starting DOSBox Staging with C:\Games as C:...* and *If its window is popped out, press Enter here to bring it to the front.* Once its window appears, Termi-nous puts it in the pane, where it follows the pane's size, hides with its tab, and has the keyboard while its pane is the active one. Termi-nous's global shortcuts, such as `Ctrl+Alt+~` and `Ctrl+Alt+F1` to `F12`, still work while it does.

- **Popping out:** *Pop Out or Put Back the Window in This Pane* in the command palette (part of Termi-nous) makes it a window of its own, for full screen with `Alt+Enter` for example, and puts it back. While it is popped out, `Enter` in the pane brings it to the front.
- **DOSBox Staging** starts hidden, so its window shows nowhere but the pane.
- **DOSBox-X** and the original **DOSBox** can't start hidden: they start over Termi-nous's window and move into the pane a moment later. DOSBox-X is told to draw through OpenGL (`-set "sdl output=opengl"`) so that it fills the pane, and not to ask for a working folder on its first run (`-nopromptfolder`).
- **The original DOSBox** is told to draw through OpenGL at about the pane's size when it starts; it doesn't follow later changes of size. It still reads your own `%LOCALAPPDATA%\DOSBox\dosbox-0.74-3.conf` first, then the game's configuration file, then a small `fit.conf` that changes only how it draws. It starts in `%TEMP%\Termi-nous DOSBox`, so its `stdout.txt` and `stderr.txt` go there rather than into the game's folder. It runs with SDL's `windib` driver (unless `SDL_VIDEODRIVER` is set), as its usual DirectInput keyboard doesn't reach a window inside another.
- If no window has appeared after 20 seconds, it is left as a window of its own.

DOSBox Staging and the original DOSBox are started without a console window beside them (`--noconsole`, `-noconsole`).

### Running in a window of its own

With `"embed": false` under `dosbox` (or *Disable Pane Embed* on the Settings page), DOSBox runs in its own window, tied to its tab. The pane says *DOSBox Staging is running in its own window, with C:\Games as C:.*, *Press Enter here to bring it to the front. Closing this tab closes it.* The change applies to sessions started after it.

### Ending

- Closing the tab (or pane) asks DOSBox to close; if it hasn't closed within two seconds, it is ended.
- When DOSBox closes (with `exit`, its window's close button, or `exitAfter`), the session ends, as any session does when its program exits.
- Closing Termi-nous closes every DOSBox it started.

## Windows and dialogs

### The DOSBox tab

| Item | What it does |
|---|---|
| *DOSBox Staging*, *DOSBox-X*, *DOSBox*, or a name from `emulators` | Starts that DOSBox, asking for the folder to mount as `C:`. |
| A saved game's name | Starts the game with its own DOSBox, folder, drives and commands. |
| *Add a game...* | Opens [Add a DOSBox Game](#add-a-dosbox-game). |

Each has the joystick icon and the tab's brown colour. The session is named after the DOSBox or game.

### The folder choice

When you start a DOSBox (not a saved game), a list asks which folder becomes `C:`: *&lt;folder&gt; as C:* for the current session's folder (badge *current*) and each recent folder (badge *recent*), only those that still exist, then *Choose a folder...*.

### Add a DOSBox Game

| Field | What to enter |
|---|---|
| *Folder (C:)* | The game's folder, mounted as `C:`. *Browse...* asks for it (*The game's folder, which becomes C:*), and fills *Name* with the folder's name if *Name* is empty. |
| *Name* | The name shown in the tab. It must not be used by another saved game. |
| *Start with* | DOS commands run on `C:`, separated by semicolons, such as `KEEN1`, or `CD GAME; SETUP`. Leave it empty for a DOS prompt. |
| *Close DOSBox when they end* | Sets `exitAfter`: DOSBox closes when the last command ends. |

*Add* saves the game under `games` in `settings.json` and adds it to the tab; *Cancel* closes without saving. *Add* refuses, with a message, a missing name or folder, a folder that isn't there, a path or command with a double quote or a control character in it, and a name already saved. A game saved this way uses the default DOSBox and no configuration file or other drives; add those in `settings.json` if you need them.

## Commands and shortcuts

| Command (command palette) | Default shortcut | What it does |
|---|---|---|
| *Add a DOSBox Game...* | none | Opens [Add a DOSBox Game](#add-a-dosbox-game). |
| *Pop Out or Put Back the Window in This Pane* (Termi-nous's own) | none | Makes DOSBox's window a window of its own, or puts it back in its pane. |

The plugin's command can be given a shortcut in `keybindings` in `settings.json`, as `dosbox.addGame`. You can also do it under **Settings > Shortcuts**.

Inside the pane:

| Key | What it does |
|---|---|
| `Enter` | While DOSBox's window is a window of its own (popped out, `embed` off, or not yet in the pane), brings it to the front. Other keys typed in the pane are ignored. |
| `Alt+Enter` | DOSBox's own full-screen key; use it once popped out. |

## Settings

Everything is under `dosbox` in `settings.json`:

| Field | Type | Default | Meaning |
|---|---|---|---|
| `embed` | boolean | `true` | Show DOSBox's window in its pane. `false` runs it in its own window, tied to its tab. |
| `emulators` | array of objects | none | DOSBox copies the plugin doesn't find by itself. They come first in the tab, so the first is the default for games. |
| `emulators[].id` | string | required | 1 to 40 letters, digits, `-` and `_`, used by no other entry. Games name it in `emulator`. Using `staging`, `x` or `dosbox` replaces the copy found of that kind, and gets that kind's arguments (see [DOSBox in its pane](#dosbox-in-its-pane)); any other id gets none of them. |
| `emulators[].name` | string | the `id` | The name shown in the tab. |
| `emulators[].path` | string | required | The DOSBox program. Environment variables such as `%USERPROFILE%` are expanded. It must exist, and must not hold a double quote or a control character. |
| `games` | array of objects | none | Saved games. |
| `games[].name` | string | required | The name shown in the tab; used by no other game. |
| `games[].folder` | string | required | Mounted as `C:`. Must exist when the game starts. |
| `games[].conf` | string | `""` | A DOSBox configuration file, given with `-conf`. |
| `games[].emulator` | string | `""` | `staging`, `x`, `dosbox` or an `id` from `emulators`; empty for the first DOSBox in the list. |
| `games[].mounts` | array of objects | none | More drives. |
| `games[].mounts[].drive` | string | required | One letter, not `C` (either case). |
| `games[].mounts[].path` | string | required | A folder, or for `iso` an image file. |
| `games[].mounts[].type` | string | `"dir"` | `dir` (a folder), `cdrom` (a folder as a CD-ROM drive) or `iso` (a CD image, mounted with `imgmount`). |
| `games[].commands` | array of strings | none | DOS commands run in order once `C:` is the current drive. None may be empty. |
| `games[].exitAfter` | boolean | `false` | Close DOSBox when the last command ends. |
| `recentFolders` | array of strings | none | Folders recently mounted as `C:`, the latest first, at most eight. Written by the plugin. |

No path (`folder`, `conf`, a mount's `path`, an emulator's `path`) and no command may hold a double quote or a control character. A game or emulator that breaks a rule is left out, and the first such problem is shown as a banner when the plugin loads or the settings change.

```jsonc
"dosbox": {
  "embed": true,
  "emulators": [{ "id": "portable", "name": "Portable DOSBox", "path": "D:\\Tools\\dosbox\\dosbox.exe" }],
  "games": [
    { "name": "Keen", "folder": "D:\\DOS\\KEEN", "commands": ["KEEN1"], "exitAfter": true },
    {
      "name": "Doom",
      "folder": "D:\\DOS\\DOOM",
      "conf": "D:\\DOS\\doom.conf",
      "emulator": "staging",
      "mounts": [{ "drive": "D", "path": "D:\\ISO\\doom.iso", "type": "iso" }],
      "commands": ["DOOM"]
    }
  ],
  "recentFolders": ["D:\\DOS\\OTHER"]
}
```

Use *Reload settings.json* in the command palette after editing the file by hand: the plugin then looks for DOSBox again and reads its settings.

### Its page in Settings

The *DOSBox* page says *Run DOSBox, DOSBox-X, and DOSBox Staging sessions embedded in Termi-nous panes with saved game configs.* and *Stored under "dosbox" in settings.json.* It shows:

| Row | Value |
|---|---|
| *Embed DOSBox in pane* | *Yes* or *No (separate window)* |
| *Detected emulators* | How many DOSBox copies are listed |
| *Emulator: &lt;name&gt;* | The path of each |
| *Saved games* | How many games are saved (and valid) |
| *Game: &lt;name&gt;* | The folder of each |

Buttons:

- *Add DOSBox Game...*: opens [Add a DOSBox Game](#add-a-dosbox-game).
- *Disable Pane Embed* / *Enable Pane Embed*: turns `embed` off or on, and saves it, keeping the rest of `dosbox`.
- *Rescan Emulators*: looks for DOSBox again (after installing one, for example), reads the ones named under `emulators` again, and updates the tab.

## Files and programs

- **Reads:** `settings.json` (through Termi-nous), key `dosbox`; Windows' list of installed programs (the `Uninstall` keys under `HKEY_LOCAL_MACHINE` and `HKEY_CURRENT_USER`); whether the programs above exist.
- **Writes:** `settings.json` (through Termi-nous): `recentFolders` each time a folder is chosen, `games` when a game is added, `embed` from the Settings page. Everything else under `dosbox` is kept as written. For the original DOSBox, the folder `%TEMP%\Termi-nous DOSBox` (where it writes its `stdout.txt` and `stderr.txt`) and, when it is shown in a pane, `fit.conf` in it, written again each time.
- **Starts:** the DOSBox chosen, with the arguments described above, in the folder mounted as `C:` (or `%TEMP%\Termi-nous DOSBox` for the original DOSBox). The environment variable `SDL_VIDEO_WINDOW_POS` is set for it, so its window first appears over Termi-nous's, and `SDL_VIDEODRIVER=windib` for the original DOSBox unless you have set `SDL_VIDEODRIVER`.

## Security

- **What runs:** only a DOSBox found in the places listed under [Requirements](#requirements), or a program you name under `emulators`. A DOSBox found through Windows' list of installed programs is the program that entry's icon points to, and only if its file name is `dosbox*.exe`, since any program can add an entry with `DOSBox` in its name.
- **Command lines:** a path or command can't hold a double quote or a control character, so it can't end DOSBox's `MOUNT` quoting or add arguments of its own; each argument is quoted as Windows programs read them back.
- **What DOSBox can reach:** the folder mounted as `C:` and any drives a game mounts. DOS commands run inside DOSBox, not in Windows.
- **Closing:** each DOSBox is in a Windows job that ends it when Termi-nous closes, so none is left running.
- **`settings.json`** is trusted: a game or emulator written there runs what it names.

## Unloading

Untick *DOSBox* in **Settings > Plugins** to unload it at once. Termi-nous closes the DOSBox sessions first; any DOSBox still running then is ended. The *DOSBox* tab, the *Add a DOSBox Game...* command and the Settings page go away. Saved games and recent folders stay in `settings.json`. Tick it again to load it; it looks for DOSBox again.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| What you see | What it means | What to do |
|---|---|---|
| The tab says *DOSBox, DOSBox-X and DOSBox Staging aren't installed* | None was found. | Install one, or name yours under `emulators`, then press *Rescan Emulators* (or *Reload settings.json*). |
| Banner *DOSBox emulator portable wasn't found at D:\...* | The `path` of an entry under `emulators` doesn't exist. | Fix the path. |
| Banner *DOSBox emulator X was skipped: its id must be a word of letters, digits, - and _* (or *its path is missing or can't be used*, *the id is used more than once*) | An entry under `emulators` breaks a rule. | Fix it in `settings.json`. |
| Banner *DOSBox game X was skipped: ...* (*it has no name*, *it has no folder*, *a path has characters that can't be used*, *the emulator must be "staging", "x", "dosbox" or the id of one in "emulators"*, *a command is empty or has characters that can't be used*, *a mount's drive must be one letter*, *C: is the game's own folder*, *a mount's path is missing or can't be used*, *a mount's type must be "dir", "cdrom" or "iso"*, *the name is used more than once*) | A saved game breaks a rule, and isn't shown. | Fix it in `settings.json`. Only the first problem is shown; the *Saved games* row on the Settings page counts those that are valid. |
| *The folder D:\... isn't there.* | The folder to mount as `C:` doesn't exist (moved, or a drive not connected). | Connect the drive, or fix the game's `folder`. |
| *DOSBox Staging couldn't be started.* | Windows couldn't start the program. | Check the program still exists; press *Rescan Emulators*. |
| *That DOSBox is no longer installed.* | The DOSBox chosen isn't found any more. | Press *Rescan Emulators*. |
| *No DOSBox is installed.* | A game with no `emulator` was started, and no DOSBox is listed. | Install one. |
| *The DOSBox this game names isn't installed.* | The game's `emulator` isn't found. | Install it, name it under `emulators`, or change the game's `emulator`. |
| *That game is no longer saved.* | The game was removed or renamed since the tab was shown. | Choose it again from the tab. |
| Message *That folder isn't there.* or *There is already a game called X.* in *Add a DOSBox Game* | The folder doesn't exist, or the name is taken. | Choose another folder or name. |
| Banner *The DOSBox settings couldn't be saved: ...* or *Could not save DOSBox settings: ...* | `settings.json` couldn't be written. | See the reason; check the file isn't read-only or open elsewhere. |
| DOSBox stays in a window of its own | `embed` is off, it was popped out, or its window wasn't found within 20 seconds. | Check *Embed DOSBox in pane*; use *Pop Out or Put Back the Window in This Pane*. |
| The original DOSBox's picture doesn't fill the pane after a resize | It draws at the pane's size when it starts only. | Start it again at the size you want, or pop it out. |
| The original DOSBox takes no keys | `SDL_VIDEODRIVER` is set to something other than `windib`. | Unset it, or set it to `windib`. |

## Limitations

- **The original DOSBox** keeps the size it started at, and only that `dosbox-0.74-3.conf` (under `%LOCALAPPDATA%\DOSBox`) is read as your own configuration when it is shown in a pane.
- **Add a DOSBox Game** saves a name, a folder, commands and `exitAfter` only; a configuration file, other drives and a DOSBox of its own are written in `settings.json`.
- **Commands and paths** can't hold double quotes.
- **One copy of each kind** is used: the first found of Staging, DOSBox-X and DOSBox (or the one named with that id under `emulators`).
- **Not yet tested** (from [remaining_tests.MD](../../remaining_tests.MD)): an emulator started in the session's folder and with *Choose a folder...*, and the folder remembered (a recent folder is tested); *Add a game...* and the game it saves; the plugin unloaded while DOSBox runs. In its pane: the keyboard going to it when its pane becomes the active one by `Alt`+arrow rather than a click; the mouse captured inside it; resizing its pane by dragging the divider; DOSBox-X's picture keeping its proportions (it stretches to the pane); full screen (`Alt+Enter`) once popped out; the panel sliding away and back with it in view (auto-hide on); a configuration file, CD images and folders as CD-ROM drives; two DOSBox panes side by side; DOSBox's audio.

## For developers

### Source files

| File | Its job |
|---|---|
| [DosBoxPlugin.cpp](../../plugins/dosbox/DosBoxPlugin.cpp) | The plugin: its `TnPlugin` table (`dosbox`); finding DOSBox (`FindEmulators`: install paths, the `Uninstall` keys, the `PATH`) and reading settings (`ReadSettings`, `SaveKey`); the *DOSBox* section and its profiles (`run:<id>` for each DOSBox, which asks for a folder through `Variants`/`VariantChosen`, and `game:<name>` for each game); `Start`, which builds the command line and environment, starts DOSBox suspended in a kill job, and gives the pane a session whose `Write` brings the window forward on `Enter` and whose `Close` asks it to close, then ends it; `LookForWindow` (a 150 ms timer, 20 s limit), which finds DOSBox's main window (`SDL_app`, or `SDLParent` in DOSBox-X) and hands it to the host's `EmbedWindow`; the *Add a DOSBox Game* dialog (`AddGameDialog`, `AddGame`); the command, `SettingsChanged`, `Unload`, and the Settings page (`GetSettingsTab`, `RunSettingsAction` with `addGame`, `toggleEmbed`, `rescan`). |
| [DosBox.h](../../plugins/dosbox/DosBox.h), [DosBox.cpp](../../plugins/dosbox/DosBox.cpp) | What needs no Windows: the `Game`, `Mount` and `CustomEmulator` types, `ParseGames` and `ParseEmulators` (the rules and warnings above), `IsEmulatorId`, `QuoteArgument` (Windows C runtime quoting) and `DosBoxArguments` (the `-conf` and `-c` arguments). |
| [dosbox.vcxproj](../../plugins/dosbox/dosbox.vcxproj) | Builds `dosbox.dll`. |

It uses [../FolderKit.h](../../plugins/FolderKit.h) for the session's folder as a Windows one and the recent folders list, and [../PluginKit.h](../../plugins/PluginKit.h) for settings, banners, the folder picker and `MakeKillJob`. Showing a window in a pane and popping it out are Termi-nous's own (the host's `EmbedWindow`, and `togglePopOut` in [../../src/AppWindow.cpp](../../src/AppWindow.cpp)).

### Tests

- **Unit tests:** `TestDosBox` in [../../tests/core_tests.cpp](../../tests/core_tests.cpp): `QuoteArgument`; `DosBoxArguments` with a folder alone, and with a configuration file, an image and a CD-ROM folder, two commands and `exit`; `ParseGames` with eight games, five of them refused (a name used twice, no folder, a bad emulator id, a mount on `C:`, a command with a quote), a lower-case drive letter made upper case; `ParseEmulators` with five entries, three refused (no path, a bad id, an id used twice), and a name taken from the id.
- **Fuzz target** `settings-more` in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h) runs `ParseEmulators` and `ParseGames` on `dosbox` from fuzzed settings, run by `robustness_tests` and [../../tests/run_fuzz.py](../../tests/run_fuzz.py).
- **Stand-in:** [../../tests/fake_dosbox.cpp](../../tests/fake_dosbox.cpp) builds a program that writes the arguments it was given and the folder it started in to the file named by `TN_FAKE_DOSBOX_LOG`, opens a window on the monitor named by `TN_FAKE_DOSBOX_MONITOR`, and writes `closed` when asked to close; name it under `emulators` to test the plugin where DOSBox isn't installed.
- **Live tests:** there is no live test script for this plugin. `progress.MD` (kept locally, not in the repository) records what was tested by hand in the running program with DOSBox Staging 0.83.1, DOSBox-X 2026.12.01 and DOSBox 0.74-3: each found; a saved game's folder (with a space in its name) as `C:` and its command run; the window in the pane at the pane's size, on Termi-nous's monitor only; popped out and put back; hidden with its tab; closing the tab closing it; `exitAfter` ending the session; a recent folder as `C:`; two side by side in a split tab; a pane zoomed; keys typed into each after a click, and `Ctrl+Alt+F1` working while DOSBox has the keyboard; with the stand-in and `"embed": false`, `Enter` bringing its window forward.

## License

Copyright © 2026 Luke Boland. The DOSBox plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/dosbox/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [Serial](serial.md): real serial ports, for old hardware
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
