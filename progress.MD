# Termi-nous Development Progress

How to use and build Termi-nous is in [readme.MD](readme.MD). The full specification is [features.MD](features.MD).

## Done

### Foundation
- [x] **Text and JSON** ([Utf.h](src/Utf.h), [Json.cpp](src/Json.cpp)): UTF-8/16/32 conversion; JSONC parser (comments, trailing commas) and serializer. Saving settings changes single keys and keeps the rest of the file, with its comments.
- [x] **Terminal emulator** ([Terminal.cpp](src/Terminal.cpp)): main and alternate screens, scrollback, resizing, CSI/ESC/OSC sequences, styles with 16, 256 and 24-bit colours, DEC graphics, wide characters. Shell integration (OSC 133), working directory (OSC 7, OSC 9;9), titles (OSC 0/2). Search, and line and block text extraction. Private CSI sequences are kept apart from their ordinary namesakes. Colon-separated style parameters; single, double, curly, dotted and dashed underlines, with underline colours (SGR 58 and 59).
- [x] **Settings and discovery** ([Config.cpp](src/Config.cpp)): `%APPDATA%\Termi-nous\settings.json`, profile inheritance, colour schemes, triggers, quick commands, shortcuts with conflict detection. Finds Command Prompt, Git Bash, WSL distributions, `~/.ssh/config` hosts, and PowerShell: Windows PowerShell (64 and 32-bit), and PowerShell 6 and later from Program Files (side-by-side versions and previews), the Microsoft Store, the .NET tool and Scoop.

### Sessions
- [x] **Local shells** ([Session.cpp](src/Session.cpp)): ConPTY sessions with environment, startup command, exit detection and safe shutdown. A shell closed while still starting no longer causes a Windows error message.
- [x] **Pane features**: regex triggers, command history, asciicast v2 recording, output export.
- [x] **WSL**: sessions named after their distribution.
- [x] **SSH** hosts, through the OpenSSH client. Values are checked so that they can't be taken for options.
- [x] **SSH tunnels** ([Tunnels.cpp](src/Tunnels.cpp)): local, remote and SOCKS forwards through saved SSH hosts, each a hidden `ssh -N` in a job object. Its log shows when the forward is open or why it failed; dropped tunnels reconnect after 2 s, doubling to once a minute. Started and stopped from the SSH menu, which shows their state, or automatically on start.
- [x] **SFTP** ([Sftp.cpp](src/Sftp.cpp)): an SFTP version 3 client over `ssh -s ... sftp`, on a worker thread, with 16 reads or writes in flight. Lists, downloads, uploads, renames, deletes and makes folders, and copies whole folders both ways, skipping links.
- [x] **Passwords without a terminal** ([main.cpp](src/main.cpp), [SettingsDialog.cpp](src/SettingsDialog.cpp)): tunnels and the sidebar run ssh with Termi-nous as its askpass program (`SSH_ASKPASS_REQUIRE=force`), which asks for passwords and passphrases, and whether to trust new host keys, in a small box.
- [x] **TFTP server** ([Tftp.cpp](src/Tftp.cpp), [TftpWindow.cpp](src/TftpWindow.cpp)): RFC 1350 with the block size, transfer size, timeout and window size options, octet and netascii. A thread and port for each transfer, resending when a device goes quiet, confined to the served folder; uploads replace files only when complete, and only if allowed. A window to start and stop it, with a live list of transfers, a green TFTP mark on the tab bar while it runs, and a Windows Firewall rule on request.
- [x] **Telnet** ([Telnet.cpp](src/Telnet.cpp)): built-in client with echo, window size and terminal type negotiation.
- [x] **Serial** ([Session.cpp](src/Session.cpp), [SerialPorts.cpp](src/SerialPorts.cpp)): line settings, flow control, delays, local echo; paced sending on its own thread; saved configurations with a fixed port or one chosen each time.
- [x] **Administrator shells** ([Elevated.cpp](src/Elevated.cpp)): Command Prompt, PowerShell (Windows PowerShell, PowerShell 7 and 7 Preview) and Git Bash, through an elevated helper limited to them. Marked `ADMIN`, never restored elevated.

### Interface
- [x] **Drop-down panel** ([TabBar.cpp](src/TabBar.cpp)): a tab bar with the terminal attached, sliding together at the top of the active monitor. Auto-hide or pinned, resizable, hidden over full-screen programs, aware of each monitor's scaling.
- [x] **Section tabs**: one per kind of session (PowerShell, Command Prompt, Git Bash, WSL, Serial, Telnet, SSH, then custom profiles), with a submenu and an F key. They can be reordered and hidden. Sessions that share a name are numbered.
- [x] **Split panes** ([Workspace.cpp](src/Workspace.cpp)): splitting, directional focus, resizing by key and mouse, zoom, broadcast, saved layout.
- [x] **Rendering** ([Renderer.cpp](src/Renderer.cpp)): Direct2D and DirectWrite, text aligned to the cell grid, fallback fonts, selection, search and trigger highlights, privacy mode.
- [x] **Settings dialog** ([SettingsDialog.cpp](src/SettingsDialog.cpp)): General, Hosts, Tunnels, Serial and Shortcuts pages.
- [x] **Remote files sidebar** ([FileSidebar.cpp](src/FileSidebar.cpp)): beside the active SSH session, following its folder (OSC 7, or the `user@host: folder` title most prompts set). Double-click to open folders and download files to Downloads; drop files or folders on it to upload, after saying how much a folder holds; drag files and folders out into Explorer (as virtual files, downloaded on drop: [SftpDrag.cpp](src/SftpDrag.cpp)); right-click to download files or folders, here or elsewhere, rename, delete, make a folder or copy the path. Shows transfer progress, which can be cancelled.
- [x] **Shortcuts**: all can be changed. Global ones use a keyboard hook ([KeyHook.cpp](src/KeyHook.cpp)) if another program holds them.
- [x] **Windows integration** ([AppWindow.cpp](src/AppWindow.cpp)): notification area icon and notifications, clipboard history, paste protection, smart links, dropped files with WSL path translation, dark mode and backdrops.

### Build and tests
- [x] Visual Studio solution and CMake build, without warnings at `/W4`.
- [x] [Unit tests](tests/core_tests.cpp), including real ConPTY and telnet sessions.

## Testing

Also tried in the running program on Windows 11:

| Area | State |
|---|---|
| PowerShell, Command Prompt, Git Bash, WSL (Ubuntu, Fedora) | Tested |
| PowerShell versions | Windows PowerShell 64 and 32-bit, PowerShell 7.7 from the Microsoft Store |
| Administrator shells | Tested, with Windows set to approve without asking. The approval prompt itself is untested |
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
| Session Finished notification | Windows receives it. Not seen on screen by a test |
| PowerShell 7 from Program Files, light and high contrast themes, backdrops, drag and drop | Untested |

## Known issues

None known. Fixed most recently: colon-separated style parameters (curly and double underlines, colours written with colons), the terminal resizing when a menu opens in focus mode, panel sizes rounded to whole percentages, and long serial delays holding up the interface.

## Next

- [x] **Phase 2**: SSH tunnels, SFTP, the remote files sidebar with folders and dragging out, and passwords without a terminal.
- [ ] **Phase 3: AI assistant**: chat and prompt translation with local or cloud models, secret redaction and per-session permission.
- [ ] **Phase 4: remote desktops and serial transfers**: RDP and VNC in tabs; hex view and X/Y/ZMODEM for serial sessions.
- [ ] **Phase 5: graphics and structured output**: Sixel, Kitty and iTerm2 images; an inspector for JSON, YAML and CSV.

In the specification but not yet in a phase:

- [ ] Detaching tabs and panes into their own windows
- [ ] Explorer menu, Jump Lists, Snap Layouts
- [ ] Secret vault, SSH key management, audit logging
- [ ] Comparing panes, foldable command blocks
- [ ] Plugins, shared connection books, finding containers and VMs
- [ ] Screen reader support
