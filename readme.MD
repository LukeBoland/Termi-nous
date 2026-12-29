# Termi-nous

[![Build](https://github.com/LukeBoland/Termi-nous/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/LukeBoland/Termi-nous/actions/workflows/build.yml?query=branch%3Amain)
[![Wiki](https://github.com/LukeBoland/Termi-nous/actions/workflows/wiki.yml/badge.svg?branch=main)](https://github.com/LukeBoland/Termi-nous/actions/workflows/wiki.yml?query=branch%3Amain)
[![Release](https://img.shields.io/github/v/release/LukeBoland/Termi-nous)](https://github.com/LukeBoland/Termi-nous/releases/latest)
[![Windows 10 (1809 or later) and 11](https://img.shields.io/badge/Windows-10%20%281809%2B%29%20%7C%2011-blue)](#install)
[![License: GPL-3.0](https://img.shields.io/github/license/LukeBoland/Termi-nous)](LICENSE)

A drop-down terminal for Windows. A bar of tabs and a terminal slide down from the top of the screen when you need them, and back up when you don't.

Each tab holds one kind of session. PowerShell, Command Prompt and WSL are built in, and [21 plugins](#plugins) add the rest, from SSH and Remote Desktop to AI agents. Termi-nous is a native C++20 program for Windows, built on ConPTY, Direct2D and DirectWrite.

## What it does

- **Shells:** every PowerShell version and WSL distribution you have, Command Prompt, Git Bash and Python, as administrator too where that makes sense.
- **Remote sessions:** SSH with tunnels and a files sidebar, Remote Desktop, VNC, Telnet, serial ports, containers, and Hyper-V and cloud machines. Hosts can be marked as production, with a red warning, and show their local time.
- **Files and network:** FTP, a TFTP server, a network scanner, a map of your network, game server consoles (RCON), and web pages for managing devices.
- **AI:** coding agents such as Claude Code and Codex CLI in tabs of their own, and an assistant beside the terminal that uses Claude, Gemini or a local model.
- **Working in the terminal:** split panes, windows you can tear off, search in all sessions, folding of command output, inline images, and JSON, YAML and tables shown as trees and tables.
- **Safety:** warnings before risky pastes, passwords typed from your password manager, and secrets masked in logs and exports.

The [full list of features](docs/features.md) has the details.

## Install

Download the newest `.msi` from the [Releases](https://github.com/LukeBoland/Termi-nous/releases) page and run it. Termi-nous can look for [updates](docs/using.md#updates) itself afterwards.

It needs 64-bit Windows 10 version 1809 or later, or Windows 11. Some tabs need another program: Git for Windows for Git Bash, the OpenSSH client for SSH, and WSL for Linux.

To build it yourself, see [Building and development](docs/development.md).

### Code signing and SmartScreen

The installer and `Termi-nous.exe` aren't code-signed, so Windows can't say who made them. Microsoft Defender SmartScreen may show *Windows protected your PC* when you run the installer. If you downloaded it from the Releases page above, choose *More info*, then *Run anyway*. When Windows then asks for permission, it gives the publisher as unknown.

You can [check the download](docs/using.md#installing-code-signing-and-smartscreen) against the SHA-256 on its release page first. On a PC with Smart App Control turned on, Windows may block Termi-nous with no way to allow it.

## First steps

Start Termi-nous and the panel slides down.

| To | Do this |
|---|---|
| Show or hide the panel | `Ctrl+Alt+~` (the key left of `1`; no Shift) |
| Open a tab's menu | `Ctrl+Alt+F1` to `F12`, or click the tab |
| Find any command | `Ctrl+Shift+P` |
| Split the pane right / down | `Alt+Shift+=` / `Alt+Shift+-` |
| Copy / paste | `Ctrl+Shift+C` / `Ctrl+Shift+V` |
| Close a pane or session | `Ctrl+Shift+W` |
| Open settings | `Ctrl+Alt+Space` |
| Exit | Right-click the notification area icon |

All the [keyboard shortcuts](docs/keyboard-shortcuts.md) can be changed.

## Plugins

Each can be turned on and off in Settings while Termi-nous runs.

| Plugin | What it adds |
|---|---|
| [AI Agents](docs/plugins/agents.md) | Claude Code, Codex CLI, Gemini CLI and other coding agents, and chats with local models |
| [AI Assistant](docs/plugins/assistant.md) | A chat beside the terminal with Claude, Gemini or a local model, and suggested commands |
| [Cloud & VMs](docs/plugins/cloud.md) | Hyper-V virtual machines, and machines on AWS, Azure and Google Cloud |
| [Containers](docs/plugins/containers.md) | Shells in Docker and Podman containers, and starting and stopping them |
| [DOSBox](docs/plugins/dosbox.md) | DOS programs and games in a pane |
| [Everything Search](docs/plugins/everything.md) | Finding files on all drives with Everything |
| [FTP](docs/plugins/ftp.md) | Files on FTP servers, over TLS or plain FTP |
| [Git Bash](docs/plugins/gitbash.md) | Git for Windows' bash, as administrator too |
| [Network Map](docs/plugins/netmap.md) | Your hosts as a map of what is connected to what, by hand or from SNMP and UniFi or Omada controllers, with their ports a click away |
| [Network Scanner](docs/plugins/scanner.md) | The computers on a network and their open ports, added as hosts for the other plugins |
| [Output Inspector](docs/plugins/inspector.md) | JSON, YAML, CSV, tables and Markdown from a session, as a tree or a table |
| [Password Managers](docs/plugins/vault.md) | Typing and saving passwords with Windows Credential Manager, 1Password, Bitwarden, KeePassXC and others |
| [Python](docs/plugins/python.md) | The interactive prompt of every Python installed |
| [RCON](docs/plugins/rcon.md) | Consoles of game servers such as Minecraft and Counter-Strike 2 |
| [Remote Desktop](docs/plugins/rdp.md) | Remote Desktop sessions in panes |
| [Serial](docs/plugins/serial.md) | Serial ports, with file transfers and a hex view |
| [SSH](docs/plugins/ssh.md) | SSH hosts, tunnels, keys, and a sidebar for remote files |
| [Telnet](docs/plugins/telnet.md) | Telnet hosts, with file transfers and a hex view |
| [TFTP Server](docs/plugins/tftp.md) | Firmware and configurations for network devices |
| [VNC](docs/plugins/vnc.md) | VNC sessions in panes |
| [Web Consoles](docs/plugins/webconsoles.md) | Web pages for managing routers, NAS boxes and servers, in panes |

Each page is the plugin's full reference, and links to its shorter help. You can also [write your own](docs/plugin-api.md).

## Letting AI agents use Termi-nous

An AI agent on your PC can open tabs, run commands and read what they print, once you turn access on and give it a code: see [Letting AI agents control Termi-nous](docs/ai-agents.md). Its instructions are a skill, `SKILL.md`, in the folder Termi-nous is installed in (from version 0.1.28). To install the skill, run one of these in PowerShell:

**Claude Code:**

```powershell
Copy-Item 'C:\Program Files\Termi-nous\SKILL.md' (New-Item -ItemType Directory -Force "$HOME\.claude\skills\termi-nous")
```

**Codex, Gemini CLI, GitHub Copilot CLI, Antigravity, Cursor, OpenCode, Goose, Qwen Code and OpenClaw:**

```powershell
Copy-Item 'C:\Program Files\Termi-nous\SKILL.md' (New-Item -ItemType Directory -Force "$HOME\.agents\skills\termi-nous")
```

[As a skill](docs/ai-agents.md#as-a-skill) has each agent's folders, how to check that it is there, and what to do with other agents.

## Documentation

| Read this | For |
|---|---|
| [Using Termi-nous](docs/using.md) | The panel, sessions, selecting and pasting, workspaces, folding output, the command line, and updates |
| [Keyboard shortcuts](docs/keyboard-shortcuts.md) | Every shortcut of Termi-nous itself, and how to change them |
| [Settings](docs/settings.md) | The Settings window, every setting in `settings.json`, colours, pictures and icons |
| [Remote hosts](docs/remote.md) | What all hosts share: production warnings, the host lookup list, and sharing hosts with a team |
| [Passwords and logs](docs/passwords-and-logs.md) | The Secret Vault, session recording, audit logs, and the error log |
| [Letting AI agents control Termi-nous](docs/ai-agents.md) | Turning it on, letting an agent in with a code, what it asks, and stopping it; and the [guide the agents follow](docs/agent-guide.md) |
| [Plugins](docs/plugins.md) | Every plugin, each with a page for everything about it, and turning them on and off |
| [Plugin API](docs/plugin-api.md) | Writing a plugin: a first one to try, the rules, and every function |
| [Building and development](docs/development.md) | Building, packaging, tests, and what is in each source file |

**When something goes wrong,** press *Help* on the error, or look in the [help file](HELP.MD). *Open Error Log* in the command palette shows the reasons for recent failures.

## Good to know

- **Telnet and plain FTP aren't encrypted.** Anyone on the network path can read them, passwords included.
- **Serial sessions** haven't been tested with real hardware.
- **Administrator shells** have a [weakness to know about](docs/using.md#administrator-shells): other programs running as you could type into them.

## License

Copyright © 2026 Luke Boland. Termi-nous is licensed under the [GNU General Public License v3.0 or later](LICENSE) (`GPL-3.0-or-later`). Each of the [plugins](#plugins) is licensed separately under the same license, with a `LICENSE` file in its own folder.

### Third-Party Inclusions & Attributions

- **Microsoft Windows Console ConPTY** (`conpty.dll`, `OpenConsole.exe`): from [microsoft/terminal](https://github.com/microsoft/terminal), MIT-licensed ([third_party/conpty/LICENSE](third_party/conpty/LICENSE)).
- **Microsoft Visual C++ Redistributable Runtime**: bundled in the Windows MSI installer under the Microsoft Visual Studio Software License Terms.
- **Icons & Brand Marks**: Git and Docker icons are adapted from [Simple Icons](https://simpleicons.org) (CC0 1.0 Universal); the Git Logo by Jason Long is licensed under CC BY 3.0; original generic shell, protocol, and utility icons are Copyright © 2026 Luke Boland (`GPL-3.0-or-later`). All third-party product names and trademarks belong to their respective owners.
