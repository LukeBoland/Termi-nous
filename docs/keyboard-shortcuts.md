# Keyboard shortcuts

The first three work in every program, and the rest in the panel. All of them can be changed:

- **Termi-nous's own shortcuts, and those of the loaded plugins:** under **Settings > Shortcuts**, or in `keybindings` in [settings.json](settings.md#settingsjson).
- **The three that work in every program:** on the same page, or with `globalHotkey`, `settingsHotkey`, `tabSwitchFKeys` and `tabSwitchModifier`.
- **A plugin's usual shortcut** isn't used while something else has it.

[Every command](#every-command-and-its-name) lists the names to use, and [how to write a shortcut](#writing-a-shortcut-in-settingsjson) the keys.

## In every program

| Shortcut | Action |
|---|---|
| `Ctrl+Alt+~` | Show or hide the terminal |
| `Ctrl+Alt+Space` | Settings |
| `Ctrl+Alt+F1` to `F12` | Open a tab's submenu. With more than 12 tabs, `F1` and `F12` scroll the tabs one at a time |

If another program already holds one of the first three, Termi-nous takes it over with a keyboard hook while it is running.

## Sessions

| Shortcut | Action |
|---|---|
| `Ctrl+Shift+P` | Command palette (type to filter; Enter or a click runs a command, Esc or a click outside closes it). The command under the mouse is highlighted and the pointer becomes a hand |
| `Ctrl+Shift+T` | Session launcher |
| `Ctrl+Shift+N` | New session of the default shell |
| `Ctrl+Shift+A` / `S` / `G` | New Command Prompt / Windows PowerShell / [Git Bash](plugins/gitbash.md) (plugin) as administrator |
| `Ctrl+Tab` / `Ctrl+Shift+Tab` | Next / previous session |
| `Ctrl+Shift+R` | Rename session |
| `Ctrl+Shift+W` | Close pane or session |

## Panes

| Shortcut | Action |
|---|---|
| `Alt+Shift+=` / `Alt+Shift+-` | Split right / down |
| `Ctrl+Shift+D` | Duplicate pane |
| `Alt+Arrow` | Go to the pane in that direction |
| `Ctrl+Shift+O` | Go to the next pane |
| `Alt+Shift+Arrow` | Move the pane divider |
| `Ctrl+Shift+Z` | Zoom pane |
| `Ctrl+Shift+B` | Type into all panes (broadcast) |

## Copying and finding

| Shortcut | Action |
|---|---|
| `Ctrl+Shift+C` / `V` | Copy / paste |
| `Ctrl+Shift+H` / `Y` | Clipboard history / command history (kept for profiles with `"commandHistory": true`, for shells without their own) |
| `Ctrl+Shift+F` | Find |
| `Ctrl+Alt+Shift+F` | Find in all sessions: the matching lines of every pane of every session, each with its session's name; choose one to go there, with the search carried on in that pane |
| `Ctrl+Shift+E` | Export output to a file |

## Scrolling and command output

| Shortcut | Action |
|---|---|
| `Shift+PgUp` / `Shift+PgDn` | Scroll a page |
| `Ctrl+Shift+Home` / `End` | Scroll to the top / bottom |
| `Ctrl+Shift+Up` / `Down` | Previous / next command's output (needs shell integration) |
| `Ctrl+Shift+,` | Fold or unfold the last command's output (needs [shell integration](using.md#shell-integration-and-folding-output)) |
| `Ctrl+Shift+.` | Run the last command again, at an empty prompt (needs shell integration) |

## The view

| Shortcut | Action |
|---|---|
| `Ctrl+=` / `Ctrl+-` / `Ctrl+0` | Larger / smaller / normal text |
| `Ctrl+Shift+Space` | Turn auto-hide on or off |
| `Ctrl+Shift+K` | Pin the panel to its monitor, or let it follow |
| `Alt+Enter` | Full screen |
| `Ctrl+Shift+Enter` | Focus mode (hide the tabs). While it is on, a banner at the top centre of the terminal says *Click here to leave Focus Mode* |
| `Ctrl+Shift+M` | Privacy mode (mask IP addresses and secrets) |

## Plugins and files

| Shortcut | Action |
|---|---|
| `Ctrl+Shift+L` | Remote files sidebar, for [SSH](plugins/ssh.md) sessions (plugin) |
| `Ctrl+Shift+J` | Find files (Windows Search, or Everything when [its plugin](plugins/everything.md) answers) |
| `Ctrl+Shift+X` | Open or close the [AI Assistant](plugins/assistant.md) (plugin) |
| `Ctrl+Shift+U` | Type a password from a [password manager](plugins/vault.md) (plugin) |
| `Ctrl+Shift+I` | Inspect output as JSON, YAML or a table ([plugin](plugins/inspector.md)) |
| `Ctrl+,` | Open `settings.json` |

## In a detached window

A detached window has these shortcuts, which can't be changed:

| Shortcut | Action |
|---|---|
| `Ctrl+Shift+M` | Merge the window back into the panel as a tab |
| `Ctrl+Shift+C` / `V` | Copy / paste |
| `Ctrl+Shift+D`, `Alt+Shift+=` | Split right |
| `Alt+Shift+-` | Split down |
| `Ctrl+Shift+W` | Close pane |
| `Ctrl+Shift+O` | Go to the next pane |
| `Ctrl+Shift+Z` | Zoom pane |
| `Ctrl+=` / `Ctrl+-` / `Ctrl+0` | Larger / smaller / normal text |
| `Shift+PgUp` / `Shift+PgDn` | Scroll a page |

## Writing a shortcut in settings.json

```jsonc
"keybindings": {
  "reloadSettings": "ctrl+alt+r",   // give a command a shortcut
  "ssh.hosts": "ctrl+alt+h",        // a plugin's command: its id, a dot, the command
  "toggleBroadcast": "none"         // take a shortcut away
}
```

Join the parts with `+`. Capitals don't matter. Choose *Reload settings.json* in the command palette afterwards.

| Part | Correct | Incorrect | Why |
|---|---|---|---|
| Held keys | `ctrl`, `alt`, `shift`, `win` (or `control`, `super`) | `cmd`, `altgr` | Only these are known. |
| Letters, digits | `a` to `z`, `0` to `9` | `é` | Hold `ctrl`, `alt` or `win` with one, or you can't type it any more. |
| Function keys | `f1` to `f24` | `f25` | |
| Other keys | `tab`, `enter`, `esc`, `space`, `backspace`, `insert`, `delete`, `home`, `end`, `pgup`, `pgdn`, `left`, `right`, `up`, `down` | `return`, `arrowleft` | Spelled as here. |
| Signs | `=`, `-`, `,`, `.`, `/`, `;`, `'`, `[`, `]`, `\\` | `?` | The key's sign without `shift`. In JSON, `\` is written twice. |
| The key left of `1` | `` ` ``, `~` | | |
| None | `"none"` | leaving the line out | Without a line, the default shortcut stays. |

A shortcut that can't be read is left out, with the message *Invalid key binding for ...*. Two commands on the same keys give *Shortcut conflict: ...*; that check knows only the shortcuts in `keybindings` and Termi-nous's own, not a plugin's default.

## Every command and its name

`Ctrl+Shift+P` lists the first and last of these tables. Any name can go in `keybindings`.

| In the palette | Action name | Default shortcut |
|---|---|---|
| *New Session / Tab Launcher...* | `newTab` | `Ctrl+Shift+T` |
| *New Default Tab* | `newDefaultTab` | `Ctrl+Shift+N` |
| *Split Pane Right (Horizontal)* | `splitRight` | `Alt+Shift+=` |
| *Split Pane Down (Vertical)* | `splitDown` | `Alt+Shift+-` |
| *Duplicate Active Pane* | `duplicatePane` | `Ctrl+Shift+D` |
| *Toggle Pane Zoom (Maximize)* | `zoomPane` | `Ctrl+Shift+Z` |
| *Toggle Synchronized Broadcast Input* | `toggleBroadcast` | `Ctrl+Shift+B` |
| *Focus Next Pane* | `focusNextPane` | `Ctrl+Shift+O` |
| *Rename Tab / Working Context...* | `renameTab` | `Ctrl+Shift+R` |
| *Save the Open Sessions as a Workspace...* | `saveWorkspace` | none |
| *Find in Scrollback...* | `find` | `Ctrl+Shift+F` |
| *Find in All Sessions...* | `findAll` | `Ctrl+Alt+Shift+F` |
| *Find Files...* | `findFiles` | `Ctrl+Shift+J` |
| *Compare This Pane with Another...* | `comparePanes` | none |
| *Copy the Selections of All Panes* | `copySelections` | none |
| *Compare the Selections of Two Panes* | `compareSelections` | none |
| *Fold or Unfold the Last Command's Output* | `toggleFold` | `Ctrl+Shift+,` |
| *Run the Last Command Again* | `rerunCommand` | `Ctrl+Shift+.` |
| *Copy the Last Command's Output* | `copyLastOutput` | none |
| *Copy the Last Command* | `copyLastCommand` | none |
| *Fold All Command Output* | `foldAll` | none |
| *Unfold All Command Output* | `unfoldAll` | none |
| *Clipboard History...* | `clipboardHistory` | `Ctrl+Shift+H` |
| *Check for Updates...* | `checkForUpdates` | none |
| *Session Command History...* | `commandHistory` | `Ctrl+Shift+Y` |
| *Export Active Session Output to File...* | `exportSession` | `Ctrl+Shift+E` |
| *Export All Sessions Output to File...* | `exportAllSessions` | none |
| *Save This Session as Text...* | `exportSessionRedacted` | none |
| *Save All Sessions as Text...* | `exportAllSessionsRedacted` | none |
| *Toggle Session Recording (Asciicast)* | `toggleRecording` | none |
| *Open Session Logs Folder* | `openLogsFolder` | none |
| *Secret Vault...* | `secretVault` | none |
| *All Hosts...* | `allHosts` | none |
| *Upload Settings to a Git Repository...* | `uploadSettings` | none |
| *Restore Settings from a Git Repository...* | `restoreSettings` | none |
| *Export Connection Book to File...* | `exportConnectionBook` | none |
| *Import Connection Book from File...* | `importConnectionBook` | none |
| *Sync Shared Connection Books* | `syncConnectionBooks` | none |
| *Toggle Auto-Hide Tab Bar* | `toggleTabBar` | `Ctrl+Shift+Space` |
| *Toggle Pin Panel to This Monitor* | `togglePinMonitor` | `Ctrl+Shift+K` |
| *Detach Active Tab into New Window* | `detachTab` | none |
| *Detach Active Pane into New Window* | `detachPane` | none |
| *Merge Detached Window Back into Main Window* | `reattachWindow` | none |
| *Merge Detached Window into Active Tab as Split Pane* | `reattachAsPane` | none |
| *Merge All Detached Windows Back* | `reattachAllWindows` | none |
| *Swap Active Pane with Next Pane* | `swapNextPane` | none |
| *Pop Out or Put Back the Window in This Pane* | `togglePopOut` | none |
| *Toggle Distraction-Free Focus Mode* | `toggleFocusMode` | `Ctrl+Shift+Enter` |
| *Toggle Privacy / Screen-Share Mode* | `togglePrivacyMode` | `Ctrl+Shift+M` |
| *Toggle Fullscreen* | `toggleFullscreen` | `Alt+Enter` |
| *New Command Prompt as Administrator* | `newElevatedTab` | `Ctrl+Shift+A` |
| *New Windows PowerShell as Administrator* | `newElevatedPowerShellTab` | `Ctrl+Shift+S` |
| *Settings...* | `settings` | `Ctrl+Alt+Space` (`settingsHotkey`) |
| *About Termi-nous...* | `about` | none |
| *Open settings.json in Editor* | `openSettings` | `Ctrl+,` |
| *Reload settings.json* | `reloadSettings` | none |
| *Open Error Log* | `openErrorLog` | none |
| *Help on the Last Error* | `lastErrorHelp` | none |
| *Import Profiles and Colour Schemes from Windows Terminal* | `importWindowsTerminal` | none |
| *Choose a Background Picture...* | `chooseBackgroundImage` | none |
| *Remove the Background Picture* | `removeBackgroundImage` | none |
| *Export This Pane's Colour Scheme...* | `exportColorScheme` | none |
| *Import Colour Schemes from a File...* | `importColorSchemes` | none |
| *Choose Icon Pack...* | `chooseIconPack` | none |
| *Import Icon Pack from a File...* | `importIconPack` | none |
| *Close Active Pane* | `closePane` | `Ctrl+Shift+W` |
| *Show or Hide the Terminal* | `togglePanel` | `Ctrl+Alt+~` (`globalHotkey`) |
| *Exit Termi-nous* | `exit` | none |

These aren't in the palette, only on keys:

| Action | Action name | Default shortcut |
|---|---|---|
| Command palette | `commandPalette` | `Ctrl+Shift+P` |
| Next session | `nextTab` | `Ctrl+Tab` |
| Previous session | `prevTab` | `Ctrl+Shift+Tab` |
| Go to the pane on the left | `focusLeft` | `Alt+Left` |
| Go to the pane on the right | `focusRight` | `Alt+Right` |
| Go to the pane above | `focusUp` | `Alt+Up` |
| Go to the pane below | `focusDown` | `Alt+Down` |
| Move pane divider left | `resizeLeft` | `Alt+Shift+Left` |
| Move pane divider right | `resizeRight` | `Alt+Shift+Right` |
| Move pane divider up | `resizeUp` | `Alt+Shift+Up` |
| Move pane divider down | `resizeDown` | `Alt+Shift+Down` |
| Copy | `copy` | `Ctrl+Shift+C` |
| Paste | `paste` | `Ctrl+Shift+V` |
| Scroll up a page | `scrollUpPage` | `Shift+PgUp` |
| Scroll down a page | `scrollDownPage` | `Shift+PgDn` |
| Scroll to the top | `scrollToTop` | `Ctrl+Shift+Home` |
| Scroll to the bottom | `scrollToBottom` | `Ctrl+Shift+End` |
| Previous command's output | `prevCommand` | `Ctrl+Shift+Up` |
| Next command's output | `nextCommand` | `Ctrl+Shift+Down` |
| Larger text | `fontBigger` | `Ctrl+=` |
| Smaller text | `fontSmaller` | `Ctrl+-` |
| Normal text size | `fontReset` | `Ctrl+0` |

### Plugins' commands

| Plugin | In the palette | Action name | Default shortcut |
|---|---|---|---|
| [AI Agents](plugins/agents.md) | *Look for AI Agents in WSL* | `agents.scanWsl` | none |
| [AI Agents](plugins/agents.md) | *AI Agents: Command Lines and Flags...* | `agents.editCommandLines` | none |
| [AI Agents](plugins/agents.md) | *AI Agents: Add an Agent...* | `agents.addAgent` | none |
| [AI Agents](plugins/agents.md) | *AI Agents: Your Agents...* | `agents.yourAgents` | none |
| [AI Assistant](plugins/assistant.md) | *AI Assistant* | `assistant.open` | `Ctrl+Shift+X` |
| [AI Assistant](plugins/assistant.md) | *AI: Suggest a Command...* | `assistant.suggest` | none |
| [AI Assistant](plugins/assistant.md) | *AI: Explain the Last Command's Output* | `assistant.explain` | none |
| [AI Assistant](plugins/assistant.md) | *AI: Let the Assistant Run Commands in This Session* | `assistant.grant` | none |
| [AI Assistant](plugins/assistant.md) | *AI: Stop the Assistant Running Commands* | `assistant.revoke` | none |
| [AI Assistant](plugins/assistant.md) | *AI Assistant Settings...* | `assistant.settings` | none |
| [Cloud & VMs](plugins/cloud.md) | *Look for Hyper-V VMs and Cloud Targets* | `cloud.refresh` | none |
| [Cloud & VMs](plugins/cloud.md) | *Cloud Hosts, Profiles & Regions...* | `cloud.settings` | none |
| [Containers](plugins/containers.md) | *Look for Running Containers* | `containers.refresh` | none |
| [DOSBox](plugins/dosbox.md) | *Add a DOSBox Game...* | `dosbox.addGame` | none |
| [Everything Search](plugins/everything.md) | *Start Everything* | `everything.start` | none |
| [FTP](plugins/ftp.md) | *FTP Sites...* | `ftp.open` | none |
| [Git Bash](plugins/gitbash.md) | *New Git Bash as Administrator* | `gitbash.admin` | `Ctrl+Shift+G` |
| [Network Map](plugins/netmap.md) | *Network Map* | `netmap.open` | none |
| [Network Map](plugins/netmap.md) | *Network Map: Controllers...* | `netmap.controllers` | none |
| [Network Map](plugins/netmap.md) | *Network Map: SNMP Sign-in...* | `netmap.snmp` | none |
| [Network Scanner](plugins/scanner.md) | *Network Scanner...* | `scanner.open` | none |
| [Output Inspector](plugins/inspector.md) | *Inspect Output (JSON, YAML, CSV)* | `inspector.inspect` | `Ctrl+Shift+I` |
| [Output Inspector](plugins/inspector.md) | *Close the Output Inspector* | `inspector.close` | none |
| [Password Managers](plugins/vault.md) | *Type a Password from a Password Manager...* | `vault.type` | `Ctrl+Shift+U` |
| [Password Managers](plugins/vault.md) | *Save a Credential to a Password Manager...* | `vault.save` | none |
| [Password Managers](plugins/vault.md) | *Lock the Password Managers Again* | `vault.lock` | none |
| [Password Managers](plugins/vault.md) | *Add a KeePass Database to the Password Managers...* | `vault.addKeePass` | none |
| [Python](plugins/python.md) | *Look for Python in WSL* | `python.scanWsl` | none |
| [RCON](plugins/rcon.md) | *RCON Servers...* | `rcon.servers` | none |
| [Remote Desktop](plugins/rdp.md) | *Remote Desktop Hosts...* | `rdp.hosts` | none |
| [Serial](plugins/serial.md) | *Serial Ports...* | `serial.ports` | none |
| [Serial](plugins/serial.md) | *Serial: Send Files with ZMODEM...* | `serial.sendZ` | none |
| [Serial](plugins/serial.md) | *Serial: Send Files with YMODEM...* | `serial.sendY` | none |
| [Serial](plugins/serial.md) | *Serial: Send a File with XMODEM...* | `serial.sendX` | none |
| [Serial](plugins/serial.md) | *Serial: Receive Files with ZMODEM* | `serial.recvZ` | none |
| [Serial](plugins/serial.md) | *Serial: Receive Files with YMODEM* | `serial.recvY` | none |
| [Serial](plugins/serial.md) | *Serial: Receive a File with XMODEM...* | `serial.recvX` | none |
| [Serial](plugins/serial.md) | *Serial: Cancel the File Transfer* | `serial.cancelTransfer` | none |
| [Serial](plugins/serial.md) | *Serial: Show Received Bytes in Hex, or as Text* | `serial.hex` | none |
| [SSH](plugins/ssh.md) | *SSH Hosts and Tunnels...* | `ssh.hosts` | none |
| [SSH](plugins/ssh.md) | *SSH Keys and Known Hosts...* | `ssh.keys` | none |
| [SSH](plugins/ssh.md) | *Stop All SSH Tunnels* | `ssh.stopTunnels` | none |
| [SSH](plugins/ssh.md) | *Toggle Remote Files Sidebar (SFTP)* | `ssh.toggleFileSidebar` | `Ctrl+Shift+L` |
| [SSH](plugins/ssh.md) | *SSH: Diff PR with Host & Upload Changed Files...* | `ssh.prSync` | none |
| [Telnet](plugins/telnet.md) | *Telnet Hosts...* | `telnet.hosts` | none |
| [Telnet](plugins/telnet.md) | *Telnet: Send Files with ZMODEM...* | `telnet.sendZ` | none |
| [Telnet](plugins/telnet.md) | *Telnet: Send Files with YMODEM...* | `telnet.sendY` | none |
| [Telnet](plugins/telnet.md) | *Telnet: Send a File with XMODEM...* | `telnet.sendX` | none |
| [Telnet](plugins/telnet.md) | *Telnet: Receive Files with ZMODEM* | `telnet.recvZ` | none |
| [Telnet](plugins/telnet.md) | *Telnet: Receive Files with YMODEM* | `telnet.recvY` | none |
| [Telnet](plugins/telnet.md) | *Telnet: Receive a File with XMODEM...* | `telnet.recvX` | none |
| [Telnet](plugins/telnet.md) | *Telnet: Cancel the File Transfer* | `telnet.cancelTransfer` | none |
| [Telnet](plugins/telnet.md) | *Telnet: Show Received Bytes in Hex, or as Text* | `telnet.hex` | none |
| [TFTP Server](plugins/tftp.md) | *TFTP Server...* | `tftp.open` | none |
| [TFTP Server](plugins/tftp.md) | *Stop TFTP Server* | `tftp.stop` | none |
| [VNC](plugins/vnc.md) | *VNC Hosts...* | `vnc.hosts` | none |
| [VNC](plugins/vnc.md) | *VNC: Send Ctrl+Alt+Del* | `vnc.cad` | none |
| [Web Consoles](plugins/webconsoles.md) | *Web Consoles...* | `webconsoles.manage` | none |
| [Web Consoles](plugins/webconsoles.md) | *Web Consoles: Reload Active Page* | `webconsoles.reload` | none |

The palette also lists, when there are any:

- *Open Workspace: name* and *Delete Workspace: name*, for each [named workspace](using.md#named-workspaces);
- *Run Task: name*, for each of your [`commands`](settings.md#commands-in-the-palette);
- *Plugins...*, which opens that page of Settings.

These can't be given a shortcut, except *Plugins...* (`plugins`).
