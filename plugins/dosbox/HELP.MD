# DOSBox: help

How to use each part of the DOSBox plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/dosbox.md) has the full details.

## What it's good for

- Old DOS games, one click each, with their CD images mounted.
- DOS programs you still need: an old compiler, a device's setup program, a database from years ago.
- Trying a batch file or program safely, in a folder of its own.

You need DOSBox Staging, DOSBox-X or DOSBox installed. DOSBox Staging fits a pane best.

## How to use each function

| To do this | Do this |
|---|---|
| Open a DOS prompt | Open the *DOSBox* tab's menu, choose a DOSBox, then the folder to be `C:`. |
| Save a game | *Add a game...* in the tab's menu, or *Add a DOSBox Game...* in the command palette: its folder, a name, and the commands that start it. |
| Start a saved game | Choose it in the tab's menu. |
| Play full screen | *Pop Out or Put Back the Window in This Pane*, then `Alt+Enter`. |
| Find a popped-out window | Press `Enter` in its pane. |
| Finish | Type `exit`, or close the tab. |
| Add a CD, a configuration file or another DOSBox to a game | Edit the game in `settings.json`, below, then *Reload settings.json*. |

## Settings: correct and incorrect values

Everything is under `dosbox` in `settings.json`.

### Each game (*Add a DOSBox Game...*, or `games`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* / `name` | `Keen` | a name already used, empty | Required and unique. |
| *Folder (C:)* / `folder` | `D:\DOS\KEEN` | `D:\DOS\KEEN\KEEN1.EXE`, a folder that isn't there | The folder, not the program. In `settings.json`, write each `\` twice. |
| *Start with* | `KEEN1`, or `CD GAME; SETUP` | `D:\DOS\KEEN\KEEN1.EXE` | DOS commands as typed at `C:\>`. Semicolons separate them. |
| `commands` | `["CD GAME", "SETUP"]` | `"CD GAME; SETUP"` | In `settings.json` it is a list, one command each. |
| *Close DOSBox when they end* / `exitAfter` | `true`, `false` | `true` for a command whose output you want to read | The window closes at once. |
| `conf` | `"D:\\DOS\\doom.conf"` | the settings themselves | The path of a DOSBox configuration file. |
| `emulator` | `"staging"`, `"x"`, `"dosbox"`, an `id` from `emulators` | `"DOSBox Staging"` | The short id. Left out, the first DOSBox in the menu is used. |
| `mounts`: `drive` | `"D"` | `"C"`, `"D:"` | One letter. `C` is the game's folder. |
| `mounts`: `type` | `"dir"`, `"cdrom"`, `"iso"` | `"cd"` | A folder, a folder as a CD, or a CD image. |
| `mounts`: `path` | `"D:\\ISO\\doom.iso"` with `"iso"` | an image with `"dir"` | It must match the type. |

### Each DOSBox of your own (`emulators`), and the rest

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `id` | `"portable"` | `"my dosbox"`, one used twice | Letters, digits, `-` and `_`, up to 40. |
| `path` | `"D:\\Tools\\dosbox\\dosbox.exe"`, `"%USERPROFILE%\\dosbox\\dosbox.exe"` | the folder; a path with `"` in it | The program itself, and it must be there. |
| `embed` | `true` (in the pane), `false` (its own window) | `"no"` | It applies to sessions started afterwards. |

`recentFolders` is written for you.

```json
"dosbox": {
  "games": [
    { "name": "Keen", "folder": "D:\\DOS\\KEEN", "commands": ["KEEN1"], "exitAfter": true },
    { "name": "Doom", "folder": "D:\\DOS\\DOOM", "emulator": "staging",
      "mounts": [ { "drive": "D", "path": "D:\\ISO\\doom.iso", "type": "iso" } ], "commands": ["DOOM"] }
  ]
}
```

## If something goes wrong

| What you see | What to do |
|---|---|
| *DOSBox, DOSBox-X and DOSBox Staging aren't installed* | Install one, or name your copy under `emulators`. Then *Reload settings.json*. |
| A saved game isn't in the menu | Its entry breaks a rule above; a banner said which when the settings were read. |
| `Illegal command` in DOSBox | The program isn't in the current folder. Put `CD` and its folder first. |
| A game can't find its CD | Mount it under `mounts`, as the drive the game was set up with. |
| The window is outside the pane | It didn't appear within 20 seconds. *Pop Out or Put Back the Window in This Pane* puts it in. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
