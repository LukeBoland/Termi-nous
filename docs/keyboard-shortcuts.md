# Keyboard shortcuts

All of these can be changed under **Settings > Shortcuts**, or in `keybindings` in [settings.json](settings.md#settingsjson). The first three work in every program, and the rest in the panel. A plugin's commands are named after it, such as `ssh.toggleFileSidebar`.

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
| `Ctrl+Shift+U` | Type a password from a [password manager](plugins/vault.md) (plugin) |
| `Ctrl+Shift+I` | Inspect output as JSON, YAML or a table ([plugin](plugins/inspector.md)) |
| `Ctrl+,` | Open `settings.json` |
