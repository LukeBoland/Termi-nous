# Termi-nous

A drop-down terminal for Windows. A bar of tabs and a terminal slide down from the top of the screen when you need them and back up when you don't. Each tab holds one kind of session: PowerShell, Command Prompt, Git Bash, WSL, serial, telnet or SSH.

Termi-nous is a native C++ program built on ConPTY, Direct2D and DirectWrite. It uses no third-party libraries.

- [Features](#features)
- [Requirements](#requirements)
- [Building](#building)
- [Using Termi-nous](#using-termi-nous)
- [Keyboard shortcuts](#keyboard-shortcuts)
- [Settings](#settings)
- [Administrator shells](#administrator-shells)
- [Limitations](#limitations)
- [Development](#development)

## Features

- **Drop-down panel** on the monitor with the focused window, the one with the mouse pointer, or a fixed one. It can slide away by itself or stay in view.
- **One tab per kind of session**, each with a submenu of its open sessions and the new ones you can start. You can reorder tabs and hide the ones you don't use.
- **Shells:** Command Prompt, Git Bash, every installed WSL distribution, and every version of PowerShell are found automatically. See [PowerShell versions](#powershell-versions).
- **SSH and telnet hosts** saved by name. Hosts in `~/.ssh/config` are listed too. The telnet client is built in.
- **SSH tunnels:** local, remote and SOCKS port forwards through a saved SSH host. They run in the background, can start with Termi-nous, and reconnect when the connection drops.
- **Remote files:** a sidebar beside an SSH session lists the files on its host and follows the shell's folder. Download, upload by dragging files onto it, rename, delete and make folders. See [Remote files](#remote-files-sftp).
- **TFTP server** for loading firmware and configurations onto network devices and saving them back, with a live list of transfers. See [TFTP server](#tftp-server).
- **Serial ports** saved by name, with all the usual line settings. A saved configuration can use a fixed port or ask which one to open.
- **Administrator shells** next to ordinary ones, clearly marked.
- **Split panes** with zoom, resizing and typing into several panes at once.
- **Terminal emulation:** 24-bit colour, single, double, curly, dotted and dashed underlines in their own colours (SGR 58), alternate screen, wide characters and emoji, scrollback, and shell integration through OSC 7, 9;9 and 133.
- **Text tools:** line and block selection, search, clipboard history, links to web addresses and files, and highlighting by regular expression.
- **Safer pasting:** a warning before pasting several lines or risky commands.
- **Workspace restore:** your tabs, splits and directories come back when you start again.
- **Shortcuts you can change**, with a check for conflicts.

## Requirements

- 64-bit Windows 10 version 1809 or later, or Windows 11. Development and testing are done on Windows 11.
- To build: Visual Studio 2026, or the Visual Studio Build Tools, with the **Desktop development with C++** workload.

Optional: Git for Windows in Program Files for Git Bash, the OpenSSH client for SSH, and WSL for Linux.

## Building

### Visual Studio

Open `Termi-nous.sln`, choose `Release | x64` and build. The program is written to `x64\Release\Termi-nous.exe`.

### CMake

From a *Developer Command Prompt for VS*, with CMake 3.21 or later and Ninja (both come with the C++ workload):

```bat
cmake --preset windows-x64-release
cmake --build out/build/windows-x64-release
ctest --test-dir out/build/windows-x64-release --output-on-failure
```

Use `windows-x64-debug` for a debug build.

There is no installer. `Termi-nous.exe` runs from wherever you put it.

## Using Termi-nous

Start `Termi-nous.exe` and the panel slides down.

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

Drag the sides, the bottom edge or the bottom corners of the panel to resize it.

Windows may put the notification area icon behind the `^` arrow. Drag it onto the taskbar to keep it in view.

### Session names

WSL sessions are named after their distribution, PowerShell sessions after their version, and SSH, telnet and serial sessions after the name you gave them. When several share a name they are numbered, such as *Web (1)* and *Web (2)*. Other sessions show the title their shell sets. `Ctrl+Shift+R` gives any session a name of your own.

### Selecting and pasting

- Drag to select. Hold `Alt` while dragging to select a block.
- Right-click copies the selection, or pastes if there is none.
- `Ctrl`+click opens a web address, or a file and line number in your editor.

## Keyboard shortcuts

All of these can be changed under **Settings > Shortcuts**. The first three work in every program, and the rest in the panel.

| Shortcut | Action |
|---|---|
| `Ctrl+Alt+~` | Show or hide the terminal |
| `Ctrl+Alt+Space` | Settings |
| `Ctrl+Alt+F1` to `F12` | Open a tab's submenu |
| `Ctrl+Shift+P` | Command palette |
| `Ctrl+Shift+T` | Session launcher |
| `Ctrl+Shift+N` | New session of the default shell |
| `Ctrl+Shift+A` / `S` / `G` | New Command Prompt / Windows PowerShell / Git Bash as administrator |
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
| `Ctrl+Shift+H` / `Y` | Clipboard history / command history |
| `Ctrl+Shift+F` | Find |
| `Ctrl+Shift+E` | Export output to a file |
| `Shift+PgUp` / `Shift+PgDn` | Scroll a page |
| `Ctrl+Shift+Home` / `End` | Scroll to the top / bottom |
| `Ctrl+Shift+Up` / `Down` | Previous / next command's output (needs shell integration) |
| `Ctrl+=` / `Ctrl+-` / `Ctrl+0` | Larger / smaller / normal text |
| `Ctrl+Shift+Space` | Turn auto-hide on or off |
| `Alt+Enter` | Full screen |
| `Ctrl+Shift+Enter` | Focus mode (hide the tabs) |
| `Ctrl+Shift+M` | Privacy mode (mask IP addresses and secrets) |
| `Ctrl+Shift+L` | Remote files sidebar, for SSH sessions |
| `Ctrl+,` | Open `settings.json` |

If another program already holds one of the first three, Termi-nous takes it over with a keyboard hook while it is running.

## Settings

Press `Ctrl+Alt+Space`.

- **General:** which tabs to show and in what order, auto-hide, and which monitor to use. A hidden tab takes up no shortcut key. If a session of that kind is open, its tab is shown at the end until you close it.
- **Hosts:** SSH and telnet hosts. SSH hosts can have a user name and key file. Passwords are never stored.
- **Tunnels:** port forwards through a saved SSH host. See [SSH tunnels](#ssh-tunnels).
- **Serial:** named serial configurations, with a fixed port or *Ask each time*.
- **Shortcuts:** select an action, click the box and press the new keys.

Everything is kept in `%APPDATA%\Termi-nous\settings.json`, which may contain comments and trailing commas. The dialog changes only the settings you change. Use *Reload settings.json* in the command palette after editing the file by hand. The open tabs are kept in `workspace.json` next to it.

### settings.json

| Setting | Default | Meaning |
|---|---|---|
| `defaultProfile` | `"Windows PowerShell"` | Shell for new sessions |
| `fontFace`, `fontSize` | `"Cascadia Mono"`, `12` | Terminal font |
| `scrollback` | `10000` | Lines kept for each pane |
| `padding` | `6` | Space around the text |
| `cursorBlink` | `true` | Blinking cursor |
| `theme` | `"dark"` | `dark`, `light` or `highContrast` |
| `backdrop`, `opacity` | `"none"`, `1.0` | `none`, `mica` or `acrylic`; 0.2 to 1 |
| `copyOnSelect` | `false` | Copy as soon as text is selected |
| `pasteWarnings` | `true` | Warn before risky pastes |
| `clipboardHistory` | `true` | Remember what is copied, until exit |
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
| `logDirectory` | `Documents\Termi-nous Logs` | Where recordings go |
| `hosts`, `tunnels`, `serialPorts`, `tftp` | | Written by the dialogs |
| `profiles`, `defaults` | | Your own profiles, and settings they all share |
| `schemes` | | Your own colour schemes. *Campbell*, *One Half Light*, *High Contrast* and *Dracula* are built in |
| `triggers` | | Regular expressions to highlight or be notified about |
| `commands` | | Commands to list in the palette |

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

Windows PowerShell, PowerShell 7 and PowerShell 7 Preview from `Program Files` can also be opened as administrator. Copies from the Store, the .NET tool or Scoop can't: they live in folders your own account can change, so running them as administrator would let any program you run gain those rights.

## Remote files (SFTP)

Press `Ctrl+Shift+L` in an SSH session, or choose *Toggle Remote Files Sidebar* in the command palette, to show the files on its host beside the terminal. The sidebar follows the shell: when you `cd`, it goes there too. It knows where the shell is from OSC 7, or from the `user@host: ~/folder` title that most Linux prompts set. You can browse elsewhere in the meantime; the next `cd` brings it back.

- **Double-click** a folder to open it, or a file to download it to your Downloads folder. A name that is already there gets a number, such as *report (2).pdf*.
- **Drop files or folders** from Explorer onto the sidebar, or use its upload button, to upload them to the folder shown. Before uploading a folder it says how many files and how much that is, and asks; it also asks before replacing anything already there. A folder that is already there is merged with the one uploaded: files with the same names are replaced, and others are kept.
- **Drag** a file or folder out of the sidebar into Explorer, or onto the desktop, to copy it there. Explorer is told the names and sizes straight away, and each file is downloaded when it is dropped, so nothing is fetched while you are still dragging. Termi-nous waits while the files come down.
- **Right-click** to download a file or a whole folder, here or somewhere else, upload a folder, rename, delete, make a folder, or copy a remote path.
- The buttons along the top go up a folder, refresh, upload and close. A transfer shows its progress at the bottom, with a button to cancel it.

The sidebar opens its own SSH connection, with the same host, user, port and key as the session. If it needs a password or a key's passphrase, a small box asks for it; see [Passwords for tunnels and files](#passwords-for-tunnels-and-files). Sessions that run a command of their own, such as `ssh host -t tmux`, can't show their files. Links inside folders are skipped rather than followed, and remote names that Windows doesn't allow, such as `what?.txt`, are saved with `_` in place of the characters it refuses.

## SSH tunnels

A tunnel forwards a port through one of your saved SSH hosts, without a terminal:

- **Local:** a port on this computer leads to an address the server can reach, such as a database behind it.
- **Remote:** a port on the server leads back to an address this computer can reach.
- **Dynamic:** a SOCKS proxy on this computer, with connections made from the server.

Add them on the *Tunnels* page of the settings, or with *Add a tunnel...* in the SSH menu. The SSH menu lists each tunnel with its state: *Off*, *Connecting*, *Open*, *Retrying* or *Failed*. Choose one to start or stop it. *Stop All SSH Tunnels* in the command palette stops them all. A tunnel that drops is tried again after 2 seconds, then 4, 8 and so on up to once a minute. A banner says when one opens, drops or fails, and why.

A tunnel that needs a password, a key's passphrase or a decision about a new host key asks in a small box; see [Passwords for tunnels and files](#passwords-for-tunnels-and-files). A refused or cancelled login, or a host key that isn't accepted, stops the tunnel; other problems, such as a port in use or the server being unreachable, are retried.

```jsonc
"tunnels": [
  { "name": "Database", "host": "Web", "type": "local", "listenPort": 15432, "targetHost": "db", "targetPort": 5432, "autoStart": true },
  { "name": "Proxy", "host": "Web", "type": "dynamic", "listenPort": 1080 },
  { "name": "Preview", "host": "Web", "type": "remote", "listenPort": 8080, "targetHost": "localhost", "targetPort": 3000 }
]
```

`bindAddress` sets the address to listen on, such as `*` for all of them. Without it, only this computer (or, for a remote tunnel, the server itself) can connect.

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
- **A new host key:** the box shows its fingerprint and asks whether to trust it. *Yes* adds it to `~/.ssh/known_hosts`, as `ssh` would in a terminal.
- **Cancel** refuses the login, and the tunnel stops rather than asking again.

Each new connection asks again: a tunnel that reconnects, or the sidebar for another host. A key loaded into the SSH agent avoids being asked at all.

## Administrator shells

Command Prompt, PowerShell (see [PowerShell versions](#powershell-versions) for which ones) and Git Bash can be opened as administrator from their submenus. They are marked **ADMIN** in the submenu and the pane's header. Windows asks for approval, depending on its User Account Control settings.

Termi-nous itself stays unelevated. It starts a hidden elevated copy of itself, which runs the shell and relays its input and output over private named pipes. Each end checks that the other is the process it expects. The elevated copy runs only those shells, from System32 or Program Files. Administrator sessions are never started by settings, and come back as ordinary ones after a restart.

Before relying on this, know that:

- Termi-nous's window isn't elevated, so another program running as you could send keystrokes to an administrator shell while it is open. A separate elevated window doesn't have this weakness.
- Your PowerShell profile and `~/.bashrc` run with administrator rights, as in any elevated shell.
- Broadcast input also types into administrator panes in the same tab.

## Limitations

- **Telnet isn't encrypted.** Anyone on the network path can read it, including passwords.
- **Serial sessions** haven't been tested with real hardware.
- **SSH passwords** are asked for by the OpenSSH client. Key passphrases have been tested, in SSH tabs and through the password box for tunnels and the sidebar; password logins themselves haven't.

[progress.MD](progress.MD) lists what is done and planned, and [features.MD](features.MD) is the full specification, much of which is still to come.

## Development

| File | Contents |
|---|---|
| `src/Terminal` | Terminal emulator (portable) |
| `src/Json`, `src/Utf.h` | JSON with comments, text encoding (portable) |
| `src/Config` | Settings, profiles, shortcuts, finding shells |
| `src/Workspace` | Tabs, sections, split panes, saving the workspace |
| `src/Session` | Panes, and shells in a pseudoconsole; serial ports |
| `src/Telnet` | Telnet protocol and sessions |
| `src/Elevated` | Administrator shells and their helper |
| `src/SerialPorts` | Finding serial ports |
| `src/KeyHook` | Shortcuts that other programs hold |
| `src/Renderer` | Drawing with Direct2D and DirectWrite |
| `src/AppWindow`, `src/TabBar` | The terminal window; the tab bar, panel and hotkeys |
| `src/SettingsDialog` | Settings |
| `tests/core_tests.cpp` | Unit tests |

The tests cover the emulator, settings, sections, shortcuts, the telnet protocol and the workspace. On Windows they also run real shells and telnet connections on the local machine. A test-only CMake build is meant to work on other systems:

```sh
cmake -B build -DTERMINOUS_TESTS_ONLY=ON
cmake --build build
ctest --test-dir build
```
