# Features

## The panel and windows

- **Drop-down panel** on the monitor with the focused window, the one with the mouse pointer, or a fixed one. It can slide away by itself or stay in view.
- **One tab per kind of session**, with multi-resolution icons for every built-in shell and plugin, and a submenu of its open sessions and the new ones you can start. Drag tabs horizontally on the tab bar to reorder them (saved to `sectionOrder`), or reorder and hide them in Settings.
- **Split panes** with zoom, resizing, pane swapping (drag a pane's header onto another pane, or *Swap Active Pane with Next Pane*), and typing into several panes at once.
- **Detached windows:** tear out any tab (*Detach Active Tab into New Window*) or split pane (drag a pane's header outside the panel, or *Detach Active Pane into New Window*) into its own resizable Windows 11 window (with native title bar, Snap Layouts, per-monitor DPI, split panes, selection, clipboard, drag-and-drop and UI Automation), and merge it back as a tab (`Ctrl+Shift+M`, system menu, or *Merge Detached Window Back into Main Window* / *Merge All Detached Windows Back*) or as a split pane into the active tab (*Merge Detached Window into Active Tab as Split Pane*). Detached sessions are included when saving `workspace.json` on exit.
- **Workspace restore:** your tabs, splits and directories come back when you start again.
- **Shortcuts you can change**, with a check for conflicts.
- **Unified Settings & About screen:** scrollable vertical navigation rail with 24×24 icons uniting General, searchable Shortcuts, Plugins, About (GNU GPLv3 link, copyright and third-party licenses), and every loaded plugin's own settings tab.
- **Updates** from the GitHub releases: *Check for Updates...* shows what changed, then downloads the installer, checks its SHA-256 and installs it, Termi-nous closing while it runs and starting again afterwards. It also looks when it starts, at most once a day, and says *Click here to update* when there is one. See [Updates](using.md#updates).

## Shells and programs

- **Shells:** Command Prompt, every installed WSL distribution, and every version of PowerShell are found automatically. See [PowerShell versions](using.md#powershell-versions).
- **[Git Bash](plugins/gitbash.md)** (plugin), found where Git for Windows puts it.
- **Administrator shells** next to ordinary ones, clearly marked.
- **[Containers](plugins/containers.md)** (plugin): a shell in any running Docker or Podman container, from the Containers tab. It uses bash if the container has it, and sh if not. The tab's menu also has, as things stand: *Start Docker* when the engine isn't running (through `docker desktop start`, or by opening Docker Desktop when its CLI can't; Podman's machine through `podman machine start`), *Stop Docker* when it is (asking first when containers are running, as they stop too), and for each container *Stop* while it runs or *Start* when it doesn't, with its status beside it. The list is fetched again when you open the menu, and after starting the engine the tab keeps looking until it answers, showing *Starting Docker...* meanwhile. When starting or stopping the engine fails, the banner gives the engine's own error and its exit code (for example *Stopping Podman didn't work: podman-machine-default: VM does not exist (code 125)*).
- **[DOSBox](plugins/dosbox.md)** (plugin): DOSBox, DOSBox-X and DOSBox Staging in a pane of their own, with a folder of your choice, or a saved game's, as `C:`. See [DOSBox](tools.md#dosbox).

## Remote sessions

- **[SSH](plugins/ssh.md) and [telnet](plugins/telnet.md) hosts** (plugins) saved by name, with optional production warnings and per-server timezones. Hosts in `~/.ssh/config` are listed too. The telnet client is built in.
- **SSH tunnels** (SSH plugin): local, remote and SOCKS port forwards through a saved SSH host. They run in the background, can start with Termi-nous, and reconnect when the connection drops.
- **[Cloud & VMs](plugins/cloud.md)** (plugin): discovers running Hyper-V virtual machines (connecting via PowerShell Direct or `vmconnect`), AWS Systems Manager (`aws ssm start-session`), Azure Bastion / Azure CLI (`az network bastion ssh` with automatic bastion matching, or `az ssh vm`), and GCP IAP (`gcloud compute ssh --tunnel-through-iap`) in the background, refreshed when opening the tab's menu or via *Look for Hyper-V VMs and Cloud Targets*. Supports named cloud scopes (AWS profiles/regions, Azure subscriptions/locations, GCP projects/zones) and saved Cloud hosts with optional production markers and per-host timezones.
- **[Remote Desktop](plugins/rdp.md)** (plugin): RDP sessions in an RDP tab, through Windows' own Remote Desktop control, in their panes, with production warnings and per-host timezones. See [Remote Desktop](remote.md#remote-desktop).
- **[VNC](plugins/vnc.md)** (plugin): VNC sessions in a VNC tab, with a client of its own, in their panes, with production warnings and per-host timezones. See [VNC](remote.md#vnc).
- **[Serial ports](plugins/serial.md)** (plugin) saved by name, with all the usual line settings. A saved configuration can use a fixed port or ask which one to open.
- **[RCON (Game Servers)](plugins/rcon.md)** (plugin): Source/Minecraft/Factorio/CS2/Ark RCON consoles in an RCON tab with saved servers, credentials, production warnings and per-server timezones. See [RCON (Game Servers)](remote.md#rcon-game-servers).
- **[Web Consoles](plugins/webconsoles.md)** (plugin): saved web pages for managing things (routers, NAS, hypervisors, iLO/iDRAC, Home Assistant), each opened in a pane with WebView2. See [Web Consoles](remote.md#web-consoles).
- **Production warnings & per-server remote timezones:** mark any remote host/profile as Production to display a persistent high-contrast red **⚠ PRODUCTION** banner and header/border, and configure a per-server remote timezone (`UTC`, `America/New_York`, `Europe/London`, `Asia/Tokyo`, `UTC+9`, etc.) to show the host's local time as a large clock at the top right of its terminal area (and over Remote Desktop and VNC screens), hidden while the mouse is near it. See [Production warnings and remote timezones](remote.md#production-warnings-and-remote-timezones).

## Files and transfers

- **File search** (built in): `Ctrl+Shift+J` (*Find Files...*) finds files and folders by name with Windows Search, together with a scan of the active session's folder. Several words, quoted phrases, `*` and `?` wildcards, `ext:`, `folder:` and `file:` work. A plugin with a search of its own takes over while it can answer: the **[Everything Search](plugins/everything.md)** plugin does, across all drives with [Everything](https://www.voidtools.com/), while Everything runs (unless `"everything": { "useEverything": false }` is set). The search box placeholder and helper text dynamically reflect the active search provider (`Everything` vs `Windows Search & current folder` vs `Windows Search`). Chosen paths are put into the terminal (translated for WSL and Git Bash, and quoted as the shell needs), `cd`'d to, opened in a new session, opened, shown in Explorer, copied, or, in an SSH session, uploaded with *Upload to SFTP* to the folder the remote files sidebar shows for it (the sidebar opens, and asks first for a folder or a name already there, as a drop on it does). *Start Everything* in the command palette starts Everything when it is installed and not running.
- **Remote files & PR diff sync** (SSH plugin): a sidebar beside an SSH session lists the files on its host and follows the shell's folder (download, upload by dragging files onto it, rename, delete and make folders), plus *Diff PR & Upload Changed Files...* to diff a GitHub PR, local `git diff` or file list on disk against a remote directory and upload only changed files over SFTP. See [Remote files](remote.md#remote-files-sftp).
- **[FTP](plugins/ftp.md)** (plugin): the files on FTP servers in a window, over TLS (FTPS) unless a site is set to plain FTP: download, upload (also by dropping files onto it), rename, delete and make folders, with production warnings and per-site timezones. See [FTP](remote.md#ftp).
- **[TFTP server](plugins/tftp.md)** (plugin) for loading firmware and configurations onto network devices and saving them back, with a live list of transfers. See [TFTP server](remote.md#tftp-server).
- **File transfers** over serial and telnet: XMODEM, YMODEM and ZMODEM, sending and receiving, with ZMODEM downloads starting by themselves; and a hex view of what arrives. See [File transfers over serial and telnet](remote.md#file-transfers-over-serial-and-telnet).

## AI

- **[AI agents](plugins/agents.md)** (plugin): Claude Code, Codex CLI, Gemini CLI, GitHub Copilot CLI, Aider, OpenCode, Hermes, OpenClaw, Goose, OpenHands, Crush, Amp, Kimi CLI, Qwen Code, DeepSeek and the OmniRoute router, installed in Windows or in WSL, each started in the folder you choose; and chats with the local models Ollama and llama.cpp have, with llama.cpp's server for the AI Assistant. See [AI agents](tools.md#ai-agents).
- **[AI Assistant](plugins/assistant.md)** (plugin): a chat with Claude, Gemini or a local model (Ollama, LM Studio, Foundry Local, llama.cpp) beside the terminal, one chat for each terminal, shown the session's output with secrets masked, and commands suggested from a description and typed at the prompt for you to run. See [AI Assistant](tools.md#ai-assistant).

## Text and output

- **Terminal emulation:** 24-bit colour, single, double, curly, dotted and dashed underlines in their own colours (SGR 58), alternate screen, wide characters and emoji, scrollback, lines re-wrapped to a new width when a pane is resized or the text size changes, and shell integration through OSC 7, 9;9 and 133, which Termi-nous turns on itself in PowerShell and Command Prompt. A command's output can be folded away to one line and unfolded again. What AI agents and other modern programs use: synchronized output (mode 2026), so that updates show whole; focus reporting (mode 1004); the Kitty keyboard protocol, so that keys such as Shift+Enter reach them as themselves; hyperlinks (OSC 8), opened with `Ctrl`+click when they lead to the web, mail or a local file; progress (OSC 9;4), shown as a thin bar along the pane's header and its tab; and notifications (OSC 9 and OSC 777), which mark the session's tab and, when you are in another program, show as Windows notifications.
- **[Output Inspector](plugins/inspector.md)** (plugin): JSON, YAML, CSV, column tables and Markdown from a session, in a panel beside the terminal. See [Output Inspector](tools.md#output-inspector).
- **Inline images:** PNG, JPEG, GIF and BMP sent with iTerm2's `OSC 1337 File=` (as `imgcat` does), sized as the image is or in cells, pixels or a share of the pane, Sixel, and the Kitty graphics protocol (PNG or raw RGB and RGBA pixels, sent whole or in pieces, shown at their own size or in cells, shown again by id, deleted, and the query programs use to check for it; compressed images and images read from files are refused). They scroll with the text, and privacy mode hides them. Sixel and Kitty graphics don't get through Windows' pseudoconsole, so they show in telnet and serial sessions but not in shells, WSL or SSH; images sent with OSC 1337 show in all of them.
- **Text tools:** line and block selection, search, clipboard history, links to web addresses and files, and highlighting by regular expression.

## Passwords and safety

- **[Passwords](plugins/vault.md)** (plugin): `Ctrl+Shift+U` types a password or user name from a password manager into the session in use, such as at a login or `sudo` prompt, and lets you save new credentials directly into Windows Credential Manager, Secret Vault, 1Password, Bitwarden, KeePassXC or Keeper. See [Password managers](passwords-and-logs.md#password-managers).
- **Safer pasting:** a warning before pasting several lines or risky commands.

## Plugins

- **Plugins:** each plugin is a DLL that can be loaded and unloaded from the settings while Termi-nous runs, and you can [write your own](plugin-api.md). See [Plugins](plugins.md).
