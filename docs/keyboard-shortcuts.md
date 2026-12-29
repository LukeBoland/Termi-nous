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

## Files

| Shortcut | Action |
|---|---|
| `Ctrl+Shift+J` | Find files |
| `Ctrl+,` | Open `settings.json` |

Plugins have shortcuts of their own: see [Plugins' commands](#plugins-commands).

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
| *Credentials and Secret Vault...* | `secretVault` | none |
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
| *AI Agent Access...* | `agentAccess` | none |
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

Each plugin's commands, their names and their default shortcuts are on its page: [AI Agents](plugins/agents.md#commands-and-shortcuts), [AI Assistant](plugins/assistant.md#commands-and-shortcuts), [Cloud & VMs](plugins/cloud.md#commands-and-shortcuts), [Containers](plugins/containers.md#commands-and-shortcuts), [DOSBox](plugins/dosbox.md#commands-and-shortcuts), [Everything Search](plugins/everything.md#commands-and-shortcuts), [FTP](plugins/ftp.md#commands-and-shortcuts), [Git Bash](plugins/gitbash.md#commands-and-shortcuts), [Network Map](plugins/netmap.md#menu-and-commands), [Network Scanner](plugins/scanner.md#commands-and-shortcuts), [Output Inspector](plugins/inspector.md#commands-and-shortcuts), [Password Managers](plugins/vault.md#commands-and-shortcuts), [Python](plugins/python.md#commands-and-shortcuts), [RCON](plugins/rcon.md#commands-and-shortcuts), [Remote Desktop](plugins/rdp.md#commands-and-shortcuts), [Serial](plugins/serial.md#commands-and-shortcuts), [SSH](plugins/ssh.md#commands-and-shortcuts), [Telnet](plugins/telnet.md#commands-and-shortcuts), [TFTP Server](plugins/tftp.md#commands-and-shortcuts), [VNC](plugins/vnc.md#commands-and-shortcuts), [Web Consoles](plugins/webconsoles.md#commands-and-shortcuts).

The palette also lists, when there are any:

- *Open Workspace: name* and *Delete Workspace: name*, for each [named workspace](using.md#named-workspaces);
- *Run Task: name*, for each of your [`commands`](settings.md#commands-in-the-palette);
- *Plugins...*, which opens that page of Settings.

These can't be given a shortcut, except *Plugins...* (`plugins`).
