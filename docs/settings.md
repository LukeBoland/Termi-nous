# Settings

- [The Settings window](#the-settings-window)
- [settings.json](#settingsjson)
- [Background pictures and colour schemes](#background-pictures-and-colour-schemes)
- [Profiles](#profiles)
- [Triggers](#triggers)
- [Commands in the palette](#commands-in-the-palette)
- [Colour schemes](#colour-schemes)
- [Icon packs](#icon-packs)
- [Uploading the settings to a git repository](#uploading-the-settings-to-a-git-repository)

## The Settings window

Press `Ctrl+Alt+Space`. All core settings and loaded plugins are unified in a single dialog with a scrollable vertical navigation list and 24×24 icons:

- **General:** which tabs to show and in what order (listing all active built-in and plugin tabs cleanly), auto-hide, starting Termi-nous when you sign in to Windows, *Open in Termi-nous* in Explorer's menu for folders, drives and a folder's background (on Windows 11, under *Show more options*), and which monitor to use. Started at sign-in, it waits in the notification area (a pinned tab bar shows) until you press the hotkey. The setting is Windows' own startup entry, so Task Manager's *Startup apps* page shows it and can turn it off too. A hidden tab takes up no shortcut key. If a session of that kind is open, its tab is shown at the end until you close it.
- **Shortcuts:** type in the **Search** box to filter by action name or key chord (use Up/Down to select and Enter to focus the key-capture box), click the capture box and press the new keys. It lists Termi-nous's own actions; a plugin's command is given a shortcut in [`keybindings`](keyboard-shortcuts.md#writing-a-shortcut-in-settingsjson). (Elsewhere in the dialog, `Ctrl+Tab` and `Ctrl+Shift+Tab`, or `Ctrl+Page Down` and `Ctrl+Page Up`, change page; the capture box takes them as keys.)
- **Plugins:** tick or untick plugins to load or unload them live, double-click a loaded plugin to jump to its settings tab, or open the `plugins` folder.
- **About:** version info, clickable links to [GNU GPLv3](https://www.gnu.org/licenses/gpl-3.0.html) and the GitHub repository, a button to view the local `LICENSE` file, copyright notice (`Luke Boland — 2026`), and full third-party license attributions. Also reachable from the Command Palette (*About Termi-nous...*) and the notification area icon menu.
- **Plugin tabs:** each loaded plugin appears directly below the divider on the left with its own icon, settings overview, and management actions.

Plugins also open focused editor dialogs from their settings tabs, the command palette, or their tab's submenu:

- **[SSH](plugins/ssh.md) Hosts and Tunnels:** SSH hosts, with an optional user name, key file, jump hosts (*Jump via*, as `ssh -J` takes them: `[user@]host[:port]`, several separated by commas), agent forwarding, production warning, remote timezone, and port forwards through them. The jump hosts' keys come from `~/.ssh/config`, the SSH agent or the usual key files (`~/.ssh/id_*`), as ssh uses the key file for the host itself only. Tunnels and the files sidebar go through the jump hosts too. *SSH options* adds more of ssh's settings, as `-o` takes them (`Key=Value`, separated by spaces, such as `MACs=hmac-sha2-256-etm@openssh.com ServerAliveInterval=30`), to the session, its tunnels and its files sidebar; they are saved as `"options"`, a list. Options that run a program or load code on this computer (`ProxyCommand`, `LocalCommand`, `PermitLocalCommand`, `KnownHostsCommand`, `PKCS11Provider`, `SecurityKeyProvider`), and those that read settings from elsewhere (`Include`, `Match`, `Host`), are refused, also in a [shared hosts file](remote.md#shared-connection-books), which could otherwise run a program on everyone's computer; put those in `~/.ssh/config`. A `RemoteCommand` is for the terminal only: tunnels and the files sidebar leave it out. Passwords are never stored. See [SSH tunnels](remote.md#ssh-tunnels).
- **SSH Keys & Known Hosts** (*SSH Keys & Known Hosts...* in the SSH menu, *SSH Keys and Known Hosts...* in the command palette): lists private keys in `~/.ssh` (or the folder named in `"sshDirectory"`) with their algorithm, passphrase protection, SHA-256 fingerprint and comment; generates Ed25519, RSA 4096, ECDSA 256, and FIDO2 (`ed25519-sk`, `ecdsa-sk`) keys through `ssh-keygen`; imports existing private keys with owner-only Windows file permissions (deriving `.pub` automatically when unencrypted); copies public keys to the clipboard; deletes keys after asking; and lists or removes entries from `known_hosts` without touching comments or other hosts.
- **[Telnet](plugins/telnet.md) Hosts:** telnet hosts, ports, production warnings and remote timezones.
- **[Serial](plugins/serial.md) Ports:** named serial configurations, with a fixed port or *Ask each time*.
- **[Cloud & VMs](plugins/cloud.md):** named cloud scopes (AWS profiles/regions, Azure subscriptions/locations, GCP projects/zones) and saved Cloud hosts. An Azure session's resource group, Bastion and user come from a saved host or the `cloud` settings.
- **RCON Servers & Web Consoles:** see [RCON (Game Servers)](remote.md#rcon-game-servers) and [Web Consoles](remote.md#web-consoles).
- **TFTP Server:** see [TFTP server](remote.md#tftp-server).

Everything is kept in `%APPDATA%\Termi-nous\settings.json`, which may contain comments and trailing commas. The dialog changes only the settings you change. Use *Reload settings.json* in the command palette after editing the file by hand (this applies `panelWidthPercent` and `panelHeightPercent` too). The open tabs are kept in `workspace.json` next to it.

## settings.json

| Setting | Default | Meaning |
|---|---|---|
| `defaultProfile` | `"Windows PowerShell"` | Shell for new sessions |
| `fontFace`, `fontSize` | `"Cascadia Mono"`, `12` | Terminal font; 6 to 72 |
| `scrollback` | `10000` | Lines kept for each pane, 0 to 1,000,000 |
| `padding` | `6` | Space around the text |
| `cursorBlink` | `true` | Blinking cursor |
| `theme` | `"dark"` | `dark`, `light` or `highContrast` |
| `iconPack` | `"none"` | Icon pack for section tabs and pane headers: `none`, `minimal`, `emoji`, `nerd`, or a custom pack name |
| `iconPacks` | `[]` | Custom icon packs (`name`, `description`, `sections`, `kinds`, `profiles`, `fallback`), or imported via *Import Icon Pack from a File...* |
| `backdrop`, `opacity` | `"none"`, `1.0` | `none`, `mica` or `acrylic`; 0.2 to 1 |
| `backgroundImage` | | A picture behind every pane's text (a path; `%USERPROFILE%` and the like work). A profile's own, or `"none"`, takes its place there |
| `backgroundImageOpacity` | `0.3` | How much of it shows over the scheme's background, 0 to 1 (a profile may have its own) |
| `backgroundImageStretch` | `"fill"` | `fill` (covers the pane, cut to fit), `uniform` (all of it), `stretch` or `none` (its own size), centred |
| `copyOnSelect` | `false` | Copy as soon as text is selected |
| `shellIntegration` | `true` | Mark prompts, commands and the folder in PowerShell and Command Prompt ([what for](using.md#shell-integration-and-folding-output)) |
| `pasteWarnings` | `true` | Warn before risky pastes |
| `clipboardHistory` | `true` | Remember what is copied, until exit |
| `checkForUpdates` | `true` | Ask GitHub for a newer release when Termi-nous starts, at most once a day, and offer it (see [Updates](using.md#updates)). Also *Check for updates when Termi-nous starts* on the General page of Settings |
| `lastUpdateCheck` | | When updates were last looked for, in UTC (`"2026-12-12T22:30:00Z"`). Written by Termi-nous; remove it to have the next start look again |
| `restoreSession` | `true` | Bring back tabs on start |
| `notifications` | `true` | Tell you when a session ends in the background |
| `tabBarAutoHide` | `true` | Slide away when not in use |
| `tabBarMonitor` | `"focused"` | `focused`, `pointer` or `terminal` (stay where it is) |
| `panelWidthPercent`, `panelHeightPercent` | `70`, `50` | Panel size: 20 to 100, and 15 to 100 |
| `sectionOrder`, `hiddenSections` | | Lists of tab names |
| `tabSwitchFKeys`, `tabSwitchModifier` | `true`, `"ctrl+alt"` | Keys held with F1 to F12. `none` or just `shift` work only in the panel |
| `globalHotkey`, `settingsHotkey` | `` "ctrl+alt+`" ``, `"ctrl+alt+space"` | Or `"none"` |
| `keybindings` | | Action to [shortcut](keyboard-shortcuts.md), or `"none"` |
| `editorCommand` | `code -g "{path}:{line}"` | Used to open files that are clicked |
| `logDirectory` | `Documents\Termi-nous Logs` | Where asciicast recordings and `audit.jsonl` go |
| `auditLogging` | `false` | Append timestamped session lifecycle and redacted command events to `audit.jsonl` (also per-profile) |
| `connectionBooks` | `[]` | Shared JSONC connection book files synced on startup and via *Sync Shared Connection Books* |
| `settingsRepository` | | Where [*Upload Settings to a Git Repository...*](#uploading-the-settings-to-a-git-repository) puts the files: `address`, `branch`, `folder`, and `files`, a list of names |
| `cloud` | `{}` | Settings for the [Cloud & VMs](plugins/cloud.md) plugin (`hyperv`, `awsSsm`, `azure`, `gcp`, `hypervMode`, `awsProfile`, `awsRegion`, `azureBastion`, `azureBastionResourceGroup`, `azureAuthType`, `azureUser`, `gcpProject`, `gcpZone`, `scopes`, `hosts`) |
| [`hosts`](plugins/ssh.md), [`tunnels`](plugins/ssh.md), [`telnetHosts`](plugins/telnet.md), [`serialPorts`](plugins/serial.md), [`rdpHosts`](plugins/rdp.md), [`vncHosts`](plugins/vnc.md), [`ftpSites`](plugins/ftp.md), [`rconServers`](plugins/rcon.md), [`webConsoles`](plugins/webconsoles.md), [`tftp`](plugins/tftp.md) | | Written by the plugins' windows |
| `hostLookup` | `[]` | [Computers the plugins share](remote.md#the-host-lookup-list), added by the Network Scanner |
| `portServices` | | What each port is probably for, [edited in the Network Scanner](../plugins/scanner/HELP.MD#what-each-port-is-for); without it, the built-in list |
| `networkMap` | | The [Network Map](plugins/netmap.md): its devices, connections, controllers and SNMP sign-in ([format](../plugins/netmap/HELP.MD#the-settings-file)) |
| [`aiAgents`](plugins/agents.md#settings) | | AI Agents: agents you added, flags and command lines |
| [`assistant`](plugins/assistant.md#settings) | | AI Assistant: provider, models and local server. Never a key |
| [`dosbox`](plugins/dosbox.md#settings) | | DOSBox: saved games, your own copies of DOSBox |
| [`everything`](plugins/everything.md#settings) | | `useEverything`: whether *Find Files* uses Everything (`true`) |
| [`fileTransfers`](remote.md#file-transfers-over-serial-and-telnet) | | Serial and telnet transfers: `folder` (Downloads) and `autoZmodem` (`true`) |
| [`passwordManagers`](plugins/vault.md#settings) | | KeePass databases, and Keeper's configuration file |
| [`python`](plugins/python.md#settings) | | The Pythons found in WSL, written by the plugin |
| `sshDirectory` | `%USERPROFILE%\\.ssh` | The folder of keys and `known_hosts` that *SSH Keys and Known Hosts...* shows |
| `webConsolesAcceptLocalNetworkCertificates` | `true` | Whether [Web Consoles](remote.md#web-consoles) accepts untrusted certificates from the local network |
| `disabledPlugins` | | [Plugins](plugins.md) not to load, by id, written by the Plugins page |
| `profiles`, `defaults` | | [Your own profiles](#profiles), and settings they all share |
| `schemes` | | [Your own colour schemes](#colour-schemes). *Campbell*, *One Half Light*, *High Contrast* and *Dracula* are built in |
| `triggers` | two | [Regular expressions](#triggers) to highlight or be notified about |
| `commands` | four | [Commands to list in the palette](#commands-in-the-palette) |

## Background pictures and colour schemes

*Choose a Background Picture...*, in the command palette, puts a picture (PNG, JPEG, BMP, GIF, TIFF or WebP) behind the text of every pane, and *Remove the Background Picture* takes it away; `backgroundImageOpacity` and `backgroundImageStretch` say how it shows, and a profile can have a picture of its own or `"backgroundImage": "none"`.

*Export This Pane's Colour Scheme...* saves the scheme the active pane uses as a JSON file in the form `schemes` takes here and in Windows Terminal, to share or keep. *Import Colour Schemes from a File...* adds the schemes in a file: one such scheme, a list of them, a settings file with `schemes` (Windows Terminal's too), or an iTerm2 `.itermcolors` file, named after the file (the many collections of schemes for iTerm2, such as iTerm2-Color-Schemes, come in this form). A scheme with a name that is here already is left out. A profile then uses one by its `colorScheme`.

## Profiles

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

Every session also gets `COLORTERM=truecolor` and `TERM_PROGRAM=Termi-nous`, so that programs that look for them (such as Gemini CLI) know they can use full colour; both are added to `WSLENV` so that WSL sessions get them too. A profile's `environment` can set them otherwise.

Every key a profile can have. All are optional but `name` and `commandline`:

| Key | Default | Meaning |
|---|---|---|
| `name` | `"Unnamed"` | Shown in the menu, and used by `defaultProfile`, `inherits` and `--profile` |
| `commandline` | | The program and its arguments. A path with spaces goes in `\"` |
| `startingDirectory` | | The folder to start in. `%USERPROFILE%` and the like work |
| `startupCommand` | | A command typed and run when the shell starts |
| `environment` | | Variables to set, as `"NAME": "value"`. `vault:<name>` as the value reads the [Secret Vault](passwords-and-logs.md) |
| `inherits` | | The name of a profile to take everything else from, up to 8 deep |
| `icon`, `tabColor` | | An emoji or short text; a colour, as `"#3776AB"` or `"#37A"` |
| `colorScheme`, `fontFace`, `fontSize` | the general ones | Looks of its own |
| `backgroundImage`, `backgroundImageOpacity`, `backgroundImageStretch` | the general ones | A picture of its own, or `"none"` |
| `commandHistory` | `false` | Keep the commands typed, for `Ctrl+Shift+Y` |
| `logging` | `false` | Record the session as an asciicast, and write it to the audit log |
| `auditLogging` | `false` | Write the session to the audit log only |
| `production`, `timezone` | `false`, none | The [production warning and remote clock](remote.md#production-warnings-and-remote-timezones) |
| `hidden` | `false` | Leave it out of the menus |
| `guid` | the name | An id of your own, which stays when the name changes |
| `type`, `kind` | `"local"` | Leave them out: they are for the profiles that Termi-nous finds itself |

`defaults` takes the same keys, and gives them to every profile that doesn't set them.

## Triggers

A trigger colours the text it matches, and can tell you about it:

```jsonc
"triggers": [
  { "pattern": "\\b(ERROR|FATAL)\\b", "color": "#FF5555", "notify": true }
]
```

| Key | Default | Meaning |
|---|---|---|
| `pattern` | (required) | A regular expression (ECMAScript). In JSON each `\` is written twice. One that isn't valid is left out, with a message |
| `color` | none | The text's colour |
| `notify` | `false` | Say *Trigger: ...* with the line, in a banner, when it appears. Not for a detached window |
| `caseSensitive` | `false` | Whether capitals matter |

A new `settings.json` has two: *ERROR*, *FATAL* and *FAIL* in red, and *WARN* in yellow.

## Commands in the palette

```jsonc
"commands": [
  { "name": "Look for program updates", "command": "winget upgrade" }
]
```

Each is listed as *Run Task: name*. Choosing it runs the command in the active session **at once**, without asking (in every pane of the tab while broadcast is on). Without a `name`, the command itself is shown. A [shared connection book](remote.md#shared-connection-books) can add commands too, so read them first. A new `settings.json` has `git pull`, `git status`, `npm install` and `docker compose up`.

## Colour schemes

Each of `schemes` has a `name`, `foreground`, `background`, `cursorColor`, `selectionBackground`, and the 16 colours: `black`, `red`, `green`, `yellow`, `blue`, `purple`, `cyan`, `white`, and `brightBlack` to `brightWhite`. Colours are written `"#RRGGBB"`. One you leave out is *Campbell*'s. A scheme with a built-in scheme's name replaces it.

## Icon packs

*Choose Icon Pack...* in the command palette switches between built-in icon packs (`none`, `minimal` Unicode symbols, `emoji` colour glyphs, and `nerd` Nerd Font glyphs) and any custom packs defined in `"iconPacks"` or imported via *Import Icon Pack from a File...*. Icons appear on section tabs and pane headers (resolution order: pack profile override → profile's `"icon"` → pack section → pack kind → pack fallback).

## Uploading the settings to a git repository

*Upload Settings to a Git Repository...*, in the command palette, puts copies of Termi-nous' settings files into a git repository of yours, as a backup or to use on another computer. It only does so when you choose it.

It needs [Git for Windows](https://git-scm.com/download/win), and signs in the way git does: with Git Credential Manager, which opens its own window if it has to, or with an SSH key (one with a passphrase must be in the SSH agent, and the server must be in `known_hosts` already). Termi-nous never asks for, keeps or passes on a password.

1. Enter the repository's address: `https://...`, `ssh://...`, `user@host:path`, or the full path of a bare repository in a folder on this PC or the network. A new, empty repository is fine.
2. Enter a branch, or leave it empty for the repository's default. It must exist, unless the repository is empty.
3. Enter a folder inside the repository, such as `pcs/laptop`, or leave it empty for its top. It is made if it isn't there.
4. Tick the files, choose *Upload...*, and check the question that shows which files go where.

| File | Holds | Ticked at first |
|---|---|---|
| `settings.json` | Everything on this page | Yes |
| `launchers.json` | What PowerToys Run can open. Termi-nous writes it again on each computer | Yes |
| `workspaces.json` | Named workspaces | Yes |
| `workspace.json` | The open tabs and their folders | No |

The files hold host names, addresses, user names and folder names, so **use a private repository**.

**Secrets:** before anything is sent, the files are searched, comments included, for passwords, tokens and keys. If something looks like one, nothing is uploaded, and the message names the setting. Put it in the [Secret Vault](passwords-and-logs.md#secret-vault) and `vault:<name>` in its place. The search knows the usual forms, not every secret: one in a setting with an ordinary name can get past it.

What it never does:

- Upload by itself, or download or restore anything.
- Upload logs, backups, browser data or the Secret Vault. Icon packs' and pictures' own files, and shared connection books, stay behind too.
- Change other files in the repository, or push over somebody else's changes: if the branch changed during the upload, it starts again from the new state, once.
- Run the repository's hooks or filters, or follow its links and submodules.

The commit is in your own name, as git knows it, and says *Termi-nous settings*. If the files are the same as those in the repository, no commit is made.

**To use the files on another computer**, put them back by hand:

1. Start Termi-nous there once, then exit it (*Exit Termi-nous* in the command palette), as it writes `workspace.json` when it closes.
2. Clone or download the repository, and copy the files into `%APPDATA%\Termi-nous`, over those there. Leave out `launchers.json`.
3. Start Termi-nous. Add the secrets that `vault:` and `cred:` name to the Secret Vault and Credential Manager of that computer, and correct paths that differ.
