# Plugins

Command Prompt, PowerShell, WSL and your own profiles are part of Termi-nous. Everything else comes from a plugin: a DLL in the `plugins` folder next to `Termi-nous.exe`, loaded when Termi-nous starts.

## The plugins

| Plugin | File | What it adds |
|---|---|---|
| [AI Agents](plugins/agents.md) ([help](../plugins/agents/HELP.MD)) | `agents.dll` | The AI Agents tab: AI coding agents installed in Windows or WSL, each started in a folder you choose, and chats with Ollama's and llama.cpp's local models |
| [DOSBox](plugins/dosbox.md) ([help](../plugins/dosbox/HELP.MD)) | `dosbox.dll` | The DOSBox tab: DOSBox, DOSBox-X and DOSBox Staging, with a folder or a saved game as C: |
| [Containers](plugins/containers.md) ([help](../plugins/containers/HELP.MD)) | `containers.dll` | The Containers tab: a shell in each running Docker or Podman container, and starting and stopping the containers and the engine |
| [Cloud & VMs](plugins/cloud.md) ([help](../plugins/cloud/HELP.MD)) | `cloud.dll` | The Cloud & VMs tab: running Hyper-V VMs, AWS SSM, Azure Bastion / Azure CLI and GCP IAP targets |
| [Everything Search](plugins/everything.md) ([help](../plugins/everything/HELP.MD)) | `everything.dll` | Find Files searching all drives with Everything, while it runs, instead of the built-in Windows Search |
| [Output Inspector](plugins/inspector.md) ([help](../plugins/inspector/HELP.MD)) | `inspector.dll` | JSON, YAML, CSV, column tables and Markdown from a session, as a tree or a table |
| [Git Bash](plugins/gitbash.md) ([help](../plugins/gitbash/HELP.MD)) | `gitbash.dll` | The Git Bash tab, and Git Bash as administrator |
| [Python](plugins/python.md) ([help](../plugins/python/HELP.MD)) | `python.dll` | The Python tab: Python's interactive prompt for each version installed in Windows (python.org, Microsoft Store, conda, pyenv-win, uv, Scoop, the PATH) and in WSL |
| [AI Assistant](plugins/assistant.md) ([help](../plugins/assistant/HELP.MD)) | `assistant.dll` | The AI Assistant panel, suggested commands, and the assistant's settings |
| [VNC](plugins/vnc.md) ([help](../plugins/vnc/HELP.MD)) | `vnc.dll` | The VNC tab: VNC sessions with a client of its own, in their panes, and the VNC Hosts window |
| [Remote Desktop](plugins/rdp.md) ([help](../plugins/rdp/HELP.MD)) | `rdp.dll` | The RDP tab: Remote Desktop sessions through Windows' own Remote Desktop control, in their panes, and the Remote Desktop Hosts window |
| [Password Managers](plugins/vault.md) ([help](../plugins/vault/HELP.MD)) | `vault.dll` | Typing and saving passwords across Windows Credential Manager, Secret Vault, 1Password, Bitwarden, KeePassXC, Dashlane and Keeper |
| [Network Map](plugins/netmap.md) ([help](../plugins/netmap/HELP.MD)) | `netmap.dll` | The Network Map tab: your hosts arranged as you like, what each is and what it is connected to, by hand or from SNMP and UniFi and Omada controllers, and their open ports opened in the right tabs |
| [Network Scanner](plugins/scanner.md) ([help](../plugins/scanner/HELP.MD)) | `scanner.dll` | The Network Scanner window: the computers on a network, their open ports and what is probably on them, each added as a host for the other plugins in a click or two |
| [RCON](plugins/rcon.md) ([help](../plugins/rcon/HELP.MD)) | `rcon.dll` | The RCON tab: Source/Minecraft/Factorio/CS2/Ark game server RCON consoles and saved server manager |
| [Web Consoles](plugins/webconsoles.md) ([help](../plugins/webconsoles/HELP.MD)) | `webconsoles.dll` | The Web Consoles tab: saved web pages for managing things, each in a WebView2 pane |
| [Serial](plugins/serial.md) ([help](../plugins/serial/HELP.MD)) | `serial.dll` | The Serial tab, saved serial configurations, the Serial Ports window, file transfers and the hex view |
| [SSH](plugins/ssh.md) ([help](../plugins/ssh/HELP.MD)) | `ssh.dll` | The SSH tab, saved hosts and those in `~/.ssh/config`, tunnels, remote files sidebar and PR diff SFTP sync |
| [Telnet](plugins/telnet.md) ([help](../plugins/telnet/HELP.MD)) | `telnet.dll` | The Telnet tab, its client, the Telnet Hosts window, file transfers and the hex view |
| [FTP](plugins/ftp.md) ([help](../plugins/ftp/HELP.MD)) | `ftp.dll` | FTP sites and their files, over TLS or plain |
| [TFTP Server](plugins/tftp.md) ([help](../plugins/tftp/HELP.MD)) | `tftp.dll` | The TFTP server and its window |

Each plugin's *help* says how to use each function, which values its settings take and which they don't, and what it is good for. Its name links to its full reference: what it adds, its windows, commands and settings, the files and programs it uses, its security checks, troubleshooting, and how it is tested.

## Turning plugins on and off

**Settings > Plugins** lists all 21 plugins with their icons. Untick one to unload it at once, and tick it to load it again; Termi-nous remembers which are off. Each loaded plugin also appears as its own vertical tab on the left side of the Settings dialog. Unloading a plugin takes away its tab, menus, commands and windows. Sessions it runs itself, such as serial, telnet, VNC and Remote Desktop, are closed after asking; sessions it only started, such as Git Bash or SSH in a terminal, keep running. Unloading the SSH plugin stops its tunnels. The TFTP server won't unload while a transfer is under way.

## Writing a plugin

A plugin is a DLL that exports one function, `TnGetPlugin`, returning a table of what it offers: tabs, sessions, commands, windows, panels, settings and more. The interface is plain C. The [Plugin API](plugin-api.md) has a [first plugin](plugin-api.md#a-first-plugin) to build and try, [the rules](plugin-api.md#the-rules), and every function.
