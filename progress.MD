# Termi-nous Development Progress

How to use and build Termi-nous is in [readme.MD](readme.MD). The full specification is [features.MD](features.MD).

## Done

### Foundation
- [x] **Text and JSON** ([Utf.h](src/Utf.h), [Json.cpp](src/Json.cpp)): UTF-8/16/32 conversion; JSONC parser (comments, trailing commas) and serializer. Saving settings changes single keys and keeps the rest of the file, with its comments.
- [x] **Terminal emulator** ([Terminal.cpp](src/Terminal.cpp)): main and alternate screens, scrollback, resizing, CSI/ESC/OSC sequences, styles with 16, 256 and 24-bit colours, DEC graphics, wide characters. Shell integration (OSC 133), working directory (OSC 7, OSC 9;9), titles (OSC 0/2). Search, and line and block text extraction. Private CSI sequences are kept apart from their ordinary namesakes. Colon-separated style parameters; single, double, curly, dotted and dashed underlines, with underline colours (SGR 58 and 59). Synchronized output (mode 2026, held back in [SyncGate.cpp](src/SyncGate.cpp) for up to a second), focus reporting (mode 1004), mode queries (DECRQM), OSC 8 hyperlinks, OSC 9 and OSC 777 notifications, OSC 9;4 progress (a thin bar along the pane's header and its section's tab: green, red for an error, yellow when paused, and a moving piece when busy without a percentage), and the Kitty keyboard protocol ([KittyKeys.cpp](src/KittyKeys.cpp)): its flags pushed, popped, set and queried, and keys sent its way with flags 1 and 8, such as Shift+Enter as `CSI 13;2u`.
- [x] **Settings and discovery** ([Config.cpp](src/Config.cpp)): `%APPDATA%\Termi-nous\settings.json`, profile inheritance, colour schemes, triggers, quick commands, shortcuts with conflict detection. Finds Command Prompt, WSL distributions and PowerShell: Windows PowerShell (64 and 32-bit), and PowerShell 6 and later from Program Files (side-by-side versions and previews), the Microsoft Store, the .NET tool and Scoop.

### Sessions
- [x] **Local shells** ([Session.cpp](src/Session.cpp)): ConPTY sessions with environment, startup command, exit detection and safe shutdown. A shell closed while still starting no longer causes a Windows error message.
- [x] **Pane features**: regex triggers, command history, asciicast v2 recording, output export.
- [x] **WSL**: sessions named after their distribution.
- [x] **SSH** hosts, through the OpenSSH client, and those in `~/.ssh/config` ([SSH plugin](plugins/ssh/SshPlugin.cpp)). Values are checked so that they can't be taken for options.
- [x] **SSH tunnels** ([Tunnels.cpp](plugins/ssh/Tunnels.cpp)): local, remote and SOCKS forwards through saved SSH hosts, each a hidden `ssh -N` in a job object. Its log shows when the forward is open or why it failed; dropped tunnels reconnect after 2 s, doubling to once a minute. Started and stopped from the SSH menu, which shows their state, or automatically on start. ssh's standard output goes to NUL, as `ssh -N` closes it once the forwards are up, which ended the log pipe when the two shared a handle.
- [x] **SFTP** ([Sftp.cpp](plugins/ssh/Sftp.cpp)): an SFTP version 3 client over `ssh -s ... sftp`, on a worker thread, with 16 reads or writes in flight. Lists, downloads, uploads, renames, deletes and makes folders, and copies whole folders both ways, skipping links.
- [x] **Passwords without a terminal** ([main.cpp](src/main.cpp), [SettingsDialog.cpp](src/SettingsDialog.cpp), [SshCommon.cpp](plugins/ssh/SshCommon.cpp)): tunnels and the sidebar run ssh with Termi-nous as its askpass program (`SSH_ASKPASS_REQUIRE=force`), which asks for passwords and passphrases, and whether to trust new host keys, in a small box.
- [x] **TFTP server** ([Tftp.cpp](plugins/tftp/Tftp.cpp), [TftpWindow.cpp](plugins/tftp/TftpWindow.cpp)): RFC 1350 with the block size, transfer size, timeout and window size options, octet and netascii. A thread and port for each transfer, resending when a device goes quiet, confined to the served folder; uploads replace files only when complete, and only if allowed. A window to start and stop it, with a live list of transfers, a green TFTP mark on the tab bar while it runs, and a Windows Firewall rule on request.
- [x] **Telnet** ([Telnet.cpp](plugins/telnet/Telnet.cpp)): built-in client with echo, window size and terminal type negotiation, and its own saved hosts. A connection's thread keeps the plugin loaded until it ends, so it can be unloaded while a host name is still being looked up.
- [x] **Serial** ([SerialSession.cpp](plugins/serial/SerialSession.cpp), [SerialPorts.cpp](plugins/serial/SerialPorts.cpp)): line settings, flow control, delays, local echo; paced sending on its own thread; saved configurations with a fixed port or one chosen each time.
- [x] **Administrator shells** ([Elevated.cpp](src/Elevated.cpp)): Command Prompt, every PowerShell found (Windows PowerShell and its 32-bit copy, every version under Program Files, the Store's from its package folder, the .NET tool and Scoop) and Git Bash, through an elevated helper limited to them. Marked `ADMIN`, never restored elevated. A plugin can ask for one of these, but only Termi-nous decides what runs.

### Plugins
- [x] **Plugin interface** ([TermiNousPlugin.h](include/TermiNousPlugin.h)): a plain C table that each DLL returns from `TnGetPlugin`. Plugins add sections, profiles, submenu rows, commands with default shortcuts, choices made when a profile opens (such as a serial port, or a folder to start in, which the plugin can ask for itself), tab bar marks, modeless windows, a side panel, and sessions of their own. They read and write single keys of `settings.json`.
- [x] **Loading and unloading** ([Plugins.cpp](src/Plugins.cpp), [PluginHost.cpp](src/PluginHost.cpp)): from the `plugins` folder at start, and from the Plugins page of the settings while running, remembered in `disabledPlugins`. Unloading asks before closing the plugin's own sessions, and leaves shells it only started running.
- [x] **Built in only:** Command Prompt, PowerShell, WSL and custom profiles. **Plugins:** [AI Agents](plugins/agents) (found in Windows and, when asked, in WSL; started in a folder chosen each time), [Containers](plugins/containers) (running Docker and Podman containers, looked for again when the menu opens), [DOSBox](plugins/dosbox) (DOSBox, DOSBox-X and DOSBox Staging found where installers put them, or named in settings; a folder or a saved game as `C:`, with more drives and startup commands; DOSBox's window shown in its pane, started hidden (Staging) or over Termi-nous (DOSBox-X and DOSBox, which can't start hidden) so that it shows nowhere else, its frame kept off, popped out and put back from the command palette), [Everything Search](plugins/everything) (Everything's IPC; paths typed into the session as its shell wants them, `cd`, a new session there, open, show in Explorer; the Windows Search fallback is still to do), [Password Managers](plugins/vault) (Credential Manager, 1Password's `op` and Bitwarden's `bw`, typed as keystrokes into the session alone, kept out of the command history and wiped; KeePassXC is still to do), [Git Bash](plugins/gitbash), [Serial](plugins/serial), [SSH](plugins/ssh) (hosts, tunnels, SFTP and the files sidebar), [Telnet](plugins/telnet) and the [TFTP server](plugins/tftp). Settings saved before the split are read where they were and moved on the next save.

### Interface
- [x] **Drop-down panel** ([TabBar.cpp](src/TabBar.cpp)): a tab bar with the terminal attached, sliding together at the top of the active monitor. Auto-hide or pinned, resizable, hidden over full-screen programs, aware of each monitor's scaling.
- [x] **Section tabs**: one per kind of session (PowerShell, Command Prompt and WSL, then the plugins' such as Git Bash, Serial, Telnet and SSH, then custom profiles), with a submenu and an F key. They can be reordered and hidden. Sessions that share a name are numbered.
- [x] **Split panes** ([Workspace.cpp](src/Workspace.cpp)): splitting, directional focus, resizing by key and mouse, zoom, broadcast, saved layout.
- [x] **Rendering** ([Renderer.cpp](src/Renderer.cpp)): Direct2D and DirectWrite, text aligned to the cell grid, fallback fonts, selection, search and trigger highlights, privacy mode.
- [x] **Settings dialog** ([SettingsDialog.cpp](src/SettingsDialog.cpp)): General, Shortcuts and Plugins pages. The plugins have their own windows: SSH Hosts and Tunnels, Telnet Hosts, Serial Ports and TFTP Server.
- [x] **Remote files sidebar** ([FilesPanel.cpp](plugins/ssh/FilesPanel.cpp)): the SSH plugin's side panel, a child window drawn with Direct2D, beside the active SSH session, following its folder (OSC 7, or the `user@host: folder` title most prompts set). Double-click to open folders and download files to Downloads; drop files or folders on it to upload, after saying how much a folder holds; drag files and folders out into Explorer (as virtual files, downloaded on drop: [SftpDrag.cpp](plugins/ssh/SftpDrag.cpp)); right-click to download files or folders, here or elsewhere, rename, delete, make a folder or copy the path. Shows transfer progress, which can be cancelled.
- [x] **Shortcuts**: all can be changed. Global ones use a keyboard hook ([KeyHook.cpp](src/KeyHook.cpp)) if another program holds them.
- [x] **Windows integration** ([AppWindow.cpp](src/AppWindow.cpp)): notification area icon and notifications, clipboard history, paste protection, smart links, dropped files with WSL path translation, dark mode and backdrops.

### Build and tests
- [x] Visual Studio solution and CMake build, without warnings at `/W4`.
- [x] Each plugin is its own project in the solution and target in CMake, built into `plugins` next to the program; its workings are also a static library for the tests.
- [x] [Unit tests](tests/core_tests.cpp), including real ConPTY and telnet sessions.

## Testing

Also tried in the running program on Windows 11. What hasn't been tried yet is listed in [remaining_tests.MD](remaining_tests.MD).

| Area | State |
|---|---|
| PowerShell, Command Prompt, Git Bash, WSL (Ubuntu, Fedora) | Tested |
| PowerShell versions | Windows PowerShell 64 and 32-bit, PowerShell 7.7 from the Microsoft Store |
| Administrator shells | Tested, with Windows set to approve without asking. The approval prompt itself is untested |
| Every PowerShell as administrator | The PowerShell menu offering *(Administrator)* for Windows PowerShell, its 32-bit copy and PowerShell 7 (Store); the Store one running elevated from `Program Files\WindowsApps\Microsoft.PowerShell_7.7.0.0_x64__8wekyb3d8bbwe`, and the 32-bit one from SysWOW64 (`Is64BitProcess` False), both in the Administrators role. Unit tests for the names the helper accepts, refusing `..`, slashes, spaces, other packages and other places |
| SSH | Key and passphrase logins, refused logins, disconnecting. Password login is untested |
| SSH tunnels | Local, remote and SOCKS forwards against a test server; an unknown host key, a port in use, starting and stopping from the menu, the server going away and coming back, no ssh left running after exit |
| Remote files | Against a test server through both OpenSSH clients: following `cd`, opening folders, the up button, downloads (checked byte for byte), making a folder; whole folders both ways (from the menu and the folder picker), the upload question and replacing. Dragging out: the shell's own drop target, as Explorer uses on a drop, copied a folder with nothing fetched until the drop; an actual mouse drag hasn't been tried by a test. Dropping files on the sidebar is untested |
| Askpass | Both OpenSSH clients: a new host key, then a key passphrase, directly and through a tunnel and the sidebar; cancelling stops a tunnel without asking again. Password logins untested (the test server can't check passwords) |
| TFTP server | Against Windows' curl and a test client over loopback: downloads (plain, larger blocks, no options, an exact multiple of the block size, netascii), uploads, refusals (outside the folder, existing files, uploads off, a port in use), resending to a device that misses a block; the window, the bar mark and banners in the running program. Not tried with a real network device or across a network; the firewall button hasn't been pressed by a test |
| Telnet | Login, full-screen programs, resizing, disconnecting |
| Serial | Settings and errors only. Untested with a device |
| Panel, monitors, mixed scaling, full-screen programs | Tested at 100% and 150% |
| Splits, selection, copy and paste | Tested |
| Settings dialog | Tested. Keyboard navigation in it is mostly untested |
| Plugins | Each one unloaded and loaded again while running: its tab, menus, commands and windows go and come back, its own sessions are closed after asking, Git Bash and SSH tabs keep running, tunnels stop and autostart again, the TFTP server releases its port, the sidebar's connection ends, and the DLL leaves the process. Settings from before the split (telnet hosts in `hosts`, serial profiles) are read and moved |
| Password Managers | In the running program: the window, finding an entry, and typing a test credential from Windows Credential Manager into Command Prompt. Unit tests: parsing what `op` and `bw` print, and a secret reaching a shell without entering the command history. Neither `op` nor `bw` is installed here, so they are untested |
| Everything Search | In the running program, with Everything 1.4: searching, inserting a path into Command Prompt (quoted, as it holds a `+`), and `cd /d` to its folder. Paths for WSL, Git Bash and PowerShell in unit tests only. Opening a session there, Open and Show in folder untested |
| AI Agents | In the running program: the tab, GitHub Copilot CLI found in Windows, the choice of folder, and looking in two WSL distributions, which found nothing there once Windows installs seen through WSL's `/mnt/c` stopped counting. No agent has been started by a test |
| Containers | In the running program with Docker installed but not running: the menu says so. With Docker running: the list of running containers and *Look again*; a shell in a Debian container (bash); a shell in a container whose bash was removed (`/usr/bin/dash`, as sh); that container stopped, its session ending (code 137) and the list dropping it on the next look. Podman is untested (not installed) |
| DOSBox | DOSBox Staging 0.83.1 in the running program: found where winget installs it; a saved game's folder (with a space in its name) mounted as `C:` and its command run (DOS wrote the file it was told to); its window in the pane, the pane's size, inside the terminal's window on monitor 1 and nowhere else; popped out and put back; hidden with its tab and shown again; closing the tab closing it; `exitAfter` ending the session. The same with DOSBox-X 2026.12.01 (from `C:\DOSBox-X`) and DOSBox 0.74-3 (from Program Files (x86)): each found, each on monitor 1 only, DOSBox-X filling the pane and the original DOSBox drawn at the pane's size, its `stdout.txt` kept out of the game's folder. For all three: started from the menu with a recent folder as `C:`, two side by side in a split tab, and a pane zoomed (the other hidden); keys posted to DOSBox Staging's window typed a command (DOS wrote its file). With a stand-in (`tests/fake_dosbox.cpp`) and `"embed": false`: Enter bringing its window forward. Unit tests for the command line and settings |
| Terminal features for agents | Unit tests for each. In the running program: an OSC 8 link of a refused kind (`ms-settings:`) refused on `Ctrl`+click; an OSC 777 notification from a background tab marking it (*Bell*); focus reports reaching bash in WSL through ConPTY (`ESC [ O` on leaving the pane, `ESC [ I` on coming back); progress at 60% and then an error, on the pane's header and its tab; with the Kitty keyboard protocol on, Shift+Enter, Ctrl+Enter and Esc reaching bash in WSL as `CSI 13;2u`, `CSI 13;5u` and `CSI 27u` |
| Inline images | In the running program: a PNG through OSC 1337 from WSL, 60 cells wide, with the text going on below it; Sixel over telnet (three coloured bands); privacy mode hiding the PNG. Sixel from WSL doesn't arrive: Windows' pseudoconsole doesn't pass it on. Unit tests for base64, image sizes, iTerm2 arguments, sizing, Sixel decoding and where images go |
| Kitty graphics | Over telnet: the support query answered (`i=31;OK`), a PNG sent in 4096-byte pieces shown 30 cells wide, three raw RGB pixels shown in 12 x 2 cells, and the PNG shown again by its id. From WSL nothing arrives, as with Sixel. Unit tests for the query, PNG and RGB, pieces, quiet replies, the cursor staying (`C=1`), showing by id, refusing compression, files and unknown ids, deleting by id and all, and other APC strings ignored |
| Output Inspector | In the running program, in Windows PowerShell (no shell integration, so read from the screen): JSON printed on one line with the prompt around it, as a tree (first level open) and as a table of its `.items`; the filter (`db`) leaving the matching branch, opened; closed with Esc (IDCANCEL) and opened again with `Ctrl+Shift+I`; YAML (keys and values, nested mappings and a list); CSV with a quoted comma, from *Screen*; a PowerShell `Format-Table` (numbers right-aligned); and the message when nothing reads. Unit tests for the JSON, YAML, delimited and column readers, picking which a text is (with prompts around it), tables from lists of objects, jq paths, labels and sorting |
| One copy at a time | Starting it again while it runs: the new copy exits at once, and the running one shows its terminal again |
| Session Finished notification | Windows receives it. Not seen on screen by a test |
| PowerShell 7 from Program Files, light and high contrast themes, backdrops, drag and drop | Untested |

## Known issues

None known. Fixed most recently: SSH tunnels being taken for dropped as soon as they opened, and restarted, colon-separated style parameters (curly and double underlines, colours written with colons), the terminal resizing when a menu opens in focus mode, panel sizes rounded to whole percentages, and long serial delays holding up the interface.

## Next

- [x] **Phase 2**: SSH tunnels, SFTP, the remote files sidebar with folders and dragging out, and passwords without a terminal.
- [ ] **Phase 3: AI assistant**: chat and prompt translation with local or cloud models, secret redaction and per-session permission.
- [ ] **Phase 4: remote desktops and serial transfers**: RDP and VNC in tabs; hex view and X/Y/ZMODEM for serial sessions.
- [x] **Phase 5: graphics and structured output**: Sixel, iTerm2 images ([Images.cpp](src/Images.cpp)), the Kitty graphics protocol, and the [Output Inspector](plugins/inspector) plugin for JSON, YAML, CSV and column tables (plugin API 3: `GetSessionText`, and side panels that take turns).

In the specification but not yet in a phase:

- [ ] Detaching tabs and panes into their own windows
- [ ] Explorer menu, Jump Lists, Snap Layouts
- [ ] Secret vault, SSH key management, audit logging
- [ ] Comparing panes, foldable command blocks
- [x] Plugins
- [ ] Shared connection books, finding containers and VMs
- [ ] Screen reader support
