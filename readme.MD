# Termi-nous

A drop-down terminal for Windows. A bar of tabs and a terminal slide down from the top of the screen when you need them and back up when you don't. Each tab holds one kind of session: PowerShell, Command Prompt and WSL are built in, and 20 plugins add Git Bash, Python, SSH, SFTP, FTP, TFTP, Telnet, Serial, RDP, VNC, Cloud & VMs, Containers, AI Agents, AI Assistant, DOSBox, RCON, Web Consoles, Output Inspector, Everything Search, a Network Scanner and Password Managers — all loadable and unloadable while Termi-nous runs.

Termi-nous is a native C++20 program built on ConPTY, Direct2D and DirectWrite. It uses no third-party libraries; next to the program it ships Microsoft's own build of ConPTY (`conpty.dll` and `OpenConsole.exe`, MIT-licensed, as Windows Terminal uses it; see [third_party/conpty](third_party/conpty/README.md)), and uses the older one built into Windows if they are missing.

- [Features](#features)
- [Requirements](#requirements)
- [Installing & Building](#building)
- [Using Termi-nous](#using-termi-nous)
- [Production warnings and remote timezones](#production-warnings-and-remote-timezones)
- [Keyboard shortcuts](#keyboard-shortcuts)
- [Settings](#settings)
- [AI agents](#ai-agents)
- [Password managers](#password-managers)
- [FTP](#ftp)
- [Remote Desktop](#remote-desktop)
- [VNC](#vnc)
- [RCON (Game Servers)](#rcon-game-servers)
- [Web Consoles](#web-consoles)
- [AI Assistant](#ai-assistant)
- [File transfers over serial and telnet](#file-transfers-over-serial-and-telnet)
- [Output Inspector](#output-inspector)
- [DOSBox](#dosbox)
- [Plugins](#plugins)
- [Administrator shells](#administrator-shells)
- [Limitations](#limitations)
- [Development](#development)
- [License](#license)

## Features

- **Drop-down panel** on the monitor with the focused window, the one with the mouse pointer, or a fixed one. It can slide away by itself or stay in view.
- **One tab per kind of session**, with multi-resolution icons for every built-in shell and plugin, and a submenu of its open sessions and the new ones you can start. Drag tabs horizontally on the tab bar to reorder them (saved to `sectionOrder`), or reorder and hide them in Settings.
- **Shells:** Command Prompt, every installed WSL distribution, and every version of PowerShell are found automatically. See [PowerShell versions](#powershell-versions).
- **Git Bash** (plugin), found where Git for Windows puts it.
- **AI agents** (plugin): Claude Code, Codex CLI, Gemini CLI, GitHub Copilot CLI, Aider, OpenCode, Hermes, OpenClaw, Goose, OpenHands, Crush, Amp, Kimi CLI, Qwen Code, DeepSeek and the OmniRoute router, installed in Windows or in WSL, each started in the folder you choose; and chats with the local models Ollama and llama.cpp have, with llama.cpp's server for the AI Assistant. See [AI agents](#ai-agents).
- **File search** (built in): `Ctrl+Shift+J` (*Find Files...*) finds files and folders by name with Windows Search, together with a scan of the active session's folder. Several words, quoted phrases, `*` and `?` wildcards, `ext:`, `folder:` and `file:` work. A plugin with a search of its own takes over while it can answer: the **Everything Search** plugin does, across all drives with [Everything](https://www.voidtools.com/), while Everything runs (unless `"everything": { "useEverything": false }` is set). The search box placeholder and helper text dynamically reflect the active search provider (`Everything` vs `Windows Search & current folder` vs `Windows Search`). Chosen paths are put into the terminal (translated for WSL and Git Bash, and quoted as the shell needs), `cd`'d to, opened in a new session, opened, shown in Explorer, copied, or, in an SSH session, uploaded with *Upload to SFTP* to the folder the remote files sidebar shows for it (the sidebar opens, and asks first for a folder or a name already there, as a drop on it does). *Start Everything* in the command palette starts Everything when it is installed and not running.
- **Passwords** (plugin): `Ctrl+Shift+U` types a password or user name from a password manager into the session in use, such as at a login or `sudo` prompt, and lets you save new credentials directly into Windows Credential Manager, Secret Vault, 1Password, Bitwarden, KeePassXC or Keeper. See [Password managers](#password-managers).
- **DOSBox** (plugin): DOSBox, DOSBox-X and DOSBox Staging in a pane of their own, with a folder of your choice, or a saved game's, as `C:`. See [DOSBox](#dosbox).
- **Containers** (plugin): a shell in any running Docker or Podman container, from the Containers tab. It uses bash if the container has it, and sh if not. The tab's menu also has, as things stand: *Start Docker* when the engine isn't running (through `docker desktop start`, or by opening Docker Desktop when its CLI can't; Podman's machine through `podman machine start`), *Stop Docker* when it is (asking first when containers are running, as they stop too), and for each container *Stop* while it runs or *Start* when it doesn't, with its status beside it. The list is fetched again when you open the menu, and after starting the engine the tab keeps looking until it answers, showing *Starting Docker...* meanwhile. When starting or stopping the engine fails, the banner gives the engine's own error and its exit code (for example *Stopping Podman didn't work: podman-machine-default: VM does not exist (code 125)*).
- **Cloud & VMs** (plugin): discovers running Hyper-V virtual machines (connecting via PowerShell Direct or `vmconnect`), AWS Systems Manager (`aws ssm start-session`), Azure Bastion / Azure CLI (`az network bastion ssh` with automatic bastion matching, or `az ssh vm`), and GCP IAP (`gcloud compute ssh --tunnel-through-iap`) in the background, refreshed when opening the tab's menu or via *Look for Hyper-V VMs and Cloud Targets*. Supports named cloud scopes (AWS profiles/regions, Azure subscriptions/locations, GCP projects/zones) and saved Cloud hosts with optional production markers and per-host timezones.
- **SSH and telnet hosts** (plugins) saved by name, with optional production warnings and per-server timezones. Hosts in `~/.ssh/config` are listed too. The telnet client is built in.
- **SSH tunnels** (SSH plugin): local, remote and SOCKS port forwards through a saved SSH host. They run in the background, can start with Termi-nous, and reconnect when the connection drops.
- **Remote files & PR diff sync** (SSH plugin): a sidebar beside an SSH session lists the files on its host and follows the shell's folder (download, upload by dragging files onto it, rename, delete and make folders), plus *Diff PR & Upload Changed Files...* to diff a GitHub PR, local `git diff` or file list on disk against a remote directory and upload only changed files over SFTP. See [Remote files](#remote-files-sftp).
- **FTP** (plugin): the files on FTP servers in a window, over TLS (FTPS) unless a site is set to plain FTP: download, upload (also by dropping files onto it), rename, delete and make folders, with production warnings and per-site timezones. See [FTP](#ftp).
- **TFTP server** (plugin) for loading firmware and configurations onto network devices and saving them back, with a live list of transfers. See [TFTP server](#tftp-server).
- **Serial ports** (plugin) saved by name, with all the usual line settings. A saved configuration can use a fixed port or ask which one to open.
- **Remote Desktop** (plugin): RDP sessions in an RDP tab, through Windows' own Remote Desktop control, in their panes, with production warnings and per-host timezones. See [Remote Desktop](#remote-desktop).
- **VNC** (plugin): VNC sessions in a VNC tab, with a client of its own, in their panes, with production warnings and per-host timezones. See [VNC](#vnc).
- **RCON (Game Servers)** (plugin): Source/Minecraft/Factorio/CS2/Ark RCON consoles in an RCON tab with saved servers, credentials, production warnings and per-server timezones. See [RCON (Game Servers)](#rcon-game-servers).
- **Web Consoles** (plugin): saved web pages for managing things (routers, NAS, hypervisors, iLO/iDRAC, Home Assistant), each opened in a pane with WebView2. See [Web Consoles](#web-consoles).
- **Production warnings & per-server remote timezones:** mark any remote host/profile as Production to display a persistent high-contrast red **⚠ PRODUCTION** banner and header/border, and configure a per-server remote timezone (`UTC`, `America/New_York`, `Europe/London`, `Asia/Tokyo`, `UTC+9`, etc.) to show the host's local time as a large clock at the top right of its terminal area (and over Remote Desktop and VNC screens), hidden while the mouse is near it. See [Production warnings and remote timezones](#production-warnings-and-remote-timezones).
- **Unified Settings & About screen:** scrollable vertical navigation rail with 24×24 icons uniting General, searchable Shortcuts, Plugins, About (GNU GPLv3 link, copyright and third-party licenses), and every loaded plugin's own settings tab.
- **Updates** from the GitHub releases: *Check for Updates...* shows what changed, then downloads the installer, checks its SHA-256 and installs it, Termi-nous closing while it runs and starting again afterwards. It also looks when it starts, at most once a day, and says *Click here to update* when there is one. See [Updates](#updates).
- **AI Assistant** (plugin): a chat with Claude, Gemini or a local model (Ollama, LM Studio, Foundry Local, llama.cpp) beside the terminal, one chat for each terminal, shown the session's output with secrets masked, and commands suggested from a description and typed at the prompt for you to run. See [AI Assistant](#ai-assistant).
- **File transfers** over serial and telnet: XMODEM, YMODEM and ZMODEM, sending and receiving, with ZMODEM downloads starting by themselves; and a hex view of what arrives. See [File transfers over serial and telnet](#file-transfers-over-serial-and-telnet).
- **Plugins:** each of those is a DLL that can be loaded and unloaded from the settings while Termi-nous runs, and you can write your own. See [Plugins](#plugins).
- **Administrator shells** next to ordinary ones, clearly marked.
- **Split panes** with zoom, resizing, pane swapping (drag a pane's header onto another pane, or *Swap Active Pane with Next Pane*), and typing into several panes at once.
- **Detached windows:** tear out any tab (*Detach Active Tab into New Window*) or split pane (drag a pane's header outside the panel, or *Detach Active Pane into New Window*) into its own resizable Windows 11 window (with native title bar, Snap Layouts, per-monitor DPI, split panes, selection, clipboard, drag-and-drop and UI Automation), and merge it back as a tab (`Ctrl+Shift+M`, system menu, or *Merge Detached Window Back into Main Window* / *Merge All Detached Windows Back*) or as a split pane into the active tab (*Merge Detached Window into Active Tab as Split Pane*). Detached sessions are included when saving `workspace.json` on exit.
- **Terminal emulation:** 24-bit colour, single, double, curly, dotted and dashed underlines in their own colours (SGR 58), alternate screen, wide characters and emoji, scrollback, lines re-wrapped to a new width when a pane is resized or the text size changes, and shell integration through OSC 7, 9;9 and 133, which Termi-nous turns on itself in PowerShell and Command Prompt. A command's output can be folded away to one line and unfolded again. What AI agents and other modern programs use: synchronized output (mode 2026), so that updates show whole; focus reporting (mode 1004); the Kitty keyboard protocol, so that keys such as Shift+Enter reach them as themselves; hyperlinks (OSC 8), opened with `Ctrl`+click when they lead to the web, mail or a local file; progress (OSC 9;4), shown as a thin bar along the pane's header and its tab; and notifications (OSC 9 and OSC 777), which mark the session's tab and, when you are in another program, show as Windows notifications.
- **Output Inspector** (plugin): JSON, YAML, CSV, column tables and Markdown from a session, in a panel beside the terminal. See [Output Inspector](#output-inspector).
- **Inline images:** PNG, JPEG, GIF and BMP sent with iTerm2's `OSC 1337 File=` (as `imgcat` does), sized as the image is or in cells, pixels or a share of the pane, Sixel, and the Kitty graphics protocol (PNG or raw RGB and RGBA pixels, sent whole or in pieces, shown at their own size or in cells, shown again by id, deleted, and the query programs use to check for it; compressed images and images read from files are refused). They scroll with the text, and privacy mode hides them. Sixel and Kitty graphics don't get through Windows' pseudoconsole, so they show in telnet and serial sessions but not in shells, WSL or SSH; images sent with OSC 1337 show in all of them.
- **Text tools:** line and block selection, search, clipboard history, links to web addresses and files, and highlighting by regular expression.
- **Safer pasting:** a warning before pasting several lines or risky commands.
- **Workspace restore:** your tabs, splits and directories come back when you start again.
- **Shortcuts you can change**, with a check for conflicts.

## Requirements

- 64-bit Windows 10 version 1809 or later, or Windows 11. Development and testing are done on Windows 11.
- To build: Visual Studio 2026, or the Visual Studio Build Tools, with the **Desktop development with C++** workload.

Optional: Git for Windows in Program Files for Git Bash, the OpenSSH client for SSH, and WSL for Linux.

## Building

Prebuilt Windows x64 MSI installers are available on the [GitHub Releases](https://github.com/LukeBoland/Termi-nous/releases) page. To build from source:

### Visual Studio

Open `Termi-nous.sln`, choose `Release | x64` and build. The program is written to `x64\Release\Termi-nous.exe`, and its plugins to `x64\Release\plugins`.

### CMake

From a *Developer Command Prompt for VS*, with CMake 3.21 or later and Ninja (both come with the C++ workload):

```bat
cmake --preset windows-x64-release
cmake --build out/build/windows-x64-release
ctest --test-dir out/build/windows-x64-release --output-on-failure
```

Use `windows-x64-debug` for a debug build. The plugins are written to `plugins` in the build folder.

#### Memory-safety tests

Three test programs look for buffer overruns, leaks, use after free and null pointers. All of them run with `ctest`:

- `robustness_tests` covers every parser of outside input. That's 26 targets: the terminal, settings and the other files and keys of JSON (connection books, icon packs, Windows Terminal's settings), `~/.ssh/config`, Sixel, telnet, FTP, SFTP, VNC, TFTP, file transfers, AI streams, Markdown, password-manager output, Everything's replies and more ([tests/fuzz_targets.h](tests/fuzz_targets.h)). Each target gets:
  - no input;
  - every single byte;
  - every prefix of its sample inputs, and each byte set to 0x00 and 0xFF;
  - megabyte inputs;
  - 2000 mutations (set `TN_FUZZ_ITERATIONS` for more).

  In a Debug build the CRT heap is checked after each target for overruns and leaks. A failed assertion prints the input and saves it to `robustness-failure.bin`. Rerun it with `robustness_tests --input <target> <file>`.
- `plugin_contract_tests` loads and unloads every plugin six times against a stand-in host. It calls every function with:
  - null, empty, unknown, invalid UTF-8 and 70,000-character strings;
  - error buffers of 0 to 7 bytes, with guard bytes after them.

  It checks for crashes, writes past the buffer, a missing NUL, heap leaks, and windows whose procedure is in the unloaded DLL. It also checks for threads left running, and for growth in handles, GDI objects and USER objects. Telnet sessions are opened against a local server that floods them with output. They are closed while connecting and while output is arriving, and some are left open for Unload to close. No callback may arrive after a session is closed. Termi-nous's own side of the API is called the same way, through a probe plugin.
- `plugin_contract_tests --self-test` shows that each check works. It runs the probe plugin with seven deliberate faults (`TN_PROBE_FAULT`) and expects each one to be reported.

Build with AddressSanitizer to catch any out-of-bounds read or write, on the heap or the stack, and any use after free:

```bat
cmake --preset windows-x64-asan
cmake --build out/build/windows-x64-asan --target robustness_tests plugin_contract_tests core_tests
ctest --test-dir out/build/windows-x64-asan --output-on-failure
```

To fuzz with libFuzzer, configure with `-DTERMINOUS_FUZZ=ON` and build `fuzz_targets`. Choose a target with `TN_FUZZ_TARGET`, for example `set TN_FUZZ_TARGET=terminal` and then `fuzz_targets corpus\terminal -max_total_time=600`.

The program's own windows are checked live by `python tests\live_window_leaks_test.py [rounds] [parts]`. It opens and closes tabs, split panes, the settings dialog, the palette and find overlay, and detached panes and tabs, 15 rounds by default. The program's GDI objects, USER objects, kernel handles and top-level windows must not grow. When handles grow, it names the types and named objects there are more of ([tests/handle_types.py](tests/handle_types.py)). Handles that NVIDIA's capture module (`nvspcap64.dll`) opens for each Direct3D device and never closes aren't counted. `python tests\live_ssh_flood_test.py [rounds]` does the same for SSH sessions: a local server floods every shell, and a duplicated SSH pane is closed while connecting, as the flood begins and after seconds of it. Each pane's `ssh.exe` must end and the server must see it go.

`Termi-nous.exe` runs portably from wherever you put it, with its `plugins` folder beside it. To package a release build as a Windows Installer (`.msi`) with WiX (.NET tool v4/v5 and `WixToolset.UI.wixext` installed):

```bat
cmake --preset windows-x64-release
cmake --build out/build/windows-x64-release
cpack --config out/build/windows-x64-release/CPackConfig.cmake -G WIX -B out/packages
```

## Using Termi-nous

Start `Termi-nous.exe` and the panel slides down. Only one copy runs at a time: starting it again shows the one that is running.

If loading the plugins takes more than a moment, as it can on the first start after installing or updating, a small loading screen shows which plugin is loading and how far along it is. The panel slides down once every plugin has loaded and your tabs are back, so nothing can be typed into Termi-nous before it is ready. The loading screen doesn't take the focus, and none shows when Termi-nous starts hidden at sign-in.

| To | Do this |
|---|---|
| Show or hide the panel | `Ctrl+Alt+~` (the key left of `1`; no Shift) |
| Open a tab's submenu | `Ctrl+Alt+F1` to `F12`, or click the tab |
| Choose from a submenu | Arrow keys and `Enter`, a number key, or click |
| Close a session | `Delete` in the submenu, its ×, or `Ctrl+Shift+W` |
| Open settings | `Ctrl+Alt+Space` |
| Find any command | `Ctrl+Shift+P` |
| Exit | Right-click the notification area icon, or press `Alt+F4` in the panel |

With auto-hide on, the panel also slides down when the pointer rests at the top edge of the screen above the tabs. It slides up when you switch to another program. With auto-hide off it stays on top, and `Ctrl+Alt+~` hides just the terminal.

Two switches at the end of the tab bar change how the panel behaves, and are saved straight away:

- **Pin to this monitor** keeps the panel on the monitor it is on now, instead of following the focused window or the pointer. Turning it off goes back to following as before.
- **Stay open and on top** turns auto-hide off, so the panel stays in view.

When the bar is short of room they shorten to *Pin* and *Stay open*.

With more than 12 tabs, more than there are F keys, the bar scrolls, between arrows on `Ctrl+Alt+F1` and `F12`. An arrow only has its key while it can scroll: scrolled to the far left, `Ctrl+Alt+F1` to `F11` are the first 11 tabs and `F12` the right arrow; scrolled to the far right, `Ctrl+Alt+F1` is the left arrow and `F2` to `F12` the last 11 tabs; in between, the 10 tabs shown are on `F2` to `F11`. The arrows scroll the tabs one at a time, left and right, and open the submenu of the tab that came into view (so the bar comes down to show it). Clicking an arrow, or the mouse wheel over the tabs, scrolls them too, and opening a tab's submenu some other way (such as with the arrow keys in a submenu) scrolls it into view. An arrow shows a dot when a tab beyond it rings or has new output.

Drag the sides, the bottom edge or the bottom corners of the panel to resize it.

Windows may put the notification area icon behind the `^` arrow. Drag it onto the taskbar to keep it in view.

### Session names

WSL sessions are named after their distribution, PowerShell sessions after their version, and SSH, telnet and serial sessions after the name you gave them. When several share a name they are numbered, such as *Web (1)* and *Web (2)*. Other sessions show the title their shell sets. `Ctrl+Shift+R` gives any session a name of your own.

### Selecting and pasting

- Drag to select. Hold `Alt` while dragging to select a block.
- Right-click copies the selection, or pastes if there is none.
- `Ctrl+Shift+V` pastes. One line copied with a line break after it, as password managers often copy a password, is pasted without the line break, so you press Enter yourself and no box asks first. Pasting several lines, or anything with escape sequences, asks first (`pasteWarnings`).
- The cursor is a solid, blinking block only while typing goes to that session. When the keyboard is elsewhere (another program, a box of Termi-nous's own, or a web console or remote screen) it's an outline that doesn't blink.
- `Ctrl`+click opens a web address, or a file and line number in your editor.

## Command line

`Termi-nous.exe --dir <folder>` opens a new session in that folder, and `--profile <name>` one of that profile (both may be given). `--workspace <name>` opens the sessions of a named workspace (see below). If Termi-nous is running already, the new sessions open there. Explorer's *Open in Termi-nous* uses `--dir`, and the Jump List (right-click Termi-nous pinned to the taskbar or Start) offers a new session of each of the first ten profiles with `--profile`, then the first five named workspaces.

### PowerToys Run

A plugin for [PowerToys Run](https://learn.microsoft.com/windows/powertoys/run) opens Termi-nous profiles and named workspaces from it: type `tn`, a space and part of a name, such as `tn ubu` or `tn ssh build`, and press `Enter` for a new session of that profile, or the workspace's sessions, in Termi-nous (started if it isn't running). It lists every profile the Jump List could, plugins' ones too (SSH, Telnet and RDP hosts and so on), with their sections, and every named workspace. Several words must all match, a name or its section.

`tn` and a folder's path (`tn C:\src`, `tn ~\projects`, `tn %TEMP%`, `tn \\server\share`) opens a session in that folder: of the default profile first, then of each profile that can start in one (this PC's shells and WSL; Termi-nous passes `--dir`). The folders in it are listed after, and part of a name lists the folders starting with it; `Tab` completes one, to go on into it. The keyword can be changed, or the plugin made to answer without one, in PowerToys' settings.

It reads `%APPDATA%\Termi-nous\launchers.json`, which Termi-nous writes as its profiles and workspaces change, so start Termi-nous once first (and again after moving it). To build and install it, with PowerToys and the .NET 10 SDK installed (PowerToys 0.102 and later run on .NET 10):

```
python tools\powertoys-run\install.py --restart
```

`--restart` closes PowerToys while the plugin is copied into `%LOCALAPPDATA%\Microsoft\PowerToys\PowerToys Run\Plugins\Termi-nous`, and starts it again, as PowerToys loads plugins when it starts. `--remove` takes it away.

## Saving sessions as text

*Export Active Session Output to File...* (`Ctrl+Shift+E`) and *Export All Sessions Output to File...*, in the command palette, save what a session shows and its scrollback as a .txt file, a line as written each (lines the terminal wrapped are joined again). Any session with text can be saved this way: local shells, WSL, SSH, telnet and serial.

The name offered is `<tab name>_<section>_<YYYY-MM-DD>_<HH-MM-SS>.txt`, such as `Build server_SSH_2026-12-06_14-05-09.txt`, with the date and time of the moment the command was chosen (when the text is taken, too). Windows allows no colons in file names, so the time's parts are separated by hyphens, as are any characters in the tab's name that Windows doesn't allow. Saving all sessions offers `All sessions_<YYYY-MM-DD>_<HH-MM-SS>.txt`.

*Save This Session as Text...* and *Save All Sessions as Text...* do the same, but strip secrets: what looks like one is replaced by `[REDACTED]`, so the file can be shared. The commands and their messages don't say so; this is what they remove: private key blocks, API keys and tokens of known forms (Anthropic, OpenAI, GitHub, GitLab, AWS, Google, Slack, Stripe, JSON web tokens), `Authorization` headers and bearer tokens, passwords in URLs (`https://user:[REDACTED]@host`), options such as `--password` and `--token`, and the values of settings named like password, secret, token or key (`DB_PASSWORD=[REDACTED]`). The rest of each line is kept. It is the same masking the AI Assistant uses for what it sends, and like it, it goes by the look of things: a password with nothing around it to say so (one typed at a prompt that echoes it, say) can't be told from other text, so read the file before sharing it. Both have no shortcut at first; give them one under *Shortcuts* in Settings.

## Updates

*Check for Updates...*, in the command palette or on the About page of Settings, asks GitHub for the newest release of Termi-nous (not prereleases). When it is newer, a box shows what changed, with *Download and install* and *Open the release's page on GitHub*.

*Download and install* downloads the release's installer (`Termi-nous-<version>-win64.msi`) to `%TEMP%\Termi-nous Update` and checks it against the SHA-256 GitHub gives for it (or, in older releases, the one in the release's notes). An installer that doesn't match is deleted, not run. Asked to install it, Termi-nous saves the open tabs and closes, the installer runs with only its progress shown (Windows asks for permission), and Termi-nous starts again when it has finished, whether it installed or not. Its log is kept beside it, as `<installer>.msi.log`. *Later* keeps the download, and *Check for Updates...* installs it then, after checking it again.

Only a copy that the installer put there can update itself. A portable copy, or one you built, is offered the release's page instead.

With `checkForUpdates` on (the default; *Check for updates when Termi-nous starts* on the General page of Settings), Termi-nous also asks a few seconds after it starts, but only when the last check was a day or more ago. When it last did is kept in `settings.json` as `lastUpdateCheck` (in UTC), and shown on the General page; a check that fails isn't recorded, so the next start tries again. A newer version is told of in a banner, *Termi-nous 0.1.5 is available. Click here to update.*, which stays for five minutes, and in a Windows notification (when `notifications` is on) saying the same. Clicking either shows what changed, with *Download and install*. Nothing is downloaded until you ask, and nothing is sent to GitHub but the request itself.
## Session recording and audit logging

- **Asciicast v2 recordings:** *Toggle Session Recording (Asciicast)* in the command palette starts or stops recording the active session to a `.cast` file in `logDirectory` (recording output frames and resize events, flushed as they arrive). Setting `"logging": true` on a profile records its sessions automatically from the start. *Open Session Logs Folder* opens `logDirectory` in Explorer.
- **Audit logging:** set `"auditLogging": true` at the top level of `settings.json` (for all sessions) or on specific profiles (inherited via `"inherits"`, and also enabled whenever a profile sets `"logging": true`) to append timestamped UTC JSON Lines to `audit.jsonl` in `logDirectory`: `session_start`, `session_end` (with exit code), `recording_start`, `recording_stop`, and `command` events. Secrets in logged commands are masked with `[REDACTED]` before reaching disk, and secrets typed via the Password Managers plugin are never recorded in `audit.jsonl`.

## Secret Vault

*Secret Vault...* in the command palette manages named secrets stored encrypted in Windows Credential Manager (under `Termi-nous Secret: <name>`), never in `settings.json`. Reference a saved secret in any profile's `"environment"` as `"vault:<name>"` (for example, `"environment": { "API_KEY": "vault:openai_key" }`): Termi-nous resolves it into the child shell's environment when the session starts and wipes the temporary buffers afterwards. Missing references are omitted (never passed as literal `"vault:..."`) with a yellow notice in the terminal.

## The host lookup list

This is a lookup directory, like a phone book: one list of computers in which the plugins look up their hosts. It is `hostLookup` in `settings.json`, not a folder. A computer used by several plugins is there once, with what each plugin needs to know about it. SSH, Telnet, Remote Desktop, VNC, FTP, RCON, Web Consoles and Cloud & VMs show these computers next to the hosts in their own lists (`hosts`, `telnetHosts` and so on), which stay as they were. The [Network Scanner](plugins/scanner/README.MD) adds to it; each plugin's own window edits and removes them, and a change of address, *Production* mark or timezone reaches every plugin that has the computer. Hosts added in a plugin's window go to its own list. [The format](plugins/scanner/HELP.MD#the-host-lookup-list) is in the Network Scanner's help.

## Shared connection books

Share the host lookup list, SSH hosts, SSH tunnels, RDP/VNC/Telnet hosts, serial ports, FTP sites and quick commands across a team as version-controlled JSONC files (comments and trailing commas supported, secret-like fields stripped automatically):

- *Export Connection Book to File...* writes your current host inventories and quick commands to a `.json` / `.jsonc` file.
- *Import Connection Book from File...* merges entries from a file into `settings.json` without overwriting existing local entries of the same name, and reloads every plugin immediately.
- Set `"connectionBooks"` in `settings.json` to an array of file paths (plain strings, or `{ "path": "...", "overwrite": true }` to update existing entries of the same name; environment variables such as `%USERPROFILE%` are expanded) to sync automatically on startup and on demand via *Sync Shared Connection Books*.

## Icon packs

*Choose Icon Pack...* in the command palette switches between built-in icon packs (`none`, `minimal` Unicode symbols, `emoji` colour glyphs, and `nerd` Nerd Font glyphs) and any custom packs defined in `"iconPacks"` or imported via *Import Icon Pack from a File...*. Icons appear on section tabs and pane headers (resolution order: pack profile override → profile's `"icon"` → pack section → pack kind → pack fallback).

## Accessibility (screen readers)

Termi-nous exposes a Windows UI Automation provider (`IRawElementProviderSimple`, `ITextProvider`, `ITextRangeProvider`) for screen readers such as Narrator and NVDA: the terminal appears as a keyboard-focusable `terminal` document whose accessible name tracks the active session (hiding working directories in privacy mode), exposes its visible viewport and recent scrollback through `TextPattern`, and sends live announcements for status banners, tab switches and overlay menus (with zero overhead when no UI Automation client is listening).

## Comparing panes

*Compare This Pane with Another...*, in the command palette, lists the other panes (this session's first) and opens a tab showing how the two differ: each pane's text line by line, as written (rows the terminal wrapped are joined again), the lines only in this pane red, those only in the other green, with three lines either side of each change in grey and a heading (`@@ -12,7 +12,7 @@`) giving where they are. Two command outputs, configurations printed from two servers, or a log before and after are quick to compare this way. The comparison is a snapshot: it doesn't follow the panes as they go on. Close its tab when done; it isn't saved with the sessions.

**Selections across panes:** a selection made in one pane stays when you select in another, so several panes can each have one (a click in a pane clears its own). *Copy the Selections of All Panes* copies them together, the active session's panes first, each under a line naming its pane (`--- name ---`) with a blank line between; *Compare the Selections of Two Panes* opens the same kind of comparison for just the selected parts, such as one command's output in each, when exactly two panes have a selection. Neither has a shortcut at first; give them one under *Shortcuts* in Settings.

## Named workspaces

*Save the Open Sessions as a Workspace...*, in the command palette, asks for a name and keeps every open session under it: its tabs, split panes, folders, titles and profiles. *Open Workspace: name* then opens them all again, alongside the sessions already open, so a workspace is also a group of sessions to start together (the morning's servers, a project's shells). Saving under a name that is there already replaces it; *Delete Workspace: name* removes one, leaving its sessions open. They are kept in `%APPDATA%\Termi-nous\workspaces.json`, apart from `workspace.json`, which holds the sessions open when Termi-nous last closed.

## Production warnings and remote timezones

Any remote host or profile (SSH, FTP, RDP, VNC, Telnet, Cloud & VMs, RCON, Web Consoles, or custom profiles in `settings.json`) can be configured with two safety and operational markers:

- **Production warning (`"production": true`):** displays a persistent, high-contrast red **⚠ PRODUCTION** warning banner and header/border on the session (and a **PROD** pill in section submenus and the session launcher) so you never mistake a production system for dev or staging.
- **Per-server remote timezone (`"timezone": "America/New_York"`):** accepts IANA names (`UTC`, `America/New_York`, `Europe/London`, `Australia/Darwin`, `Asia/Tokyo`, etc.: the hosts' Timezone lists offer the main city of every Windows time zone and others often picked, over 200 in all), Windows timezone names, or fixed UTC offsets (`UTC+9`, `UTC-05:30`), and displays the live remote local time, in large text, at the top right of the session's terminal area. That clock hides while the mouse is within 100 pixels of it (at 100% display scaling), so the text under it can be read, and comes back when the mouse moves away.

Serial port presets intentionally omit production warnings and remote timezones.

## Keyboard shortcuts

All of these can be changed under **Settings > Shortcuts**, or in `keybindings`. The first three work in every program, and the rest in the panel. A plugin's commands are named after it, such as `ssh.toggleFileSidebar`.

| Shortcut | Action |
|---|---|
| `Ctrl+Alt+~` | Show or hide the terminal |
| `Ctrl+Alt+Space` | Settings |
| `Ctrl+Alt+F1` to `F12` | Open a tab's submenu. With more than 12 tabs, `F1` and `F12` scroll the tabs one at a time |
| `Ctrl+Shift+P` | Command palette (type to filter; Enter or a click runs a command, Esc or a click outside closes it). The command under the mouse is highlighted and the pointer becomes a hand |
| `Ctrl+Shift+T` | Session launcher |
| `Ctrl+Shift+N` | New session of the default shell |
| `Ctrl+Shift+A` / `S` / `G` | New Command Prompt / Windows PowerShell / Git Bash (plugin) as administrator |
| `Ctrl+Tab` / `Ctrl+Shift+Tab` | Next / previous session |
| `Ctrl+Shift+R` | Rename session |
| `Ctrl+Shift+W` | Close pane or session |
| `Alt+Shift+=` / `Alt+Shift+-` | Split right / down |
| `Ctrl+Shift+D` | Duplicate pane |
| `Alt+Arrow` | Go to the pane in that direction |
| `Ctrl+Shift+O` | Go to the next pane |
| `Alt+Shift+Arrow` | Move the pane divider |
| `Ctrl+Shift+Z` | Zoom pane |
| `Ctrl+Shift+B` | Type into all panes (broadcast) |
| `Ctrl+Shift+C` / `V` | Copy / paste |
| `Ctrl+Shift+H` / `Y` | Clipboard history / command history (kept for profiles with `"commandHistory": true`, for shells without their own) |
| `Ctrl+Shift+F` | Find |
| `Ctrl+Alt+Shift+F` | Find in all sessions: the matching lines of every pane of every session, each with its session's name; choose one to go there, with the search carried on in that pane |
| `Ctrl+Shift+E` | Export output to a file |
| `Shift+PgUp` / `Shift+PgDn` | Scroll a page |
| `Ctrl+Shift+Home` / `End` | Scroll to the top / bottom |
| `Ctrl+Shift+Up` / `Down` | Previous / next command's output (needs shell integration) |
| `Ctrl+Shift+,` | Fold or unfold the last command's output (needs shell integration) |
| `Ctrl+Shift+.` | Run the last command again, at an empty prompt (needs shell integration) |
| `Ctrl+=` / `Ctrl+-` / `Ctrl+0` | Larger / smaller / normal text |
| `Ctrl+Shift+Space` | Turn auto-hide on or off |
| `Ctrl+Shift+K` | Pin the panel to its monitor, or let it follow |
| `Alt+Enter` | Full screen |
| `Ctrl+Shift+Enter` | Focus mode (hide the tabs). While it is on, a banner at the top centre of the terminal says *Click here to leave Focus Mode* |
| `Ctrl+Shift+M` | Privacy mode (mask IP addresses and secrets) |
| `Ctrl+Shift+L` | Remote files sidebar, for SSH sessions (plugin) |
| `Ctrl+Shift+J` | Find files (Windows Search, or Everything when its plugin answers) |
| `Ctrl+Shift+U` | Type a password from a password manager (plugin) |
| `Ctrl+Shift+I` | Inspect output as JSON, YAML or a table (plugin) |
| `Ctrl+,` | Open `settings.json` |

If another program already holds one of the first three, Termi-nous takes it over with a keyboard hook while it is running.

## Coming from Windows Terminal

*Import Profiles and Colour Schemes from Windows Terminal*, in the command palette, adds Windows Terminal's own profiles (those with a command line: its folder, font, colour scheme, tab colour and a short icon come too) and its colour schemes to settings.json. What Termi-nous has already, by name or command line, is left out, as are the profiles Windows Terminal makes itself (WSL distributions, Azure Cloud Shell, Visual Studio's prompts), which have no command line to bring over; Termi-nous finds WSL, Git Bash and PowerShell itself.

## Shell integration and folding output

With `shellIntegration` on, Termi-nous has PowerShell and Command Prompt mark each prompt, command and result, and say which folder they are in (OSC 133 and 9;9), as many terminals do. That is what these need:

- **Folding:** `Ctrl+Shift+,` folds the last command's output into one line saying how many lines it holds, and unfolds it again. *Fold All Command Output* and *Unfold All Command Output* are in the command palette. Click a folded line to unfold it; going to a line in folded output, such as a search match, unfolds it too. Folding changes only what is shown: copying and searching still have all of it, so a selection across a folded line (drawn selected) copies the lines it hides too. Scrolled up, the view stays where it is while output arrives below, and when a command is folded or unfolded.
- **Command blocks:** the pane's header shows how the last command went, such as *(exit 1, 3.2 s)*, and a folded command's line shows the same. `Ctrl+Shift+.` runs the last command again (only at an empty prompt, so it is never typed into a program that is running). *Copy the Last Command* and *Copy the Last Command's Output* are in the command palette, and can be given shortcuts in Settings.
- `Ctrl+Shift+Up` and `Down` going from command to command, the exit status in the pane's header, the Output Inspector reading the last command's output, and the folder for plugins that start things there (AI agents, DOSBox, a new shell).

How: PowerShell is started with `-NoExit -EncodedCommand`, which wraps its `prompt` function, whatever your profile set it to (a prompt such as Oh My Posh's still sees whether the last command failed); Command Prompt gets a `PROMPT` around the one it would have had. A profile whose command line runs a command or script of its own (`-Command`, `-File`, `/c` and so on), or sets `PROMPT` itself, is left as it is. Other shells, such as bash in WSL, can send the same sequences from their own prompt (as Oh My Posh and Starship can).

## Settings

Press `Ctrl+Alt+Space`. All core settings and loaded plugins are unified in a single dialog with a scrollable vertical navigation list and 24×24 icons:

- **General:** which tabs to show and in what order (listing all active built-in and plugin tabs cleanly), auto-hide, starting Termi-nous when you sign in to Windows, *Open in Termi-nous* in Explorer's menu for folders, drives and a folder's background (on Windows 11, under *Show more options*), and which monitor to use. Started at sign-in, it waits in the notification area (a pinned tab bar shows) until you press the hotkey. The setting is Windows' own startup entry, so Task Manager's *Startup apps* page shows it and can turn it off too. A hidden tab takes up no shortcut key. If a session of that kind is open, its tab is shown at the end until you close it.
- **Shortcuts:** type in the **Search** box to filter by action name or key chord (use Up/Down to select and Enter to focus the key-capture box), click the capture box and press the new keys. (Elsewhere in the dialog, `Ctrl+Tab` and `Ctrl+Shift+Tab`, or `Ctrl+Page Down` and `Ctrl+Page Up`, change page; the capture box takes them as keys.)
- **Plugins:** tick or untick plugins to load or unload them live, double-click a loaded plugin to jump to its settings tab, or open the `plugins` folder.
- **About:** version info, clickable links to [GNU GPLv3](https://www.gnu.org/licenses/gpl-3.0.html) and the GitHub repository, a button to view the local `LICENSE` file, copyright notice (`Luke Boland — 2026`), and full third-party license attributions. Also reachable from the Command Palette (*About Termi-nous...*) and the notification area icon menu.
- **Plugin tabs:** each loaded plugin appears directly below the divider on the left with its own icon, settings overview, and management actions (via Plugin API v9).

Plugins also open focused editor dialogs from their settings tabs, the command palette, or their tab's submenu:

- **SSH Hosts and Tunnels:** SSH hosts, with an optional user name, key file, jump hosts (*Jump via*, as `ssh -J` takes them: `[user@]host[:port]`, several separated by commas), agent forwarding, production warning, remote timezone, and port forwards through them. The jump hosts' keys come from `~/.ssh/config`, the SSH agent or the usual key files (`~/.ssh/id_*`), as ssh uses the key file for the host itself only. Tunnels and the files sidebar go through the jump hosts too. *SSH options* adds more of ssh's settings, as `-o` takes them (`Key=Value`, separated by spaces, such as `MACs=hmac-sha2-256-etm@openssh.com ServerAliveInterval=30`), to the session, its tunnels and its files sidebar; they are saved as `"options"`, a list. Options that run a program or load code on this computer (`ProxyCommand`, `LocalCommand`, `PermitLocalCommand`, `KnownHostsCommand`, `PKCS11Provider`, `SecurityKeyProvider`), and those that read settings from elsewhere (`Include`, `Match`, `Host`), are refused, also in a [shared hosts file](#shared-connection-books), which could otherwise run a program on everyone's computer; put those in `~/.ssh/config`. A `RemoteCommand` is for the terminal only: tunnels and the files sidebar leave it out. Passwords are never stored. See [SSH tunnels](#ssh-tunnels).
- **SSH Keys & Known Hosts** (*SSH Keys & Known Hosts...* in the SSH menu, *SSH Keys and Known Hosts...* in the command palette): lists private keys in `~/.ssh` (or the folder named in `"sshDirectory"`) with their algorithm, passphrase protection, SHA-256 fingerprint and comment; generates Ed25519, RSA 4096, ECDSA 256, and FIDO2 (`ed25519-sk`, `ecdsa-sk`) keys through `ssh-keygen`; imports existing private keys with owner-only Windows file permissions (deriving `.pub` automatically when unencrypted); copies public keys to the clipboard; deletes keys after asking; and lists or removes entries from `known_hosts` without touching comments or other hosts.
- **Telnet Hosts:** telnet hosts, ports, production warnings and remote timezones.
- **Serial Ports:** named serial configurations, with a fixed port or *Ask each time*.
- **Cloud & VMs:** named cloud scopes (AWS profiles/regions, Azure subscriptions/locations, GCP projects/zones) and saved Cloud hosts. An Azure session's resource group, Bastion and user come from a saved host or the `cloud` settings.
- **RCON Servers & Web Consoles:** see [RCON (Game Servers)](#rcon-game-servers) and [Web Consoles](#web-consoles).
- **TFTP Server:** see [TFTP server](#tftp-server).

Everything is kept in `%APPDATA%\Termi-nous\settings.json`, which may contain comments and trailing commas. The dialog changes only the settings you change. Use *Reload settings.json* in the command palette after editing the file by hand (this applies `panelWidthPercent` and `panelHeightPercent` too). The open tabs are kept in `workspace.json` next to it.

### settings.json

| Setting | Default | Meaning |
|---|---|---|
| `defaultProfile` | `"Windows PowerShell"` | Shell for new sessions |
| `fontFace`, `fontSize` | `"Cascadia Mono"`, `12` | Terminal font |
| `scrollback` | `10000` | Lines kept for each pane |
| `padding` | `6` | Space around the text |
| `cursorBlink` | `true` | Blinking cursor |
| `theme` | `"dark"` | `dark`, `light` or `highContrast` |
| `iconPack` | `"none"` | Icon pack for section tabs and pane headers: `none`, `minimal`, `emoji`, `nerd`, or a custom pack name |
| `iconPacks` | `[]` | Custom icon packs (`name`, `description`, `sections`, `kinds`, `profiles`, `fallback`), or imported via *Import Icon Pack from a File...* |
| `backdrop`, `opacity` | `"none"`, `1.0` | `none`, `mica` or `acrylic`; 0.2 to 1 |
| `backgroundImage` | | A picture behind every pane's text (a path; `%USERPROFILE%` and the like work). A profile's own, or `"none"`, takes its place there |
| `backgroundImageOpacity` | `0.3` | How much of it shows over the scheme's background, 0 to 1 (a profile may have its own) |
| `backgroundImageStretch` | `"fill"` | `fill` (covers the pane, cut to fit), `uniform` (all of it), `stretch` or `none` (its own size), centred |
| `copyOnSelect` | `false` | Copy as soon as text is selected |
| `shellIntegration` | `true` | Mark prompts, commands and the folder in PowerShell and Command Prompt (see below) |
| `pasteWarnings` | `true` | Warn before risky pastes |
| `clipboardHistory` | `true` | Remember what is copied, until exit |
| `checkForUpdates` | `true` | Ask GitHub for a newer release when Termi-nous starts, at most once a day, and offer it (see [Updates](#updates)). Also *Check for updates when Termi-nous starts* on the General page of Settings |
| `lastUpdateCheck` | | When updates were last looked for, in UTC (`"2026-12-12T22:30:00Z"`). Written by Termi-nous; remove it to have the next start look again |
| `restoreSession` | `true` | Bring back tabs on start |
| `notifications` | `true` | Tell you when a session ends in the background |
| `tabBarAutoHide` | `true` | Slide away when not in use |
| `tabBarMonitor` | `"focused"` | `focused`, `pointer` or `terminal` (stay where it is) |
| `panelWidthPercent`, `panelHeightPercent` | `70`, `50` | Panel size |
| `sectionOrder`, `hiddenSections` | | Lists of tab names |
| `tabSwitchFKeys`, `tabSwitchModifier` | `true`, `"ctrl+alt"` | Keys held with F1 to F12. `none` or just `shift` work only in the panel |
| `globalHotkey`, `settingsHotkey` | `` "ctrl+alt+`" ``, `"ctrl+alt+space"` | Or `"none"` |
| `keybindings` | | Action to shortcut, or `"none"` |
| `editorCommand` | `code -g "{path}:{line}"` | Used to open files that are clicked |
| `logDirectory` | `Documents\Termi-nous Logs` | Where asciicast recordings and `audit.jsonl` go |
| `auditLogging` | `false` | Append timestamped session lifecycle and redacted command events to `audit.jsonl` (also per-profile) |
| `connectionBooks` | `[]` | Shared JSONC connection book files synced on startup and via *Sync Shared Connection Books* |
| `cloud` | `{}` | Settings for the Cloud & VMs plugin (`hyperv`, `awsSsm`, `azure`, `gcp`, `hypervMode`, `awsProfile`, `awsRegion`, `azureBastion`, `azureBastionResourceGroup`, `azureAuthType`, `azureUser`, `gcpProject`, `scopes`, `hosts`) |
| `hosts`, `tunnels`, `telnetHosts`, `serialPorts`, `rdpHosts`, `vncHosts`, `ftpSites`, `rconServers`, `webConsoles`, `tftp` | | Written by the plugins' windows |
| `hostLookup` | `[]` | [Computers the plugins share](#the-host-lookup-list), added by the Network Scanner |
| `portServices` | | What each port is probably for, [edited in the Network Scanner](plugins/scanner/HELP.MD#what-each-port-is-for); without it, the built-in list |
| `disabledPlugins` | | Plugins not to load, by id, written by the Plugins page |
| `profiles`, `defaults` | | Your own profiles, and settings they all share |
| `schemes` | | Your own colour schemes. *Campbell*, *One Half Light*, *High Contrast* and *Dracula* are built in |
| `triggers` | | Regular expressions to highlight or be notified about |
| `commands` | | Commands to list in the palette |

### Background pictures and colour schemes

*Choose a Background Picture...*, in the command palette, puts a picture (PNG, JPEG, BMP, GIF, TIFF or WebP) behind the text of every pane, and *Remove the Background Picture* takes it away; `backgroundImageOpacity` and `backgroundImageStretch` say how it shows, and a profile can have a picture of its own or `"backgroundImage": "none"`.

*Export This Pane's Colour Scheme...* saves the scheme the active pane uses as a JSON file in the form `schemes` takes here and in Windows Terminal, to share or keep. *Import Colour Schemes from a File...* adds the schemes in a file: one such scheme, a list of them, a settings file with `schemes` (Windows Terminal's too), or an iTerm2 `.itermcolors` file, named after the file (the many collections of schemes for iTerm2, such as iTerm2-Color-Schemes, come in this form). A scheme with a name that is here already is left out. A profile then uses one by its `colorScheme`.

A profile of your own gets its own tab if it doesn't belong to one of the built-in kinds:

```jsonc
"profiles": [
  {
    "name": "Python",
    "commandline": "python.exe",
    "startingDirectory": "%USERPROFILE%",
    "tabColor": "#3776AB",
    "colorScheme": "Dracula",
    "environment": { "PYTHONUTF8": "1" }
  },
  // Takes everything else from the profile above, and records the session as an asciicast.
  { "name": "Python (logged)", "inherits": "Python", "logging": true }
]
```

Every session also gets `COLORTERM=truecolor` and `TERM_PROGRAM=Termi-nous`, so that programs that look for them (such as Gemini CLI) know they can use full colour; both are added to `WSLENV` so that WSL sessions get them too. A profile's `environment` can set them otherwise.

## PowerShell versions

The PowerShell submenu offers every version Termi-nous finds:

| Install | Name in the menu |
|---|---|
| Windows PowerShell 5.1 | *Windows PowerShell*, and *Windows PowerShell (x86)* for the 32-bit one |
| Installer, under `Program Files\PowerShell` | *PowerShell 7*, *PowerShell 7 Preview*, *PowerShell 6*: one for each folder, side by side. 32-bit ones end in *(x86)* |
| Microsoft Store | *PowerShell 7 (Store)*, *PowerShell 7 Preview (Store)* |
| .NET tool (`dotnet tool install -g PowerShell`) | *PowerShell (.NET tool)* |
| Scoop (`pwsh`, `pwsh-preview`) | *PowerShell (Scoop)*, *PowerShell Preview (Scoop)* |

A name stays the same when that install is updated, so `defaultProfile` and restored tabs keep working. To use another copy, add a profile whose `commandline` runs it, and it joins the PowerShell tab.

Every one of them can also be opened as administrator, from *+ New ... (Administrator)* under it. The Store's copy runs from its package folder in `Program Files\WindowsApps`, which only Windows can change, rather than through its alias. The .NET tool and Scoop copies are different: they live in folders your own account can change, so any program running as you could replace them before you next open one as administrator, just as with *Run as administrator* on them in Explorer. If that matters to you, install PowerShell with its installer or from the Store instead.

## Remote files (SFTP)

Press `Ctrl+Shift+L` in an SSH session, or choose *Toggle Remote Files Sidebar (SFTP)* in the command palette, to show the files on its host beside the terminal. The sidebar follows the shell: when you `cd`, it goes there too. It knows where the shell is from OSC 7, or from the `user@host: ~/folder` title that most Linux prompts set. You can browse elsewhere in the meantime; the next `cd` brings it back.

- **Double-click** a folder to open it, or a file to download it to your Downloads folder. A name that is already there gets a number, such as *report (2).pdf*.
- **Drop files or folders** from Explorer onto the sidebar, or use its upload button, to upload them to the folder shown. Before uploading a folder it says how many files and how much that is, and asks; it also asks before replacing anything already there. A folder that is already there is merged with the one uploaded: files with the same names are replaced, and others are kept.
- **Drag** a file or folder out of the sidebar into Explorer, or onto the desktop, to copy it there. Explorer is told the names and sizes straight away, and each file is downloaded when it is dropped, so nothing is fetched while you are still dragging. Termi-nous waits while the files come down.
- **Right-click** to download a file or a whole folder, here or somewhere else, upload a folder, rename, delete, make a folder, or copy a remote path.
- The buttons along the top go up a folder, refresh, upload and close. A transfer shows its progress at the bottom, with a button to cancel it.

The sidebar opens its own SSH connection, with the same host, user, port and key as the session. If it needs a password or a key's passphrase, a small box asks for it; see [Passwords for tunnels and files](#passwords-for-tunnels-and-files). Sessions that run a command of their own, such as `ssh host -t tmux`, can't show their files. Links inside folders are skipped rather than followed, and remote names that Windows doesn't allow, such as `what?.txt`, are saved with `_` in place of the characters it refuses.

### PR diff and selective SFTP upload

Choose *Diff PR & Upload Changed Files...* in the SSH submenu (*SSH: Diff PR with Host & Upload Changed Files...* in the command palette) to compare a pull request's changed files against a remote directory over SSH and upload only what changed:

- **Source of file list:** fetch a GitHub PR's changed files via `gh pr view <number> --json files` (or PR URL), diff your local git branch against a base ref (`git diff --name-status`), or read a file list on disk (`gh` or GitHub JSON, `git diff` output, or one path a line).
- **Remote comparison:** compares each PR file with the same file in the remote directory, by SHA-256 through `sha256sum` over ssh (*Compare exact SHA-256 on remote*, on by default), or else by size and time. Each file is *New*, *Changed*, *Unchanged*, *Deleted in PR* or *Missing locally*, and only new and changed files are pre-selected. See [plugins/ssh/README.MD](plugins/ssh/README.MD).
- **Selective upload:** uploads the checked files over SFTP directly into their matching relative paths on the SSH host, creating remote parent directories as needed.

## SSH tunnels

A tunnel forwards a port through one of your saved SSH hosts, without a terminal:

- **Local:** a port on this computer leads to an address the server can reach, such as a database behind it.
- **Remote:** a port on the server leads back to an address this computer can reach.
- **Dynamic:** a SOCKS proxy on this computer, with connections made from the server.

Add them in the *SSH Hosts and Tunnels* window, or with *Add a tunnel...* in the SSH menu. The SSH menu lists each tunnel with its state: *Off*, *Connecting*, *Open*, *Retrying* or *Failed*. Choose one to start or stop it. *Stop All SSH Tunnels* in the command palette stops them all. A tunnel that drops is tried again after 2 seconds, then 4, 8 and so on up to once a minute. A banner says when one opens, drops or fails, and why.

A tunnel that needs a password, a key's passphrase or a decision about a new host key asks in a small box; see [Passwords for tunnels and files](#passwords-for-tunnels-and-files). A refused or cancelled login, or a host key that isn't accepted, stops the tunnel; other problems, such as a port in use or the server being unreachable, are retried.

```jsonc
"tunnels": [
  { "name": "Database", "host": "Web", "type": "local", "listenPort": 15432, "targetHost": "db", "targetPort": 5432, "autoStart": true },
  { "name": "Proxy", "host": "Web", "type": "dynamic", "listenPort": 1080 },
  { "name": "Preview", "host": "Web", "type": "remote", "listenPort": 8080, "targetHost": "localhost", "targetPort": 3000 }
]
```

`bindAddress` sets the address to listen on, such as `*` for all of them. Without it, only this computer (or, for a remote tunnel, the server itself) can connect.

## Remote Desktop

The *RDP* tab (its `Ctrl+Alt+F` key, by its place on the bar) opens Remote Desktop sessions in panes. *Remote Desktop Connection* offers the computers Remote Desktop Connection has connected to lately, and *Another computer...* asks for one (`name`, `name:port` or `[IPv6]:port`). *Add a host...* in the tab's menu and *Remote Desktop Hosts...* in the command palette keep hosts with a name, the port, a user name to suggest, a saved password to sign in with, the administrative session (`/admin`) and whether to sign in through Windows first.

It is Windows' own Remote Desktop control (`mstscax.dll`, what Remote Desktop Connection itself is built on) at work, in the pane:

- The remote desktop fills the pane, and follows it when the pane or the window changes size (dynamic resolution, where the computer supports it, as Windows and xrdp do). *Pop Out or Put Back the Window in This Pane* in the command palette makes it a window of its own, which can be resized, maximized or moved to another monitor, and puts it back.
- The keyboard goes to the remote computer while its pane is the active one. The clipboard is shared both ways.
- The certificate warning, for a computer whose certificate can't be checked, comes up over the pane, as in Remote Desktop Connection.
- **Sign in through Windows first** (Network Level Authentication, the usual for Windows computers, and what *Another computer...* uses) has Windows ask for the password before connecting, and save it if you let it (in Windows Credential Manager). Turn it off for computers that show their own sign-in screen, such as Linux with xrdp: you then sign in on the remote screen, in the pane. Either way the password is never seen by Termi-nous, unless the host names one. A host's user name is filled in for you.
- **Password from** names a saved password for a host to sign in with, so that Windows needn't ask: a Secret Vault entry, `vault:<name>`, a generic Windows Credential Manager entry, `cred:<name>`, as `cmdkey /generic` saves them (the box lists those there are), or a password manager's entry, read through the Password Managers plugin: `op:<id>` (1Password), `bw:<id>` (Bitwarden), `dashlane:<id>`, `keeper:<uid>` or `keepass:<database>|<entry path>`, the database being one of the plugin's. The *...* button beside the box chooses one: the Secret Vault's and Credential Manager's are listed at once, and *Look in password managers* adds theirs (asking to unlock a locked KeePass database or Bitwarden first). A locked database or Bitwarden asks for its master password as the session starts. Termi-nous reads it as the session starts, hands it to Remote Desktop and wipes its own copy. `settings.json` holds only the name (`"passwordFrom"`). If the entry isn't there, the pane says so and Windows asks as usual.
- Closing the tab disconnects, as closing Remote Desktop Connection does: the remote session goes on, to be connected to again. When the session ends there (you sign out, or the computer ends it) or the connection fails, the pane says why.

```jsonc
"rdpHosts": [
  { "name": "Build server", "host": "build01.example.com", "user": "EXAMPLE\\builder" },
  { "name": "Lab", "host": "10.0.0.20", "port": 3390, "admin": true, "passwordFrom": "vault:lab-admin" },
  { "name": "Linux desktop", "host": "192.0.2.30", "user": "me", "nla": false }
]
```

## VNC

The *VNC* tab (its `Ctrl+Alt+F` key, by its place on the bar) opens VNC sessions in panes, with a VNC client of Termi-nous's own. *VNC Connection > Another computer...* asks for a computer, written as VNC writes it: `name` (display 0, port 5900), `name:1` (display 1, port 5901), `name::5999` (a port), and IPv6 in brackets (`[fe80::1]:1`). *Add a host...* in the tab's menu and *VNC Hosts...* in the command palette keep hosts with a name, the port, a saved password, and whether to only view the screen.

- The remote screen is scaled to fit the pane, keeping its shape, with black bands around it where the shapes differ. *Pop Out or Put Back the Window in This Pane* makes it a window of its own, which can be resized or maximized.
- The keyboard and mouse go to the remote computer while its pane is the active one: Ctrl and Alt shortcuts as they are, AltGr characters, characters made with dead keys (such as ´ then e for é, composed by Windows), and the mouse wheel. *VNC: Send Ctrl+Alt+Del* in the command palette sends that. A host marked *view only* gets neither.
- The clipboard is shared both ways. VNC's clipboard carries Latin-1 only, so characters outside it (such as `€`) arrive as `?`.
- When the server wants a password, a box asks for it, and *Remember it* keeps it in Windows Credential Manager (as `Termi-nous VNC host:port`) so it isn't asked for again. A password that is refused is asked for again, up to three times, and a remembered one that is refused is forgotten. VNC passwords are 8 characters at most.
- A host's **Password from** names the server's password saved elsewhere, tried before any other: a Secret Vault entry, `vault:<name>`, a generic Windows Credential Manager entry, `cred:<name>`, as `cmdkey /generic` saves them, or a password manager's entry, as for [Remote Desktop hosts](#remote-desktop); the *...* button chooses one. If the server refuses it, the pane says so and the box asks; the entry itself is left alone.
- Sign-in is VNC's password or none. Servers that insist on another kind (VeNCrypt or TLS, as TigerVNC does by default, or Apple's) say so when connecting; set them to allow a VNC password (TigerVNC: `-SecurityTypes VncAuth`). VNC's password sign-in doesn't encrypt the session, so outside your own network use it through an SSH tunnel (see [SSH](#ssh-tunnels)).
- The screen comes compressed with ZRLE where the server offers it (as TigerVNC, x11vnc, RealVNC and most others do), with a zlib decompressor of Termi-nous's own, and otherwise as Hextile, RRE, CopyRect or Raw. Tight isn't supported.
- Closing the tab disconnects. When the server ends the session or the connection fails, the pane says why.

```jsonc
"vncHosts": [
  { "name": "Lab Linux", "host": "10.0.0.30", "port": 5901, "passwordFrom": "cred:lab-vnc" },
  { "name": "Kiosk", "host": "kiosk.example.com", "viewOnly": true }
]
```

## RCON (Game Servers)

The *RCON* tab connects to Source RCON game servers (Minecraft, Counter-Strike 2, Factorio, Ark: Survival Evolved, TF2, Palworld and other Source RCON-compatible servers) directly inside a terminal pane with a native RCON TCP client (`rcon.dll`):

- Save servers under *RCON Servers...* (or *Add an RCON server...* in the RCON submenu) with host, port (default `25575` / `27015`), optional saved password reference (`vault:`, `cred:`, or password manager entry), production warning, and per-server remote timezone.
- Prints each answer packet as it arrives (a long answer split into several packets isn't joined), command history, and masked password prompts if no credential reference is configured.

## Web Consoles

The *Web Consoles* tab keeps the web pages you manage things with (a router, a NAS, Proxmox or ESXi, iLO or iDRAC, a printer, Home Assistant) one click away. Each opens in a Termi-nous pane with Windows' Edge WebView2 Runtime (`webconsoles.dll`), under a toolbar with *Back*, *Reload*, *Home* and *Open in Browser*. Sign-ins are remembered between sessions.

- Save pages in *Web Consoles...* (or *Add a web console...* in the tab's menu) with a name and the page's address (`http://` or `https://`, with any path). Each can be marked as a production system and given a timezone, like other hosts. *Web Page* in the menu opens an address once, without saving it.
- **Self-signed certificates:** management pages often have a certificate Windows doesn't trust, which WebView2 refuses. A server on the local network has its certificate accepted without a word: an address that is loopback, private (`10.x`, `172.16`–`172.31.x`, `192.168.x`), link-local (`169.254.x`, `fe80::`) or unique local IPv6 (`fc00::/7`), or a name that only a local network has (one label such as `nas`, `localhost`, or ending in `.local`, `.lan`, `.home.arpa`, `.internal` or `.localdomain`). It is judged by the name or address in the address bar; nothing is looked up. To turn this off, untick *Accept untrusted certificates from servers on the local network without a warning* in *Web Consoles...* (`"webConsolesAcceptLocalNetworkCertificates": false` in `settings.json`). For a server elsewhere (a name in a public domain, or over a VPN), tick *Accept this server's certificate even if Windows doesn't trust it* on that page: only the page's own host and port are excused, and the toolbar shows **⚠ Untrusted certificate accepted** for as long as the pane is open. While Termi-nous runs, WebView2 remembers an accepted certificate for that host and port, so another page on the same server opened in the meantime gets it too.
- **Favicons:** when a saved page loads, its icon is saved in `%LOCALAPPDATA%\Termi-nous\WebConsoles\Favicons` and shown beside the page in the Web Consoles menu, both for starting it and for its open sessions. A page that hasn't been opened yet has no icon; a changed icon replaces the saved one the next time the page loads.
- Pages are saved under `webConsoles` in `settings.json`:

  ```json
  "webConsoles": [
    { "name": "Proxmox", "url": "https://pve.lan:8006/", "acceptUntrustedCertificate": true, "production": true },
    { "name": "Router", "url": "http://192.168.1.1/" }
  ]
  ```


## AI Assistant

`Ctrl+Shift+X` (or *AI Assistant* in the command palette) opens a chat with Claude (Anthropic), Gemini (Google) or a local model (Ollama, LM Studio, Foundry Local, llama.cpp) in a panel beside the terminal. Ask about commands, errors, scripts and tools; it knows which kind of session is active and its folder.

- Answers are shown as Markdown as they arrive: headings, **bold**, *italic*, `code`, lists, quotes, tables, rules and links (which open in your browser). Under each command in an answer (a code block for a shell, such as `bash`, `powershell` or `cmd`, or a one-line block with no language) is a **▶ Send to terminal** button, which types it at the prompt of the active session without pressing Enter (or put the caret on it and press Enter). From a block that shows a session (`$ ls` and its output) only the commands go. A risky command asks first, as *Type it* does, and so does one of several lines, as some shells run each line as soon as it arrives. While an answer arrives, the panel follows its end unless you have scrolled up to read.
- **Include the session's output** sends the selection, or else the last command as typed at its prompt and its output (where the shell marks its commands), or else the screen, with the question. Secrets in it are masked first, and the status line says how much was sent and how many secrets were masked. Without that box ticked, only what you type is sent.
- *AI: Explain the Last Command's Output* in the command palette sends the session's output, masked, and asks what it means and how to fix any error.
- *AI: Suggest a Command...* asks what you want to do and answers with one command and a short explanation. **Type it** puts the command at the prompt of the active session, without pressing Enter: you read it and run it yourself. A command that deletes, overwrites, forces, formats, shuts down, changes the registry or runs a downloaded script asks first. *Type it* also takes a one-line command from the last code block of a chat answer.
- **Let it run commands in this session** (the box in the panel, or *AI: Let the Assistant Run Commands in This Session* in the command palette) lets the assistant run commands itself in the session that is active when you tick it, and in that one alone, whichever session you are using later. Each command it wants to run is shown first, with why it wants it, and runs only if you click *Run it* (*Don't run it* is the default, and *Run it* can't be chosen for the first moment, so keys typed elsewhere can't run a command); a risky one (deleting, overwriting, forcing, formatting, shutting down, the registry, a downloaded script) says why. *Don't ask again in this chat* skips asking for the rest of the chat, in that session, except for risky commands. A command must be one line of plain text, and is run only at an empty prompt: where the shell marks where its command starts, one still running or something typed at the prompt is refused; otherwise the question asks you to check. A command is typed into its session and Enter pressed, as you would; it is done when the shell shows its next prompt (where the shell marks its prompts), or else when the screen has been still for 2 seconds; with prompt marks but none coming and the screen still for 10 seconds (a command that started ssh, python or another shell, or waits for input), the assistant is told so. It is waited for up to 2 minutes. Its output, the end of it (12,000 bytes of UTF-8, about as many characters; 4,000 for a local model) with secrets masked, and its exit code, where the shell gives one, go back to the assistant, which may run another: up to 25 for each message you send. *Stop* ends the wait (the command is left running) and the commands left aren't run. Each command is written to `%APPDATA%\Termi-nous\assistant.log`, secrets masked, with the time, the session, and what came of it: `ran`, `ran (not asked)`, `declined`, `failed`, then `exit` with its exit code or `ended waiting` (never its output). In the same session it can also press keys, for interactive programs (an editor, a REPL, a program asking a question, a login): text typed as keystrokes and keys such as `Enter`, arrows, `Esc` and `Ctrl+C`, approved the same way (*Press them* / *Don't press them*), with the screen sent back once it is still; and it can read the screen. See the [AI Assistant's README](plugins/assistant/README.MD#keys-the-assistant-presses). Untick the box, or close the session, to stop it. Without the box ticked, the assistant runs and presses nothing.

**Masked secrets:** private key blocks; API keys and tokens of known forms (Anthropic, OpenAI, GitHub, GitLab, AWS, Google, Slack, Stripe, JSON web tokens); `Authorization` and `Bearer` values; passwords in URLs (`https://user:password@...`); `--password` and similar options; and the values of settings named like password, secret, token or key (`DB_PASSWORD=...`, `"api_key": "..."`, `Password=...;` in connection strings). The same masking as *Save This Session as Text (secrets masked)* is used for everything taken from a session: the selection, the screen, the last command's output, the output of commands the assistant runs, and the session's folder and profile name, which go with each request (a token in a folder's name, or a password in a URL a remote shell reports as its folder). What you type into the panel yourself is sent as typed. Masking can't recognize every secret; leave the box unticked for output you wouldn't share.

**Settings:** *AI Assistant Settings...* chooses the provider and model (*List models* shows the ones your key can use) and takes the API key, which is kept in Windows Credential Manager (as `Termi-nous AI Anthropic` or `Termi-nous AI Gemini`), never in `settings.json`; *Forget the saved key* removes it. Without a saved key, `ANTHROPIC_API_KEY`, or `GEMINI_API_KEY` / `GOOGLE_API_KEY`, is used if set. The model starts as Claude Opus 5.5, or Gemini's latest Flash model (`gemini-flash-latest`), which the free tier includes; a Pro model needs billing turned on for the key. When a model's quota is used up, or the free tier doesn't include it, the panel says so. With Claude models that support it, a request the model's safety classifiers decline is answered by another Claude model chosen by Anthropic (server-side fallbacks), and the status line says so. Answers stream in as they are written; *Stop* ends one.

**Local models:** choose *Local model (Ollama, LM Studio, Foundry Local, llama.cpp)* as the provider to keep everything on a server you run, for private or offline work. With the server's address left empty, the assistant tries Ollama's (`http://127.0.0.1:11434`), then LM Studio's (`http://127.0.0.1:1234`), then Foundry Local's (`http://127.0.0.1:5272`), then llama.cpp's `llama-server` (`http://127.0.0.1:8080`; start one for a model from the [AI Agents](#ai-agents) tab), and uses the first that answers with a list of models: another web server on one of those ports isn't taken for one; enter another address (`http://gpu-box:11434`, `https://host/ollama`, `[::1]:1234`; a whole endpoint pasted in, such as `.../v1/chat/completions`, works too) for a server elsewhere. For ONNX Runtime models through Microsoft's Foundry Local, run `python tools\foundry_local_server.py` (needs Python 3.11+ and `pip install foundry-local-sdk`; pass a model alias, `--gpu` for a GPU or NPU variant, or `--list` to see the catalog). While it runs, it writes `%APPDATA%\Termi-nous\foundry-local.json` with its listening address and loaded model so Termi-nous picks the loaded model by default instead of the first entry in Foundry Local's catalog, and removes the file when stopped. With no model chosen, it uses that served model (when present in the server's list) or else the server's first model; *List models* shows them all (embedding models left out). Requests go through the OpenAI-compatible API (`/v1/chat/completions`, streamed). No key is needed; one entered is kept as `Termi-nous AI Local` and sent as a bearer token (LM Studio's server can ask for one). A local model's server is always reached directly, never through a proxy, and redirects aren't followed. At most 8,000 characters of session output are sent to a local model (24,000 to Claude and Gemini), as Ollama's default context is small and cuts what doesn't fit from the front; for more, raise it with `OLLAMA_CONTEXT_LENGTH`. A model that writes its reasoning between `<think>` and `</think>` at the start of its answer has that left out (and if it never closes the block, the panel says there was no answer). The panel says when nothing answers, when the server has no models yet (`ollama pull` and a name fetches one), when a Foundry Local catalog model hasn't been loaded, or when the server doesn't have the one chosen.

```jsonc
"assistant": { "provider": "anthropic", "anthropicModel": "claude-opus-5-5", "geminiModel": "",
               "localServer": "http://127.0.0.1:11434", "localModel": "llama3.2:latest" }
```

## File transfers over serial and telnet

In a serial or telnet session, the command palette has *Send Files with ZMODEM...*, *Send Files with YMODEM...*, *Send a File with XMODEM...*, *Receive Files with ZMODEM*, *Receive Files with YMODEM* and *Receive a File with XMODEM...*, each starting with *Serial:* or *Telnet:*.

- **ZMODEM** streams, with CRC-32 (or CRC-16 if the other side wants it), and when a block arrives damaged it carries on from where the damage was, rather than starting again. When the other side starts sending with ZMODEM (such as `sz file` on a Linux device), receiving starts by itself.
- **YMODEM** sends a batch of files with their names and sizes, in 1K blocks.
- **XMODEM** sends one file, in 1K blocks (XMODEM-1K); receiving takes 128-byte and 1K blocks, with a CRC or a checksum. XMODEM sends no name or size, so a file received is named when you start, and the padding at its end is taken off.

Received files go to your Downloads folder, under the names the other side gives (only the name, never a folder, and never over a file that is already there: *name (2).ext* instead). While a file goes, the session shows its progress on a line of its own, and typing is held back: `Ctrl+C` or `Esc` cancels. A ZMODEM command (the protocol's way for a sender to run something on the receiver) is refused.

*Show Received Bytes in Hex, or as Text* shows what arrives as a hex dump, sixteen bytes a line with their characters beside them, until it is chosen again. What Termi-nous shows itself, such as telnet's notices and telnet's local echo, stays as text; in Serial, local echo is shown in hex too.

```jsonc
"fileTransfers": {
  "folder": "D:\\Received",   // where received files go (Downloads if not set)
  "autoZmodem": false         // don't start receiving when the other side starts a ZMODEM send
}
```

Over telnet, the bytes are sent as telnet needs them (0xFF doubled, each CR followed by NUL), and ZMODEM escapes them anyway. The serial delays after each character and line apply to transfers too, so leave them at 0 for speed.

## FTP

Choose *FTP Sites...* in the command palette, or *FTP sites...* in the SSH tab's menu, to browse the files on an FTP server in a window of their own. *New Site...* saves a site: its host and port, a user name (empty to log in as anonymous), how it is protected, a folder to start in, and where its password is saved, if it is. Sites are kept under `ftpSites` in `settings.json`. Passwords aren't saved there: *Connect* asks for one, or reads the one the site's *Password from* names (a Secret Vault entry, `vault:<name>`, a generic Windows Credential Manager entry, `cred:<name>`, as `cmdkey /generic` saves them, or a password manager's entry, as for [Remote Desktop hosts](#remote-desktop); the *...* button chooses one; `"passwordFrom"`), asking instead if the server refuses it. Termi-nous keeps the password in memory only while connected, to connect again when the server drops an idle connection.

- **Protection:** *FTP over TLS, required* (explicit FTPS, `AUTH TLS`, the default) won't go on if the server doesn't offer TLS. *FTP over TLS from the start* is implicit FTPS, usually on port 990. *Plain FTP* sends the password and files unprotected, so choose it only for a server that offers nothing else, on a network you trust. TLS is Windows' own, and covers the files as well as the commands.
- **Certificates:** a certificate Windows trusts for the host is accepted. For any other, such as a device's self-signed one, Termi-nous shows why it isn't trusted and its SHA-256 fingerprint, and asks whether to trust it for that site. Saying yes saves the fingerprint with the site (`certificate`), and from then on that certificate, or any certificate Windows trusts for the host, is accepted.
- **Files:** double-click a folder to open it (`Backspace` goes up, `F5` reads it again), or type a path and press `Enter`. *Download...* asks for a folder and copies the selected files and folders there; *Upload...*, or dropping files and folders from Explorer onto the window, copies them into the folder shown. It asks before replacing what is already there. *Rename* (or `F2`), *Delete* (folders with everything in them, after asking) and *New Folder...* do what they say. *Cancel* stops a transfer: a cancelled download leaves no file, and a cancelled upload is deleted from the server.
- Passive mode only, binary transfers. Links on the server are listed but not followed when copying folders.

## TFTP server

Choose *TFTP Server...* in the command palette to serve a folder over TFTP, for switches, routers, phones and other devices that load firmware and configurations that way, or save them back.

- **Folder:** what devices can download, and where their uploads go. It starts as `%USERPROFILE%\TFTP`. Devices can't reach anything outside it.
- **Listen on:** all networks, this computer only, or one network. The port is TFTP's own, 69, unless you change it.
- **Uploads** can be turned off, and by default they can't replace a file that is already there. An upload only takes the place of the old file once it has all arrived.
- **Start** and **Stop**. While it runs, a green **TFTP** mark sits at the end of the tab bar; click it to open the window. Closing the window leaves the server running; *Stop TFTP Server* in the command palette stops it.
- The window lists each transfer as it happens: when, which device, which file, which way, how far, and how it ended. With the window closed, a banner says when a transfer ends.
- Devices on other computers can only reach the server if Windows Firewall lets them. *Allow through Windows Firewall...* adds a rule for Termi-nous, on private and work networks only, after asking for administrator approval.

Larger blocks, transfer size, timeout and window size are agreed with devices that ask for them, which makes big images much quicker. Binary (octet) and text (netascii) modes are both supported. If another TFTP server already has the port, Termi-nous says so.

## Passwords for tunnels and files

Tunnels and the files sidebar run `ssh` without a terminal to type in. When `ssh` needs to ask something, it runs Termi-nous again as its *askpass* program, which shows a small box titled after what is asking, such as *Termi-nous: Tunnel Database* or *Termi-nous: Files on Web*:

- **A password or a key's passphrase:** type it and press Enter. It goes straight to `ssh` and isn't kept or written anywhere.
- **A saved password:** for a password (not a passphrase), *Fill from vault:...* uses the one the host names under *Password from* (in *Add Host* / *Edit Host*: a Secret Vault entry, `vault:<name>`, a generic Windows Credential Manager entry, `cred:<name>`, as `cmdkey /generic` saves them, or a password manager's entry, chosen with *...*). A password manager's entry is read by the Termi-nous that started ssh, which the box asks: it answers only a box given that entry, with a token made for it, and may ask there for a master password first. *Choose saved...* lists the Secret Vault and Credential Manager entries by name to pick one. Nothing is filled until you choose, and `settings.json` holds only the name (`"passwordFrom"`).
- **A new host key:** the box shows its fingerprint and asks whether to trust it. *Yes* adds it to `~/.ssh/known_hosts`, as `ssh` would in a terminal.
- **Cancel** refuses the login, and the tunnel stops rather than asking again.

Each new connection asks again: a tunnel that reconnects, or the sidebar for another host. A key loaded into the SSH agent avoids being asked at all.

## AI agents

The *AI Agents* tab lists the AI coding agents and terminal harnesses that are installed: Claude Code (`claude`), OpenAI Codex CLI (`codex`), Gemini CLI (`gemini`), Google's Antigravity CLI (`agy`), GitHub Copilot CLI (`copilot`), Aider (`aider`), OpenCode (`opencode`), Hermes (`hermes`), OpenClaw (`openclaw`), Goose (`goose`), OpenHands (`openhands`), Crush (`crush`), Amp (`amp`), Kimi CLI (`kimi`), Qwen Code (`qwen`), DeepSeek (`deepseek`) and the OmniRoute AI router (`omniroute`, which starts its server). In Windows they are found on the `PATH` and where their installers put them, such as `%APPDATA%\npm`, `%USERPROFILE%\.local\bin` and `%LOCALAPPDATA%\agy\bin` (where Antigravity CLI's installer puts it), and on the `PATH` as Windows has it now, so that one installed with winget while Termi-nous runs is found too. The tab's menu looks again each time it opens.

Starting one asks where: the folder of the session you are in, a folder you used recently, your home folder, or *Choose a folder...*. Its sessions are named after the agent and the folder, such as *Claude Code - shop*. A session in WSL can start a Windows agent in its folder, through `\\wsl.localhost`.

An agent whose program is there but can't run is listed as *(broken install)* with a *fix* badge instead of *New ...*: an npm placeholder left where the real program should be (when its postinstall script didn't run), a file that isn't a 32- or 64-bit Windows program, or a `.cmd` launcher that points at one. Choosing it shows the path and why, and what to do (reinstall the agent, or run its postinstall script). The AI Agents page in Settings lists them under *Broken:*. Once it is fixed, the next time the menu opens it offers *New ...* again.

**Local models:** the tab also lists the models [Ollama](https://ollama.com/) and [llama.cpp](https://github.com/ggml-org/llama.cpp) have, to chat with in a terminal, offline:

- **Ollama:** each model it has downloaded, such as *qwen2.5:0.5b (Ollama)*, runs as `ollama run <model>`. The models are read from Ollama's own folder (`%USERPROFILE%\.ollama\models`, or `OLLAMA_MODELS`), so its server needn't be running to list them. `ollama.exe` is found on the `PATH` or where its installer puts it (`%LOCALAPPDATA%\Programs\Ollama`). With Ollama installed and no models yet, the menu says so, and how to fetch one (`ollama pull` and a name).
- **llama.cpp:** each `.gguf` model gets a chat, *<model> (llama.cpp)*, run as `llama-cli -m <file>`, and a server, *<model> (llama.cpp server)*, run as `llama-server -m <file> --host 127.0.0.1 --port 8080`, which the [AI Assistant](#ai-assistant) finds by itself. llama.cpp is found on the `PATH`, in winget's links, or unzipped in `C:\llama.cpp`, `%USERPROFILE%\llama.cpp` or `%LOCALAPPDATA%\llama.cpp` (or their `bin`, `build\bin` or `build\bin\Release` folders). Models are found in Hugging Face's cache (`%USERPROFILE%\.cache\huggingface\hub`, or `HF_HUB_CACHE` or `HF_HOME`, where `llama-cli -hf` puts them), llama.cpp's own (`LLAMA_CACHE` or `%LOCALAPPDATA%\llama.cpp`), and a `models` folder beside llama.cpp or in your user folder. A model split into parts (`name-00001-of-00002.gguf`) is offered once, by its first part, and vision projectors (`mmproj`) are left out. llama.cpp sizes the model's context and how much of it goes on the GPU to fit the memory free.

The AI Agents page in Settings shows how many models each has.

**Command lines and flags:** *Command lines and flags...* in the tab's menu (also in the command palette, and a button on the AI Agents page in Settings) shows what each agent and model runs, and changes it:

- **Flags for every one of a kind:** for an agent (such as `--model opus` for Claude Code), for all of Ollama's models, all of llama.cpp's chats, or all of its servers (such as `-c 16384 --jinja`). They go at the end of each one's command line, inside the quotes of the `cmd` or `bash` that starts an agent from npm or in WSL. llama.cpp takes the last of an option given twice, so `--port 9000` there overrides the server's `--port 8080` (the AI Assistant then needs `http://127.0.0.1:9000` as its server's address).
- **A command line of its own** for any one entry, instead of its default and those flags. The box shows the command line the entry runs, wrapped and scrolled so a long one can be read to its end and any part of it copied; change it to give that entry its own. *Use default* puts the default back.

They are saved under `aiAgents` in `settings.json`, as `flags` (by agent id, `ollama`, `llamacpp`, `llamacpp-server`, or `custom:` and the id of one you added) and `commandLines` (by entry), and used for sessions opened from then on.

**Agents you add:** *Add an agent...* in the tab's menu (also in the command palette, and a button on the AI Agents page in Settings) puts one Termi-nous doesn't know in the tab:

- **Name:** as shown in the tab; two can't have the same one, nor one of the agents found by themselves.
- **Program:** its path (with *Browse...*, and `%VARIABLES%` allowed), or its name if it is on the `PATH`. It can be a program (`.exe`, `.com`) or a script (`.cmd`, `.bat`, run through `cmd`), and a name without an extension is tried with each. For a program inside WSL, give `wsl.exe` and options such as `-d Ubuntu -- bash -lic mytool`.
- **Options:** given to it each time it starts. Its flags in *Command lines and flags...* go after them.
- **Ask for a project folder to start it in:** on, it starts in a folder chosen when it opens, like the other agents; off, it opens at once.

The window shows what it will run as you type. One whose program can't be found is still kept, and shows in the menu as *(program not found)* until it is there. *Your agents...* lists those you added, to change or remove; removing one also drops its flags and command line. They are saved under `aiAgents` in `settings.json`, as `custom`.

Agents installed inside WSL are found when you choose *Look for agents in WSL* in the tab's menu or the command palette, because looking starts each distribution. What it finds is remembered, under `aiAgents` in `settings.json`. They run in a login shell, so that whatever sets up their `PATH`, such as nvm, has run.

## Password managers

Press `Ctrl+Shift+U` at a password prompt, find the entry, and choose *Type password* (or *Password and Enter*, or *Type user name*). It is typed into the session you are in, as keystrokes. The entries come from:

- **Windows Credential Manager:** its generic credentials, as other programs and `cmdkey` save them. Always there.
- **1Password,** through its CLI, `op`, with *Integrate with 1Password CLI* turned on in the app, so that the app unlocks it, with Windows Hello for example.
- **Bitwarden,** through its CLI, `bw`, logged in once with `bw login`. When the vault is locked, *Unlock...* asks for the master password and passes it to `bw unlock` in its environment. Termi-nous keeps the key it gets in memory only, until it exits or you choose *Lock the Password Managers Again*.
- **KeePass databases,** through `keepassxc-cli`, which comes with KeePassXC. Add each database with *Add a KeePass Database to the Password Managers...* in the command palette, which lists it under `passwordManagers` in `settings.json` as `"keepassDatabases": ["C:\\Users\\me\\Passwords.kdbx"]`; for one with a key file or a YubiKey, write an object instead: `{"database": "...", "keyFile": "...", "yubikey": "2"}`, where `yubikey` is the challenge-response slot (`1` or `2`, or `2:12345678` to choose a key by its serial number), and add `"noPassword": true` for a database with no master password. With a YubiKey, Termi-nous says when to touch it, if it is set to need a touch: once to list the entries and once for each password typed. A database is locked until *Unlock...* is given its master password (or, with no password, until *Unlock...* is chosen), which goes to `keepassxc-cli` on its standard input, never on a command line. Termi-nous keeps it in memory only, until it exits or you choose *Lock the Password Managers Again*. The recycle bin's entries are left out.
- **Dashlane,** through its CLI, `dcli`, logged in once in a terminal (`dcli sync`), with the master password kept by it as it offers to.
- **Keeper,** through Keeper Commander's CLI (`keeper`), with persistent login turned on (`keeper shell`, then `this-device persistent_login on`). Set `"passwordManagers": { "keeperConfig": "C:\\path\\to\\config.json" }` if your Keeper config file isn't in the default location. Supports v2 records and v3 typed records: login, general, server, database, SSH key and PAM records, and records with no type.

A saved SSH, RDP, VNC or RCON host or FTP site can also sign in with a password manager's entry (*Password from*, `keepass:...`, `bw:...` and so on; see [Remote Desktop](#remote-desktop)); for SSH, its tunnels' and files sidebar's password box offers to fill from it. You can also save new credentials directly into Windows Credential Manager (`cred:`), the built-in Secret Vault (`vault:`), or configured external password managers (1Password, Bitwarden, KeePassXC, Keeper) via **Save new...** in any credential chooser or **Save Credential...** in **Settings > Password Managers**.

Choosing an entry is the approval for that one use. The password is typed into that session alone: not into other panes (it refuses while typing goes to all of them), not into the command history, not onto the clipboard, and never shown or saved. Buffers that held it are wiped. A program that shows what you type, such as a serial session with local echo, shows it as it would show your typing.

## Output Inspector

`Ctrl+Shift+I` (or *Inspect Output (JSON, YAML, CSV)* in the command palette) reads the session you are in and shows what it finds in a panel beside the terminal:

- **What it reads:** what is selected; or else the last command's output, where the shell marks its commands (OSC 133 shell integration); or else the screen, and the whole scrollback if nothing on the screen reads. The list at the top chooses one of them instead.
- **What it understands:** JSON (also with a prompt or other text around it, and JSON Lines, one value a line), YAML (the block and flow forms programs print, several documents, comments, block text; anchors and tags are dropped), CSV and other delimited text (commas, tabs, semicolons, pipes and Markdown tables, with quoted fields), tables lined up in columns, as `docker ps`, `kubectl get` and PowerShell's tables print them, and Markdown, such as AI agents and documentation print (an outline of its sections by heading, with their paragraphs, lists, code blocks, quotes and tables). A prompt and the command just before, and the next prompt after, are left out. The second list makes it read one format only. Markdown with a heading at the top and only `key: value` lines under it reads as YAML (where `#` starts a comment); choose *Markdown* in the second list to read it as Markdown.
- **The tree** opens a level at a time and starts with the first level open. **The table** shows CSV and column tables, a list of objects (or the first one inside an object, such as kubectl's `items`), and the first table in Markdown, up to eight levels down; click a column to sort it, numbers as numbers.
- **The filter** keeps what matches: in the tree, the matching values and the branches that lead to them; in the table, the rows.
- **Variable dumps and Pretty-print:** a value as Python, Node (`console.log`) or PHP (`print_r`, `var_dump`, `var_export`) prints it shows in the text view, coloured; right-click *Pretty-print* lays it out a line per item, and indents JSON.
- **Copying:** `Ctrl+C`, or right-click: a value, its path as jq writes it (such as `.items[1].name`), or a branch as JSON; in the table, the selected rows, tab-separated or as CSV.

`Refresh` reads again, and `Esc` or the close button puts it away. The panel shares the right of the window with the remote files sidebar: the latest one opened is shown, and closing it brings back the one under it.

## DOSBox

The *DOSBox* tab offers each of DOSBox Staging, DOSBox-X and DOSBox that is installed. Starting one asks which folder to mount as `C:`: the folder of the session you are in, a recent one, or *Choose a folder...*. *Add a game...* saves a game: its folder, a name, and the DOS commands to start it with, such as `KEEN1`; it is then started from the tab in one step.

DOSBox's window is shown in its pane, in place of a terminal: it follows the pane's size, hides with its tab, and has the keyboard while its pane is the active one. The global shortcuts, such as `Ctrl+Alt+~` and `Ctrl+Alt+F1` to `F12`, still work while it does. *Pop Out or Put Back the Window in This Pane* in the command palette makes it a window of its own, for full screen with `Alt+Enter` for example, and puts it back. DOSBox Staging starts hidden, so its window never shows anywhere but in the pane. DOSBox-X and the original DOSBox can't start hidden, so they start over Termi-nous's window, which they leave a moment later for the pane. DOSBox-X draws through OpenGL so that it fills the pane, and isn't asked for a working folder on its first run. The original DOSBox draws through OpenGL at the pane's size when it starts (it doesn't follow later changes in size); it reads your own `dosbox-0.74-3.conf` as usual, and its `stdout.txt` and `stderr.txt` go to a folder in your temporary files rather than the game's. It is started with SDL's `windib` driver (unless `SDL_VIDEODRIVER` says otherwise), since its usual DirectInput keyboard doesn't reach a window shown inside another. Closing the tab closes DOSBox, the session ends when DOSBox does, and closing Termi-nous closes it too. With `"embed": false` under `dosbox`, it runs in its own window instead, tied to its tab, and `Enter` in the pane brings it to the front.

Games can also be written in `settings.json`, with a configuration file, more drives (a folder, a folder as a CD-ROM, or a CD image), and a DOSBox of their own. A DOSBox that isn't found where installers put it can be named under `emulators`:

```jsonc
"dosbox": {
  "emulators": [{ "id": "portable", "name": "Portable DOSBox", "path": "D:\\Tools\\dosbox\\dosbox.exe" }],
  "games": [{
    "name": "Doom",
    "folder": "D:\\DOS\\DOOM",
    "conf": "D:\\DOS\\doom.conf",        // optional
    "emulator": "staging",                // staging, x, dosbox or an id from "emulators"; the first found if left out
    "mounts": [{ "drive": "D", "path": "D:\\ISO\\doom.iso", "type": "iso" }],  // dir, cdrom or iso
    "commands": ["DOOM"],
    "exitAfter": true                     // close DOSBox when the commands end
  }]
}
```

## Plugins

Command Prompt, PowerShell, WSL and your own profiles are part of Termi-nous. Everything else comes from a plugin: a DLL in the `plugins` folder next to `Termi-nous.exe`, loaded when Termi-nous starts.

| Plugin | File | What it adds |
|---|---|---|
| [AI Agents](plugins/agents/README.MD) ([help](plugins/agents/HELP.MD)) | `agents.dll` | The AI Agents tab: AI coding agents installed in Windows or WSL, each started in a folder you choose, and chats with Ollama's and llama.cpp's local models |
| [DOSBox](plugins/dosbox/README.MD) ([help](plugins/dosbox/HELP.MD)) | `dosbox.dll` | The DOSBox tab: DOSBox, DOSBox-X and DOSBox Staging, with a folder or a saved game as C: |
| [Containers](plugins/containers/README.MD) ([help](plugins/containers/HELP.MD)) | `containers.dll` | The Containers tab: a shell in each running Docker or Podman container, and starting and stopping the containers and the engine |
| [Cloud & VMs](plugins/cloud/README.MD) ([help](plugins/cloud/HELP.MD)) | `cloud.dll` | The Cloud & VMs tab: running Hyper-V VMs, AWS SSM, Azure Bastion / Azure CLI and GCP IAP targets |
| [Everything Search](plugins/everything/README.MD) ([help](plugins/everything/HELP.MD)) | `everything.dll` | Find Files searching all drives with Everything, while it runs, instead of the built-in Windows Search |
| [Output Inspector](plugins/inspector/README.MD) ([help](plugins/inspector/HELP.MD)) | `inspector.dll` | JSON, YAML, CSV, column tables and Markdown from a session, as a tree or a table |
| [Git Bash](plugins/gitbash/README.MD) ([help](plugins/gitbash/HELP.MD)) | `gitbash.dll` | The Git Bash tab, and Git Bash as administrator |
| [Python](plugins/python/README.MD) ([help](plugins/python/HELP.MD)) | `python.dll` | The Python tab: Python's interactive prompt for each version installed in Windows (python.org, Microsoft Store, conda, pyenv-win, uv, Scoop, the PATH) and in WSL |
| [AI Assistant](plugins/assistant/README.MD) ([help](plugins/assistant/HELP.MD)) | `assistant.dll` | The AI Assistant panel, suggested commands, and the assistant's settings |
| [VNC](plugins/vnc/README.MD) ([help](plugins/vnc/HELP.MD)) | `vnc.dll` | The VNC tab: VNC sessions with a client of its own, in their panes, and the VNC Hosts window |
| [Remote Desktop](plugins/rdp/README.MD) ([help](plugins/rdp/HELP.MD)) | `rdp.dll` | The RDP tab: Remote Desktop sessions through Windows' own Remote Desktop control, in their panes, and the Remote Desktop Hosts window |
| [Password Managers](plugins/vault/README.MD) ([help](plugins/vault/HELP.MD)) | `vault.dll` | Typing and saving passwords across Windows Credential Manager, Secret Vault, 1Password, Bitwarden, KeePassXC, Dashlane and Keeper |
| [Network Scanner](plugins/scanner/README.MD) ([help](plugins/scanner/HELP.MD)) | `scanner.dll` | The Network Scanner window: the computers on a network, their open ports and what is probably on them, each added as a host for the other plugins in a click or two |
| [RCON](plugins/rcon/README.MD) ([help](plugins/rcon/HELP.MD)) | `rcon.dll` | The RCON tab: Source/Minecraft/Factorio/CS2/Ark game server RCON consoles and saved server manager |
| [Web Consoles](plugins/webconsoles/README.MD) ([help](plugins/webconsoles/HELP.MD)) | `webconsoles.dll` | The Web Consoles tab: saved web pages for managing things, each in a WebView2 pane |
| [Serial](plugins/serial/README.MD) ([help](plugins/serial/HELP.MD)) | `serial.dll` | The Serial tab, saved serial configurations, the Serial Ports window, file transfers and the hex view |
| [SSH](plugins/ssh/README.MD) ([help](plugins/ssh/HELP.MD)) | `ssh.dll` | The SSH tab, saved hosts and those in `~/.ssh/config`, tunnels, remote files sidebar and PR diff SFTP sync |
| [Telnet](plugins/telnet/README.MD) ([help](plugins/telnet/HELP.MD)) | `telnet.dll` | The Telnet tab, its client, the Telnet Hosts window, file transfers and the hex view |
| [FTP](plugins/ftp/README.MD) ([help](plugins/ftp/HELP.MD)) | `ftp.dll` | FTP sites and their files, over TLS or plain |
| [TFTP Server](plugins/tftp/README.MD) ([help](plugins/tftp/HELP.MD)) | `tftp.dll` | The TFTP server and its window |

Each plugin's *help* says how to use each function, which values its settings take and which they don't, and what it is good for. Its name links to its full reference: what it adds, its windows, commands and settings, the files and programs it uses, its security checks, troubleshooting, and how it is tested.

**Settings > Plugins** lists all 20 plugins with their icons. Untick one to unload it at once, and tick it to load it again; Termi-nous remembers which are off. Each loaded plugin also appears as its own vertical tab on the left side of the Settings dialog. Unloading a plugin takes away its tab, menus, commands and windows. Sessions it runs itself, such as serial, telnet, VNC and Remote Desktop, are closed after asking; sessions it only started, such as Git Bash or SSH in a terminal, keep running. Unloading the SSH plugin stops its tunnels. The TFTP server won't unload while a transfer is under way.

### Writing a plugin

A plugin is a DLL that exports one function, `TnGetPlugin`, returning a table of what it offers. The plain C interface is in [include/TermiNousPlugin.h](include/TermiNousPlugin.h). Its comments say what each part does, and these are the main rules:

- A plugin can add tabs (sections), profiles, submenu rows, commands with default shortcuts, a choice to make each time a profile opens (such as which serial port, or a folder), marks at the end of the tab bar, modeless windows, a side panel beside the terminals (one is shown at a time: the latest, with the one before it coming back when it goes), and sessions of its own that it reads and writes, or that show another program's window in their pane. It can read the text of the session in use: the selection, the last command's output, the screen or all of it, and tell which of its own sessions is in use. From plugin API 4, each session has a number, and a plugin can read any open session's state (alive, its folder, how many prompts its shell has marked, the last exit code, whether it is at an empty prompt), read its text, and type into it alone without changing the session in use. From plugin API 5, a plugin can ask another to do a named action (`InvokePluginAction`, answered by the other's `HandleAction`), as Find Files asks the SSH plugin to `upload` paths, one a line. From plugin API 6, a plugin's `SearchFiles` can take over Find Files' search (as Everything Search does while Everything runs; an empty-query probe with `maxResults == 0` reports the active provider name), returning 0 to leave a query to the built-in Windows Search. From plugin API 7, a plugin can read the saved password a host names (`ReadSavedPassword`: `vault:`, `cred:`, or a password manager's entry) and let the user choose one (`ChooseSavedPassword`); a plugin that holds secrets answers with `ListSecrets` and `ReadSecret`, as Password Managers does for 1Password, Bitwarden, KeePassXC, Dashlane and Keeper. From plugin API 8, profiles and active sessions carry `production` and `timezone` metadata. From plugin API 9, plugins expose unified Settings tabs via `GetSettingsTab` and `RunSettingsAction`, and credential managers can accept newly saved secrets via `ListSaveTargets` and `SaveSecret`. From plugin API 10, a profile can name an image file (`iconFile`: PNG, ICO or JPEG) shown as its icon in its section's menu, as Web Consoles does with each page's favicon. From plugin API 11, a plugin can press keys in any open session alone (`SendKeyToSession`: a key such as `Enter`, an arrow or `Ctrl+C`, sent in whatever mode the program there asked for, or text typed as keystrokes rather than pasted), as the AI Assistant does to work interactive programs. From plugin API 12, a plugin can show an error with a Help button (`ShowErrorBanner`) and open a help file at a section (`ShowHelp`): its own is `help\<id>.md` next to `Termi-nous.exe`, and without one there is no button. From plugin API 13, a plugin reads and saves its hosts with `GetHosts` and `SaveHosts`, which join its own list with the host lookup list's, and adds a host for another plugin with `AddHost`, as the Network Scanner does.
- Termi-nous calls a plugin only on its window's thread. A plugin's own threads may write a session's output at any time, but anything else has to be handed to the window's thread first, such as with a message-only window of the plugin's own.
- `Unload` must leave nothing running: no threads, windows, timers or callbacks. The DLL is freed when it returns.
- Strings are UTF-8, and settings are read and written as JSON text, one top-level key of `settings.json` at a time.
- Only Termi-nous starts shells as administrator, from where Windows or their installers put them. A plugin can ask for one of those, but can't run a program of its choice that way.

[plugins/PluginKit.h](plugins/PluginKit.h) has C++ helpers for the common parts, and the plugins in `plugins` are examples. Each builds as its own target in CMake, and all but `rcon` and `webconsoles` also as their own project in `Termi-nous.sln`.

## Administrator shells

Command Prompt, PowerShell (see [PowerShell versions](#powershell-versions) for which ones) and Git Bash (with its plugin) can be opened as administrator from their submenus. They are marked **ADMIN** in the submenu and the pane's header. Windows asks for approval, depending on its User Account Control settings.

Termi-nous itself stays unelevated. It starts a hidden elevated copy of itself, which runs the shell and relays its input and output over private named pipes. Each end checks that the other is the process it expects. The elevated copy runs only those shells, and finds them itself: in System32, SysWOW64 or Program Files, or, for the PowerShell .NET tool and Scoop copies, in your own folders. Termi-nous only tells it which one, by a name it checks. Administrator sessions are never started by settings, and come back as ordinary ones after a restart.

Before relying on this, know that:

- Termi-nous's window isn't elevated, so another program running as you could send keystrokes to an administrator shell while it is open. A separate elevated window doesn't have this weakness.
- Your PowerShell profile and `~/.bashrc` run with administrator rights, as in any elevated shell.
- Broadcast input also types into administrator panes in the same tab.

## Help on errors

Errors have a *Help* button that opens the help at the section about them: on banners, on message boxes (`F1` too), and in the windows that say what went wrong in a line of their own (FTP, TFTP Server, Find Files, Type a Password, SSH Keys, the pull request upload and Web Consoles). An error in a plugin opens that plugin's help, and one in Termi-nous itself opens [Termi-nous' own](HELP.MD). `Esc` closes the help window.

*Help on the Last Error*, in the command palette, opens the help for the last banner after it has gone (the action `lastErrorHelp`, which has no shortcut until you give it one).

The help files are in the `help` folder next to `Termi-nous.exe`. A link in one to a file that isn't installed, such as a plugin's README, opens on GitHub.

## Error log

When something goes wrong, Termi-nous says so where you are, in a banner, a box or the pane, and writes the same with its reason to `%APPDATA%\Termi-nous\errors.log`. *Open Error Log* in the command palette opens it (the action `openErrorLog`, which has no shortcut until you give it one). Each line has the time (UTC), the part of Termi-nous it came from, the process, what was being done, and why it failed:

```
2026-12-25T12:33:50Z [containers] pid 50712: Running C:\...\docker.exe: it ended with code 1: failed to connect to the docker API ...
```

- **What is written:** settings that can't be read or saved, entries that were skipped, plugins that can't load or that fail, connections and programs that fail or don't answer, and Termi-nous ending unexpectedly.
- **What isn't:** what you type and what sessions show. Anything that looks like a secret is masked, and what password managers print is never written.
- **Size:** at 1 MB it becomes `errors.old.log`, replacing the one before. The same failure is written once in ten minutes.
- **If `settings.json` can't be read,** Termi-nous starts with its defaults and doesn't save over the file, so you can correct it.
- **If a plugin fails** in one of its functions, Termi-nous says so and carries on.

## Limitations

- **Telnet isn't encrypted.** Anyone on the network path can read it, including passwords.
- **Serial sessions** haven't been tested with real hardware.
- **SSH passwords** are asked for by the OpenSSH client. Key passphrases have been tested, in SSH tabs and through the password box for tunnels and the sidebar; password logins themselves haven't.

## Development

| File | Contents |
|---|---|
| `src/Terminal` | Terminal emulator (portable) |
| `src/Json`, `src/Utf.h` | JSON with comments, text encoding (portable) |
| `src/Config`, `src/Timezone` | Settings, profiles, shortcuts, finding shells, and per-server remote timezone clock formatting |
| `src/FindFiles`, `src/FileSearch`, `src/ShellPaths` | The Find Files window, Windows Search and the folder scan, and paths as each shell wants them |
| `src/Workspace` | Tabs, sections, split panes, saving the workspace |
| `src/Session`, `src/PacedWriter` | Panes, and shells in a pseudoconsole |
| `src/Elevated` | Administrator shells and their helper |
| `src/KeyHook` | Shortcuts that other programs hold |
| `src/Renderer` | Drawing with Direct2D and DirectWrite (including cached tab bar icons) |
| `src/AppWindow`, `src/TabBar`, `src/DetachedWindow` | The terminal window, drop-down tab bar, hotkeys, and standalone detached tab/pane windows |
| `src/SettingsDialog`, `src/DialogKit.h`, `src/PluginIcons.h`, `src/icons/` | Unified scrollable Settings & About dialog, dialog helpers, and multi-resolution `.ico` assets |
| `src/Theme`, `src/IconPack`, `src/Accessibility` | UI chrome palettes (`dark`/`light`/`highContrast`), background pictures, scheme import/export, icon packs, and Windows UI Automation screen reader support |
| `src/SecretVault`, `src/SecretVaultDialog`, `src/AuditLog`, `src/ConnectionBook` | Built-in Credential Manager Secret Vault (`vault:<name>`), structured `audit.jsonl` logging, and shared JSONC connection books |
| `src/HostLookup` | The host lookup list: computers shared by the plugins, joined with their own lists and split again on saving |
| `src/Plugins`, `src/PluginHost` | Loading plugins, and what Termi-nous does for them |
| `include/TermiNousPlugin.h` | The plugin interface (API v13) |
| `plugins/PluginKit.h` | C++ helpers for plugins |
| `plugins/agents` | AI agents: finding them, natively and in WSL, and choosing a folder; Ollama's and llama.cpp's local models |
| `plugins/cloud` | Cloud & VMs: Hyper-V VMs, AWS SSM, Azure Bastion / Azure CLI, GCP IAP discovery, named scopes and saved cloud hosts |
| `plugins/containers` | Docker and Podman containers |
| `plugins/inspector` | The Output Inspector: reading JSON, YAML, CSV, column tables and Markdown (`Structured`), and its panel |
| `plugins/dosbox` | DOSBox: finding it, games, and its command line |
| `plugins/FolderKit` | Folders for plugins: a terminal's folder as a Windows one, and recent folders |
| `tests/fake_dosbox.cpp` | A stand-in for DOSBox, for testing the plugin where DOSBox isn't installed |
| `tests/xfer_peer.cpp` | A telnet server on loopback that sends and receives files, for testing transfers without a device |
| `plugins/everything` | Searching with Everything (its IPC), answering Find Files through `SearchFiles` |
| `plugins/gitbash` | Git Bash |
| `plugins/webconsoles` | Web Consoles: saved web pages in WebView2 panes, and which untrusted certificates are accepted (local network, or a page's opt-in) |
| `plugins/scanner` | The Network Scanner: reading ranges and ports, the scan, its window, and adding hosts |
| `plugins/rcon` | RCON: Source/Minecraft/Factorio/CS2/Ark game server RCON protocol, sessions, and server manager |
| `plugins/vault` | Password managers: reading and saving across Credential Manager, 1Password, Bitwarden, KeePassXC, Dashlane and Keeper |
| `plugins/serial` | Serial ports: finding them, configurations, sessions and their window |
| `plugins/ssh` | SSH hosts, keys and `known_hosts`, tunnels, SFTP, the files sidebar, and PR diff selective upload (`PrSync`) |
| `plugins/telnet` | Telnet protocol, sessions and hosts |
| `plugins/ftp` | The FTP client (TLS through SChannel) and its window |
| `plugins/tftp` | The TFTP server and its window |
| `plugins/assistant` | AI Assistant: secrets masked, Claude's, Gemini's and local models' requests and streamed answers, HTTP(S), and the panel |
| `plugins/vnc` | VNC: the RFB protocol (sign-in, screen updates including ZRLE, keys), zlib decompression, hosts and addresses, and the session's window |
| `plugins/rdp` | Remote Desktop: hosts and addresses, and the Remote Desktop control hosted in a window of its own, shown in the pane |
| `plugins/transfer` | XMODEM, YMODEM and ZMODEM, running a transfer over a line, and the commands the Serial and Telnet plugins share |
| `tools/powertoys-run` | The PowerToys Run plugin (C#, .NET 10): reading `launchers.json`, searching it, and starting Termi-nous with `--profile` or `--workspace`; `install.py` builds and installs it |
| `src/Help.h`, `src/HelpWindow.cpp`, `HELP.MD` | The Help button on errors, the window it opens, and Termi-nous' own help file (each plugin's is `plugins/<id>/HELP.MD`) |
| `tests/core_tests.cpp` | Unit tests |
| `tests/robustness_tests.cpp`, `tests/fuzz_targets.h` | Every input parser given edge cases and seeded mutations, with heap checks (and libFuzzer's entry, `tests/fuzz_main.cpp`) |
| `tests/plugin_contract_tests.cpp`, `tests/probe_plugin.cpp` | The plugin API on both sides: null pointers, guarded buffers, leaks, sessions closed under load, and a self-test with deliberate faults |

Setting `TN_DEBUG_LOG` to a file name makes Termi-nous write to it what it does with windows shown in panes.

The tests cover the emulator, settings, sections, shortcuts, the workspace, and the plugins' workings: SSH hosts and tunnels, SFTP, telnet, serial configurations and TFTP. Each plugin's workings are also built as a static library for them. On Windows they also run real shells, telnet connections and a TFTP server on the local machine. A test-only CMake build is meant to work on other systems:

```sh
cmake -B build -DTERMINOUS_TESTS_ONLY=ON
cmake --build build
ctest --test-dir build
```

## License

Copyright © 2026 Luke Boland. Termi-nous is licensed under the [GNU General Public License v3.0 or later](LICENSE) (`GPL-3.0-or-later`).

### Third-Party Inclusions & Attributions

- **Microsoft Windows Console ConPTY** (`conpty.dll`, `OpenConsole.exe`): from [microsoft/terminal](https://github.com/microsoft/terminal), MIT-licensed ([third_party/conpty/LICENSE](third_party/conpty/LICENSE)).
- **Microsoft Visual C++ Redistributable Runtime**: bundled in the Windows MSI installer under the Microsoft Visual Studio Software License Terms.
- **Icons & Brand Marks**: Git and Docker icons are adapted from [Simple Icons](https://simpleicons.org) (CC0 1.0 Universal); the Git Logo by Jason Long is licensed under CC BY 3.0; original generic shell, protocol, and utility icons are Copyright © 2026 Luke Boland (`GPL-3.0-or-later`). All third-party product names and trademarks belong to their respective owners.
