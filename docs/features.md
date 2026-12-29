# Features

## The panel and windows

- **Drop-down panel** on the monitor with the focused window, the one with the mouse pointer, or a fixed one. It can slide away by itself or stay in view.
- **One tab per kind of session**, with multi-resolution icons for every built-in shell and plugin, and a submenu of its open sessions and the new ones you can start. Drag tabs horizontally on the tab bar to reorder them (saved to `sectionOrder`), or reorder and hide them in Settings.
- **Split panes** with zoom, resizing, pane swapping (drag a pane's header onto another pane, or *Swap Active Pane with Next Pane*), and typing into several panes at once.
- **Detached windows:** tear out any tab (*Detach Active Tab into New Window*) or split pane (drag a pane's header outside the panel, or *Detach Active Pane into New Window*) into its own resizable Windows 11 window (with native title bar, Snap Layouts, per-monitor DPI, split panes, selection, clipboard, drag-and-drop and UI Automation), and merge it back as a tab (`Ctrl+Shift+M`, system menu, or *Merge Detached Window Back into Main Window* / *Merge All Detached Windows Back*) or as a split pane into the active tab (*Merge Detached Window into Active Tab as Split Pane*). Detached sessions are included when saving `workspace.json` on exit.
- **Workspace restore:** your tabs, splits and directories come back when you start again.
- **[Shortcuts you can change](keyboard-shortcuts.md)**, with a check for conflicts.
- **Unified Settings & About screen:** scrollable vertical navigation rail with 24×24 icons uniting General, More Settings (every other setting of `settings.json`, searchable), searchable Shortcuts, Plugins, About (GNU GPLv3 link, copyright and third-party licenses), and every loaded plugin's own settings tab.
- **Updates** from the GitHub releases: *Check for Updates...* shows what changed, then downloads the installer, checks its SHA-256 and installs it, Termi-nous closing while it runs and starting again afterwards. It also looks once a day by itself, and says *Click here to update* when there is one. See [Updates](using.md#updates).

## Shells and programs

- **Shells:** Command Prompt, every installed WSL distribution, and every version of PowerShell are found automatically. See [PowerShell versions](using.md#powershell-versions). Without a distribution, *Install WSL...* [installs one](using.md#installing-wsl).
- **[Git Bash](plugins/gitbash.md)** (plugin), found where Git for Windows puts it.
- **Administrator shells** next to ordinary ones, clearly marked.
- **[Containers](plugins/containers.md)** (plugin): a shell in any running Docker or Podman container, and starting and stopping them.
- **[DOSBox](plugins/dosbox.md)** (plugin): DOS programs and games in a pane.

## Remote sessions

- **[SSH](plugins/ssh.md)** (plugin): saved hosts, tunnels, a sidebar of remote files, and uploading the files a pull request changed.
- **[Telnet](plugins/telnet.md)** (plugin): saved hosts, with a client of its own.
- **[Cloud & VMs](plugins/cloud.md)** (plugin): Hyper-V virtual machines, AWS Systems Manager, Azure Bastion and Google Cloud.
- **[Remote Desktop](plugins/rdp.md)** (plugin): Windows' own Remote Desktop, in a pane.
- **[VNC](plugins/vnc.md)** (plugin): VNC screens in a pane, with a client of its own.
- **[Serial ports](plugins/serial.md)** (plugin): saved by name, with all the usual line settings.
- **[RCON (Game Servers)](plugins/rcon.md)** (plugin): consoles of game servers.
- **[Web Consoles](plugins/webconsoles.md)** (plugin): the web pages of routers, storage and other devices, in a pane.
- **Production warnings & per-server remote timezones:** mark any remote host/profile as Production to display a persistent high-contrast red **⚠ PRODUCTION** banner and header/border, and configure a per-server remote timezone (`UTC`, `America/New_York`, `Europe/London`, `Asia/Tokyo`, `UTC+9`, etc.) to show the host's local time as a large clock at the top right of its terminal area (and over Remote Desktop and VNC screens), hidden while the mouse is near it. See [Production warnings and remote timezones](remote.md#production-warnings-and-remote-timezones).

## Files and transfers

- **File search** (built in): `Ctrl+Shift+J` (*Find Files...*) finds files and folders by name with Windows Search, together with a scan of the active session's folder. Several words, quoted phrases, `*` and `?` wildcards, `ext:`, `folder:` and `file:` work. The [Everything Search](plugins/everything.md) plugin can take over the search. Chosen paths are put into the terminal (translated for WSL and Git Bash, and quoted as the shell needs), `cd`'d to, opened in a new session, opened, shown in Explorer, copied, or [uploaded over SSH](plugins/ssh.md#the-remote-files-sidebar-sftp).
- **[FTP](plugins/ftp.md)** (plugin): the files on FTP servers in a window, over TLS unless a site is set to plain FTP.
- **[Network Scanner](plugins/scanner.md)** (plugin): the computers on a network and their open ports, added as hosts in a click or two.
- **[Network Map](plugins/netmap.md)** (plugin): your hosts as a map of what is connected to what.
- **[TFTP server](plugins/tftp.md)** (plugin): loads firmware and configurations onto network devices, and saves them back.
- **File transfers** over [serial](plugins/serial.md#file-transfers) and [telnet](plugins/telnet.md#file-transfers): XMODEM, YMODEM and ZMODEM.

## AI

- **[AI agents](plugins/agents.md)** (plugin): Claude Code, Codex CLI, Gemini CLI and others, each started in the folder you choose, and chats with local models.
- **[AI Assistant](plugins/assistant.md)** (plugin): a chat with Claude, Gemini or a local model beside the terminal.
- **[Letting AI agents control Termi-nous](ai-agents.md)**: an agent that you let in with a code can open tabs, run commands, read their output and change settings, and asks you first in production and administrator sessions. Off unless you turn it on.

## Text and output

- **Terminal emulation:** 24-bit colour, single, double, curly, dotted and dashed underlines in their own colours (SGR 58), alternate screen, wide characters and emoji, scrollback, lines re-wrapped to a new width when a pane is resized or the text size changes, and shell integration through OSC 7, 9;9 and 133, which Termi-nous turns on itself in PowerShell and Command Prompt. A command's output can be folded away to one line and unfolded again. What AI agents and other modern programs use: synchronized output (mode 2026), so that updates show whole; focus reporting (mode 1004); the Kitty keyboard protocol, so that keys such as Shift+Enter reach them as themselves; hyperlinks (OSC 8), opened with `Ctrl`+click when they lead to the web, mail or a local file; progress (OSC 9;4), shown as a thin bar along the pane's header and its tab; and notifications (OSC 9 and OSC 777), which mark the session's tab and, when you are in another program, show as Windows notifications.
- **[Output Inspector](plugins/inspector.md)** (plugin): JSON, YAML, CSV, tables and Markdown from a session, in a panel beside the terminal.
- **Inline images:** PNG, JPEG, GIF and BMP sent with iTerm2's `OSC 1337 File=` (as `imgcat` does), sized as the image is or in cells, pixels or a share of the pane, Sixel, and the Kitty graphics protocol (PNG or raw RGB and RGBA pixels, sent whole or in pieces, shown at their own size or in cells, shown again by id, deleted, and the query programs use to check for it; compressed images and images read from files are refused). They scroll with the text, and privacy mode hides them. Sixel and Kitty graphics don't get through Windows' pseudoconsole, so they show in telnet and serial sessions but not in shells, WSL or SSH; images sent with OSC 1337 show in all of them.
- **Text tools:** line and block selection, search, clipboard history, links to web addresses and files, and highlighting by regular expression.

## Passwords and safety

- **[Password managers](plugins/vault.md)** (plugin): types a password from your password manager into the session in use.
- **Settings in a git repository:** upload the settings files to a private repository when you ask, after a check for secrets, and restore them from it, on this computer or another, after a look at what changes and with copies of the old files. See [Settings in a git repository](settings.md#settings-in-a-git-repository).
- **Safer pasting:** a warning before pasting several lines or risky commands.

## Plugins

- **Plugins:** each plugin is a DLL that can be loaded and unloaded from the settings while Termi-nous runs, and you can [write your own](plugin-api.md). See [Plugins](plugins.md).
