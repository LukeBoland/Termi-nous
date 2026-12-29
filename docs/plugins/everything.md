# Everything Search

Everything Search makes Termi-nous's *Find Files* window (`Ctrl+Shift+J`) search every drive with [Everything](https://www.voidtools.com/) by voidtools, while Everything is running. Results come back as you type, from Everything's own index, in Everything's own search syntax. When Everything isn't running, or you turn the plugin's search off, *Find Files* uses its built-in search (Windows Search and a scan of the active session's folder), as it does without the plugin.

New to it? Its [help](../../plugins/everything/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is the plugin `everything.dll`, listed as *Everything Search* in **Settings > Plugins**. It adds no tab and no window of its own: it answers *Find Files*, adds the command *Start Everything* to the command palette, and has a page in Settings.

## Requirements

- Termi-nous with `everything.dll` in its `plugins` folder, loaded (ticked in **Settings > Plugins**).
- [Everything](https://www.voidtools.com/), installed and running. The plugin talks to it through Everything's IPC, which needs nothing but Everything itself running in your Windows session (no HTTP or ETP server, no SDK DLL).
- For *Start Everything* to find it, Everything installed in one of:
  - `%ProgramFiles%\Everything\Everything.exe`
  - `%ProgramFiles(x86)%\Everything\Everything.exe`
  - `%ProgramFiles%\Everything 1.5a\Everything64.exe`

Everything installed elsewhere, or a portable copy, still answers searches while it runs; only *Start Everything* and the *Installed executable* row can't find it.

## Using it

1. Start Everything (or choose *Start Everything* in the command palette).
2. Press `Ctrl+Shift+J` for *Find Files*. Its search box says *Search all drives with Everything (\* ? ext: folder: file:)...*, and with nothing typed the line under it says *Search provider: Everything — type part of a name to search all drives (\* ? ext: folder: file: work).*
3. Type part of a name. What you type goes to Everything as it is, so all of Everything's search syntax works: several words, `"quoted phrases"`, `*` and `?`, `ext:`, `folder:`, `file:`, `path:`, `size:`, `!` to leave out, and the rest.
4. The results list up to 200 files and folders (folders end in `\`), with the folder each is in. The status line says, for example, *12 matches (Everything).*, *Nothing matches (Everything).*, or *The first 200 matches (Everything). Type more to narrow them down.*

What you can do with a result is part of *Find Files* itself, not this plugin: put its path into the terminal (*Insert path*, quoted and translated as the session's shell needs), `cd` to its folder, *New session there*, *Open*, *Show in folder*, *Copy path*, and, in an SSH session, *Upload to SFTP*. See *File search* in [Features](../features.md#files-and-transfers).

### When Everything isn't used

*Find Files* uses its built-in search instead, saying *Search provider: Windows Search & current folder* (or *Windows Search*), when:

- Everything isn't running;
- `"everything": { "useEverything": false }` is set (the *Disable Everything Search* button on the plugin's Settings page sets it);
- Everything didn't take the search or didn't answer in time (about three seconds each); the built-in search then answers that query, without a message;
- the plugin is unloaded.

Whether Everything is running is checked again with each search, so starting or closing Everything while *Find Files* is open takes effect with the next thing you type.

## Windows and dialogs

The plugin has no windows or dialogs of its own. It answers the host's *Find Files* window, and shows short messages as banners at the top of the terminal (see [Troubleshooting](#troubleshooting)).

## Commands and shortcuts

| Command (command palette) | Default shortcut | What it does |
|---|---|---|
| *Start Everything* | none | Starts Everything (`Everything.exe -startup`) if it is installed in one of the places above and not running. If it is running already, or isn't found, it says so. |
| *Find Files...* (Termi-nous's own) | `Ctrl+Shift+J` | Opens *Find Files*, which searches with Everything while this plugin answers. |

The plugin's command can be given a shortcut under **Settings > Shortcuts**, or in `keybindings` in `settings.json`, as `everything.start`.

## Settings

The plugin keeps one key in `settings.json`, under `everything`:

| Field | Type | Default | Meaning |
|---|---|---|---|
| `useEverything` | boolean | `true` | Whether *Find Files* searches with Everything while it runs. `false` leaves the built-in Windows Search and folder scan in charge, even while Everything runs. A value that isn't a boolean counts as `true`. |

```jsonc
"everything": {
  "useEverything": false   // use the built-in Windows Search, even while Everything runs
}
```

Use *Reload settings.json* in the command palette after editing the file by hand.

### Its page in Settings

The *Everything Search* page says *Uses voidtools Everything IPC for instant all-drive file search inside Find Files (Ctrl+Shift+J).* and *Stored under "everything.useEverything" in settings.json.* It shows:

| Row | Value |
|---|---|
| *Use Everything in Find Files* | *Enabled*, or *Disabled (using built-in Windows Search)* |
| *Everything IPC status* | *Running* or *Not running* |
| *Installed executable* | The path of `Everything.exe` found in the places above, or *Not found* |
| *Shortcut* | *Ctrl+Shift+J (Find Files)* |

Buttons:

- *Disable Everything Search* / *Enable Everything Search*: turns `useEverything` off or on, and saves it, keeping anything else under `everything`.
- *Start Everything*: shown only while Everything isn't running and is found installed; does the same as the command.

## Files and programs

- **Reads:** `settings.json` (through Termi-nous) for `everything.useEverything`; checks whether `Everything.exe` (or `Everything64.exe`) exists in the three places listed under [Requirements](#requirements).
- **Writes:** `settings.json` (through Termi-nous), only when you press *Disable Everything Search* or *Enable Everything Search*.
- **Starts:** `Everything.exe -startup` (or `Everything64.exe -startup`) from one of those three places, only when you choose *Start Everything*.
- **Talks to:** the running Everything, by Windows messages (`WM_COPYDATA`) on your PC. Nothing goes over the network.

## Security

- **Local only:** the search is a Windows message to Everything's window on the same desktop, and its answer comes back the same way. Nothing leaves your PC.
- **Answers are checked:** any program can send a window a `WM_COPYDATA` message, so the answer is treated as untrusted. It is taken only from the window made for that one search, only with the reply number the search asked for, and every count and offset in it is checked against its size before anything is read, so a bad or hostile answer can't make the plugin read outside it. The reader is fuzzed (see [For developers](#for-developers)).
- **Elevated Everything:** Everything often runs as administrator. The window waiting for its answer lets `WM_COPYDATA` through from a program with more rights than Termi-nous, so that the answer arrives; it is the only message let through, and only to that window, which exists only while one search is waiting.
- **Starting Everything:** *Start Everything* runs only an `Everything.exe` (or `Everything64.exe`) found in Program Files, never one from the PATH or the current folder.
- **What Everything finds** is what Everything's index holds, which may include files your account can't open; opening them is up to Windows.

## Unloading

Untick *Everything Search* in **Settings > Plugins** to unload it at once. *Find Files* goes back to the built-in Windows Search and folder scan (its helper line then says *Search provider: Windows Search & current folder*), the *Start Everything* command and the Settings page go away, and Everything itself keeps running. Tick it again to load it. There is nothing to stop: a search runs only while *Find Files* waits for its answer.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| What you see | What it means | What to do |
|---|---|---|
| *Find Files* says *Search provider: Windows Search & current folder* while Everything runs | `useEverything` is `false`, or Termi-nous can't see Everything's window (see the last rows). | Check *Use Everything in Find Files* and *Everything IPC status* on the plugin's Settings page; press *Enable Everything Search*. |
| Banner *Everything is running already: Find Files (Ctrl+Shift+J) searches with it.* | *Start Everything* was chosen while it runs. | Nothing to do. |
| Banner *Everything isn't installed (voidtools.com). Find Files uses Windows Search meanwhile.* | No `Everything.exe` in the three places the plugin looks. | Install Everything from voidtools.com, or start your copy yourself: searches use it while it runs. |
| Banner *Starting Everything. Find Files (Ctrl+Shift+J) searches with it once it runs.* | Everything is being started. | Wait for it to start; the next search uses it. |
| Banner *Could not save Everything settings: ...* | `settings.json` couldn't be written. | See the reason; check the file isn't read-only or open elsewhere. |
| A search sometimes answers from Windows Search instead | Everything didn't take the search or didn't answer within about three seconds (for example while it is still building its index). | Wait for Everything to finish indexing. |
| *Find Files* pauses for a moment while you type | The search waits for Everything's answer (up to about three seconds to take the query and three more for the answer). | Usually Everything answers at once; if it is busy, wait for it. |
| *Everything IPC status: Not running* while Everything 1.5 alpha runs | Everything 1.5 alpha runs under an instance name of its own by default, and may not be found by the window name the plugin looks for. | Use Everything 1.4, or run 1.5 without an instance name. |

## Limitations

- **200 results:** *Find Files* asks for, and shows, at most 200 matches; type more to narrow them.
- **Results are names and folders only:** no sizes, dates or Everything's sort order settings beyond the order it answers in.
- **Searching waits for Everything:** the search is made while you type, and *Find Files* waits for the answer (see [Troubleshooting](#troubleshooting)).
- **Errors are silent:** if Everything doesn't take or answer a search, *Find Files* quietly uses its built-in search for that query.
- **Where it looks for Everything** (for *Start Everything* and the *Installed executable* row) is only the three Program Files paths above.
- **Everything 1.5 alpha:** *Start Everything* can start it from `%ProgramFiles%\Everything 1.5a`, but the plugin finds a running Everything by the window that Everything 1.4 makes; 1.5 alpha's own instance has not been tried.
- **Not yet tested** (from [remaining_tests.MD](../../remaining_tests.MD)): *Start Everything* when Everything isn't running (testing it would mean closing the user's Everything).

## For developers

### Source files

| File | Its job |
|---|---|
| [EverythingPlugin.cpp](../../plugins/everything/EverythingPlugin.cpp) | The plugin: its `TnPlugin` table (`everything`), `SearchFiles` (plugin API 6), which answers *Find Files* while `useEverything` is on and Everything runs, returning 0 to leave a query to the built-in search; an empty query with `maxResults == 0` is the host's probe, answered with the provider name `Everything`. Also the *Start Everything* command (`EverythingProgram` finds the executable), and the Settings page (`GetSettingsTab`, `RunSettingsAction` with `toggle` and `start`). |
| [EverythingIpc.h](../../plugins/everything/EverythingIpc.h), [EverythingIpc.cpp](../../plugins/everything/EverythingIpc.cpp) | Everything's IPC, as its SDK's `everything_ipc.h` describes it: `EverythingRunning` (a window of class `EVERYTHING_TASKBAR_NOTIFICATION`); `EverythingSearch`, which makes a message-only window, sends `EVERYTHING_IPC_COPYDATAQUERYW` (`WM_COPYDATA`, `dwData` 2) with the reply window and a reply id (`TNEV`), and pumps messages until the `EVERYTHING_IPC_LISTW` answer comes (3 s timeout for each); and `ParseEverythingReply`, the bounds-checked reader of that answer. |
| [everything.vcxproj](../../plugins/everything/everything.vcxproj) | Builds `everything.dll`. |

The *Find Files* window, the built-in Windows Search and the folder scan are not in this plugin: they are Termi-nous's own ([../../src/FindFiles.cpp](../../src/FindFiles.cpp), [../../src/FileSearch.cpp](../../src/FileSearch.cpp)). The host asks each loaded plugin's `SearchFiles` in turn ([../../src/Plugins.cpp](../../src/Plugins.cpp) `PluginManager::SearchFiles` and `SearchProvider`).

### Tests

- **Unit tests** in [../../tests/core_tests.cpp](../../tests/core_tests.cpp): `TestEverythingReply` (a reply with names at unaligned offsets; one shorter than a header; a count of 4 billion items with room for one; offsets past the end and a name with no end); `TestEverythingLive`, run only when `TN_EVERYTHING_TEST` is set and Everything is running (finding `core_tests.cpp`, `folder:Termi-nous`, and nothing for a made-up name). `TestFallbackSearch` and `TestShellPaths` test *Find Files*' built-in search and path handling, which the plugin doesn't own.
- **Fuzz target** `everything-replies` in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h) (`ParseEverythingReply`, seeded with a well-formed two-item reply), run by `robustness_tests` and [../../tests/run_fuzz.py](../../tests/run_fuzz.py).
- **Live tests** (see [../../tests/live_harness.py](../../tests/live_harness.py)):
  - [../../tests/live_everything_test.py](../../tests/live_everything_test.py), with Everything running: Up and Down in the search box, *Copy path*, *Insert path* into PowerShell, Command Prompt, WSL bash and Git Bash, *New session there*, *Open* and *Show in folder*.
  - [../../tests/live_everything_fallback_test.py](../../tests/live_everything_fallback_test.py), with `"useEverything": false`: the built-in search's hint, new unindexed files found in the session's folder, `ext:log` and `folder:`, *Copy path* and *Insert path*.
  - [../../tests/live_everything_upload_test.py](../../tests/live_everything_upload_test.py): *Upload to SFTP* of a file and a folder found by Everything, against the WSL test sshd.
  - [../../tests/live_plugins_reload_test.py](../../tests/live_plugins_reload_test.py): the plugin unloaded and loaded again from **Settings > Plugins**, and *Find Files* answered by the built-in search while it is unloaded.

## License

Copyright © 2026 Luke Boland. The Everything Search plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/everything/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [SSH](ssh.md): *Upload to SFTP* from the search results
- [Keyboard shortcuts](../keyboard-shortcuts.md): opening *Find Files*
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
