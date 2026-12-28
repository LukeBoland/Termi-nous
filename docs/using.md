# Using Termi-nous

- [Installing, code signing and SmartScreen](#installing-code-signing-and-smartscreen)
- [The panel](#the-panel)
- [Session names](#session-names)
- [Selecting and pasting](#selecting-and-pasting)
- [Shell integration and folding output](#shell-integration-and-folding-output)
- [Comparing panes](#comparing-panes)
- [Detached windows](#detached-windows)
- [Named workspaces](#named-workspaces)
- [Saving sessions as text](#saving-sessions-as-text)
- [PowerShell versions](#powershell-versions)
- [Administrator shells](#administrator-shells)
- [Installing WSL](#installing-wsl)
- [Command line](#command-line)
- [Coming from Windows Terminal](#coming-from-windows-terminal)
- [Accessibility (screen readers)](#accessibility-screen-readers)
- [Updates](#updates)
- [Limitations](#limitations)

## Installing, code signing and SmartScreen

Download the newest `.msi` from the [Releases](https://github.com/LukeBoland/Termi-nous/releases) page and run it.

The installer, `Termi-nous.exe` and the plugins aren't code-signed: they carry no certificate that tells Windows who made them. The warnings below are about that. They don't mean that Windows found something harmful, nor that the file is safe.

| You may see | What to do |
|---|---|
| Your browser says that the file isn't commonly downloaded, or holds it back | Keep it, if it came from the Releases page |
| *Windows protected your PC* (Microsoft Defender SmartScreen) | Choose *More info*, then *Run anyway* |
| A permission prompt that gives the publisher as unknown | Choose *Yes* to install |
| Smart App Control (Windows 11) blocks it | It has no *Run anyway*, and can't allow a single program. Termi-nous may not run while it is on |
| No *Run anyway*, on a PC managed by work or school | Ask whoever manages the PC |

A new release may bring the SmartScreen warning again, as Windows doesn't know the new file yet.

**To check the download first,** compare its SHA-256 with the one on its release page. In PowerShell, in the folder you downloaded it to:

```powershell
Get-FileHash .\Termi-nous-*-win64.msi -Algorithm SHA256
```

If they differ, delete the file and download it again. If they match, you have the file that is on GitHub; that isn't a signature, and doesn't prove who made it. *Check for Updates...* makes the same comparison [by itself](#updates) before it installs anything.

If you would rather not run an unsigned installer, you can [build Termi-nous yourself](development.md).

## The panel

Start `Termi-nous.exe` and the panel slides down. Only one copy runs at a time: starting it again shows the one that is running.

If loading the plugins takes more than a moment, as it can on the first start after installing or updating, a small loading screen shows which plugin is loading and how far along it is. The panel slides down once every plugin has loaded and your tabs are back, so nothing can be typed into Termi-nous before it is ready. The loading screen doesn't take the focus, and none shows when Termi-nous starts hidden at sign-in.

| To | Do this |
|---|---|
| Show or hide the panel | `Ctrl+Alt+~` (the key left of `1`; no Shift) |
| Open a tab's submenu | `Ctrl+Alt+F1` to `F12`, or click the tab |
| Choose from a submenu | Arrow keys and `Enter`, a number key, or click |
| See the rest of a long submenu | The mouse wheel over it, a click on *▼ 12 more*, `Page Down`, or `End` for the last row |
| Close a session | `Delete` in the submenu, its ×, or `Ctrl+Shift+W` |
| Open settings | `Ctrl+Alt+Space` |
| Find any command | `Ctrl+Shift+P` |
| Exit | Right-click the notification area icon, or press `Alt+F4` in the panel |

With auto-hide on, the panel also slides down when the pointer rests at the top edge of the screen above the tabs. It slides up when you switch to another program. With auto-hide off it stays on top, and `Ctrl+Alt+~` hides just the terminal.

Two switches at the end of the tab bar change how the panel behaves, and are saved straight away:

- **Pin to this monitor** keeps the panel on the monitor it is on now, instead of following the focused window or the pointer. Turning it off goes back to following as before.
- **Stay open and on top** turns auto-hide off, so the panel stays in view.

When the bar is short of room they shorten to *Pin* and *Stay open*.

With more than 12 tabs, more than there are F keys, the bar scrolls, between arrows on `Ctrl+Alt+F1` and `F12`. An arrow only has its key while it can scroll: scrolled to the far left, `Ctrl+Alt+F1` to `F11` are the first 11 tabs and `F12` the right arrow; scrolled to the far right, `Ctrl+Alt+F1` is the left arrow and `F2` to `F12` the last 11 tabs; in between, the 10 tabs shown are on `F2` to `F11`. The arrows scroll the tabs one at a time, left and right, and open the submenu of the tab that came into view (so the bar comes down to show it). Clicking an arrow, or the mouse wheel over the tabs, scrolls them too, and opening a tab's submenu some other way (such as with the arrow keys in a submenu) scrolls it into view. An arrow shows a dot when a tab beyond it rings or has new output.

Drag the sides, the bottom edge or the bottom corners of the panel to resize it.

Windows may put the notification area icon behind the `^` arrow. Drag it onto the taskbar to keep it in view.

## Session names

WSL sessions are named after their distribution, PowerShell sessions after their version, and SSH, telnet and serial sessions after the name you gave them. When several share a name they are numbered, such as *Web (1)* and *Web (2)*. Other sessions show the title their shell sets. `Ctrl+Shift+R` gives any session a name of your own.

## Selecting and pasting

- Drag to select. Hold `Alt` while dragging to select a block.
- Right-click copies the selection, or pastes if there is none.
- `Ctrl+Shift+V` pastes. One line copied with a line break after it, as password managers often copy a password, is pasted without the line break, so you press Enter yourself and no box asks first. Pasting several lines, or anything with escape sequences, asks first (`pasteWarnings`).
- The cursor is a solid, blinking block only while typing goes to that session. When the keyboard is elsewhere (another program, a box of Termi-nous's own, or a web console or remote screen) it's an outline that doesn't blink.
- `Ctrl`+click opens a web address, or a file and line number in your editor.

## Shell integration and folding output

With `shellIntegration` on, Termi-nous has PowerShell and Command Prompt mark each prompt, command and result, and say which folder they are in (OSC 133 and 9;9), as many terminals do. That is what these need:

- **Folding:** `Ctrl+Shift+,` folds the last command's output into one line saying how many lines it holds, and unfolds it again. *Fold All Command Output* and *Unfold All Command Output* are in the command palette. Click a folded line to unfold it; going to a line in folded output, such as a search match, unfolds it too. Folding changes only what is shown: copying and searching still have all of it, so a selection across a folded line (drawn selected) copies the lines it hides too. Scrolled up, the view stays where it is while output arrives below, and when a command is folded or unfolded.
- **Command blocks:** the pane's header shows how the last command went, such as *(exit 1, 3.2 s)*, and a folded command's line shows the same. `Ctrl+Shift+.` runs the last command again (only at an empty prompt, so it is never typed into a program that is running). *Copy the Last Command* and *Copy the Last Command's Output* are in the command palette, and can be given shortcuts in Settings.
- `Ctrl+Shift+Up` and `Down` going from command to command, the exit status in the pane's header, the Output Inspector reading the last command's output, and the folder for plugins that start things there (AI agents, DOSBox, a new shell).

How: PowerShell is started with `-NoExit -EncodedCommand`, which wraps its `prompt` function, whatever your profile set it to (a prompt such as Oh My Posh's still sees whether the last command failed); Command Prompt gets a `PROMPT` around the one it would have had. A profile whose command line runs a command or script of its own (`-Command`, `-File`, `/c` and so on), or sets `PROMPT` itself, is left as it is. Other shells, such as bash in WSL, can send the same sequences from their own prompt (as Oh My Posh and Starship can).

## Comparing panes

*Compare This Pane with Another...*, in the command palette, lists the other panes (this session's first) and opens a tab showing how the two differ: each pane's text line by line, as written (rows the terminal wrapped are joined again), the lines only in this pane red, those only in the other green, with three lines either side of each change in grey and a heading (`@@ -12,7 +12,7 @@`) giving where they are. Two command outputs, configurations printed from two servers, or a log before and after are quick to compare this way. The comparison is a snapshot: it doesn't follow the panes as they go on. Close its tab when done; it isn't saved with the sessions.

**Selections across panes:** a selection made in one pane stays when you select in another, so several panes can each have one (a click in a pane clears its own). *Copy the Selections of All Panes* copies them together, the active session's panes first, each under a line naming its pane (`--- name ---`) with a blank line between; *Compare the Selections of Two Panes* opens the same kind of comparison for just the selected parts, such as one command's output in each, when exactly two panes have a selection. Neither has a shortcut at first; give them one under *Shortcuts* in Settings.

## Detached windows

A tab or a pane can be moved into a window of its own, with a title bar, and put back later. The sessions go on running.

| To | Do this |
|---|---|
| Detach a tab | *Detach Active Tab into New Window* in the command palette, or drag the tab off the bar |
| Detach a pane | *Detach Active Pane into New Window*, or drag the pane's header outside the panel |
| Put a window back as a tab | `Ctrl+Shift+M` in it, or *Merge Back into Main Window* in the menu of its title bar |
| Put it back as a split pane | *Merge into Active Tab as Split Pane* in the same menu |
| Put them all back | *Merge All Detached Windows Back* in the command palette |

Closing a detached window ends its sessions. It has [a few shortcuts of its own](keyboard-shortcuts.md#in-a-detached-window), which can't be changed, and no command palette.

## Named workspaces

*Save the Open Sessions as a Workspace...*, in the command palette, asks for a name and keeps every open session under it: its tabs, split panes, folders, titles and profiles. *Open Workspace: name* then opens them all again, alongside the sessions already open, so a workspace is also a group of sessions to start together (the morning's servers, a project's shells). Saving under a name that is there already replaces it; *Delete Workspace: name* removes one, leaving its sessions open. They are kept in `%APPDATA%\Termi-nous\workspaces.json`, apart from `workspace.json`, which holds the sessions open when Termi-nous last closed.

## Saving sessions as text

*Export Active Session Output to File...* (`Ctrl+Shift+E`) and *Export All Sessions Output to File...*, in the command palette, save what a session shows and its scrollback as a .txt file, a line as written each (lines the terminal wrapped are joined again). Any session with text can be saved this way: local shells, WSL, SSH, telnet and serial.

The name offered is `<tab name>_<section>_<YYYY-MM-DD>_<HH-MM-SS>.txt`, such as `Build server_SSH_2026-12-06_14-05-09.txt`, with the date and time of the moment the command was chosen (when the text is taken, too). Windows allows no colons in file names, so the time's parts are separated by hyphens, as are any characters in the tab's name that Windows doesn't allow. Saving all sessions offers `All sessions_<YYYY-MM-DD>_<HH-MM-SS>.txt`.

*Save This Session as Text...* and *Save All Sessions as Text...* do the same, but strip secrets: what looks like one is replaced by `[REDACTED]`, so the file can be shared. The commands and their messages don't say so; this is what they remove: private key blocks, API keys and tokens of known forms (Anthropic, OpenAI, GitHub, GitLab, AWS, Google, Slack, Stripe, JSON web tokens), `Authorization` headers and bearer tokens, passwords in URLs (`https://user:[REDACTED]@host`), options such as `--password` and `--token`, and the values of settings named like password, secret, token or key (`DB_PASSWORD=[REDACTED]`). The rest of each line is kept. It is the same masking the AI Assistant uses for what it sends, and like it, it goes by the look of things: a password with nothing around it to say so (one typed at a prompt that echoes it, say) can't be told from other text, so read the file before sharing it. Both have no shortcut at first; give them one under *Shortcuts* in Settings.

## PowerShell versions

The PowerShell submenu offers every version Termi-nous finds:

| Install | Name in the menu |
|---|---|
| Windows PowerShell 5.1 | *Windows PowerShell*, and *Windows PowerShell (x86)* for the 32-bit one |
| Installer, under `Program Files\PowerShell` | *PowerShell 7*, *PowerShell 7 Preview*, *PowerShell 6*: one for each folder, side by side. 32-bit ones end in *(x86)* |
| Microsoft Store | *PowerShell 7 (Store)*, *PowerShell 7 Preview (Store)* |
| .NET tool (`dotnet tool install -g PowerShell`) | *PowerShell (.NET tool)* |
| Scoop (`pwsh`, `pwsh-preview`) | *PowerShell (Scoop)*, *PowerShell Preview (Scoop)* |

A name stays the same when that install is updated, so `defaultProfile` and restored tabs keep working. To use another copy, add a profile whose `commandline` runs it, and it joins the PowerShell tab.

Every one of them can also be opened as administrator, from *+ New ... (Administrator)* under it. The Store's copy runs from its package folder in `Program Files\WindowsApps`, which only Windows can change, rather than through its alias. The .NET tool and Scoop copies are different: they live in folders your own account can change, so any program running as you could replace them before you next open one as administrator, just as with *Run as administrator* on them in Explorer. If that matters to you, install PowerShell with its installer or from the Store instead.

## Administrator shells

Command Prompt, PowerShell (see [PowerShell versions](#powershell-versions) for which ones) and Git Bash (with its plugin) can be opened as administrator from their submenus. They are marked **ADMIN** in the submenu and the pane's header. Windows asks for approval, depending on its User Account Control settings.

Termi-nous itself stays unelevated. It starts a hidden elevated copy of itself, which runs the shell and relays its input and output over private named pipes. Each end checks that the other is the process it expects. The elevated copy runs only those shells, and finds them itself: in System32, SysWOW64 or Program Files, or, for the PowerShell .NET tool and Scoop copies, in your own folders. Termi-nous only tells it which one, by a name it checks. Administrator sessions are never started by settings, and come back as ordinary ones after a restart.

Before relying on this, know that:

- Termi-nous's window isn't elevated, so another program running as you could send keystrokes to an administrator shell while it is open. A separate elevated window doesn't have this weakness.
- Your PowerShell profile and `~/.bashrc` run with administrator rights, as in any elevated shell.
- Broadcast input also types into administrator panes in the same tab.

## Installing WSL

When no WSL distribution is found, the *WSL* section's menu has *Install WSL...*. After Windows asks for administrator approval, it runs `wsl --install` in a window of its own, which installs WSL and, normally, Ubuntu. That window stays open, because Windows may ask you to restart the PC. Then choose *Reload settings.json* in the command palette, or restart Termi-nous, and the distribution is listed.

On older versions of Windows that don't have that command, use *Turn on WSL in Windows Features...* below it. When WSL's own settings app is installed, the row there is *WSL Settings...* instead, and it stays in the menu once you have a distribution.

## Command line

`Termi-nous.exe --dir <folder>` opens a new session in that folder, and `--profile <name>` one of that profile (both may be given). `--workspace <name>` opens the sessions of a [named workspace](#named-workspaces). If Termi-nous is running already, the new sessions open there. Explorer's *Open in Termi-nous* uses `--dir`, and the Jump List (right-click Termi-nous pinned to the taskbar or Start) offers a new session of each of the first ten profiles with `--profile`, then the first five named workspaces.

### PowerToys Run

A plugin for [PowerToys Run](https://learn.microsoft.com/windows/powertoys/run) opens Termi-nous profiles and named workspaces from it: type `tn`, a space and part of a name, such as `tn ubu` or `tn ssh build`, and press `Enter` for a new session of that profile, or the workspace's sessions, in Termi-nous (started if it isn't running). It lists every profile the Jump List could, plugins' ones too (SSH, Telnet and RDP hosts and so on), with their sections, and every named workspace. Several words must all match, a name or its section.

`tn` and a folder's path (`tn C:\src`, `tn ~\projects`, `tn %TEMP%`, `tn \\server\share`) opens a session in that folder: of the default profile first, then of each profile that can start in one (this PC's shells and WSL; Termi-nous passes `--dir`). The folders in it are listed after, and part of a name lists the folders starting with it; `Tab` completes one, to go on into it. The keyword can be changed, or the plugin made to answer without one, in PowerToys' settings.

It reads `%APPDATA%\Termi-nous\launchers.json`, which Termi-nous writes as its profiles and workspaces change, so start Termi-nous once first (and again after moving it). To build and install it, with PowerToys and the .NET 10 SDK installed (PowerToys 0.102 and later run on .NET 10):

```
python tools\powertoys-run\install.py --restart
```

`--restart` closes PowerToys while the plugin is copied into `%LOCALAPPDATA%\Microsoft\PowerToys\PowerToys Run\Plugins\Termi-nous`, and starts it again, as PowerToys loads plugins when it starts. `--remove` takes it away.

## Coming from Windows Terminal

*Import Profiles and Colour Schemes from Windows Terminal*, in the command palette, adds Windows Terminal's own profiles (those with a command line: its folder, font, colour scheme, tab colour and a short icon come too) and its colour schemes to settings.json. What Termi-nous has already, by name or command line, is left out, as are the profiles Windows Terminal makes itself (WSL distributions, Azure Cloud Shell, Visual Studio's prompts), which have no command line to bring over; Termi-nous finds WSL, Git Bash and PowerShell itself.

## Accessibility (screen readers)

Termi-nous exposes a Windows UI Automation provider (`IRawElementProviderSimple`, `ITextProvider`, `ITextRangeProvider`) for screen readers such as Narrator and NVDA: the terminal appears as a keyboard-focusable `terminal` document whose accessible name tracks the active session (hiding working directories in privacy mode), exposes its visible viewport and recent scrollback through `TextPattern`, and sends live announcements for status banners, tab switches and overlay menus (with zero overhead when no UI Automation client is listening).

## Updates

*Check for Updates...*, in the command palette or on the About page of Settings, asks GitHub for the newest release of Termi-nous (not prereleases). When it is newer, a box shows what changed, with *Download and install* and *Open the release's page on GitHub*.

*Download and install* downloads the release's installer (`Termi-nous-<version>-win64.msi`) to `%TEMP%\Termi-nous Update` and checks it against the SHA-256 GitHub gives for it (or, in older releases, the one in the release's notes). An installer that doesn't match is deleted, not run. Asked to install it, Termi-nous saves the open tabs and closes, the installer runs with only its progress shown (Windows asks for permission), and Termi-nous starts again when it has finished, whether it installed or not. Its log is kept beside it, as `<installer>.msi.log`. *Later* keeps the download, and *Check for Updates...* installs it then, after checking it again.

Only a copy that the installer put there can update itself. A portable copy, or one you built, is offered the release's page instead.

With `checkForUpdates` on (the default; *Check for updates once a day* on the General page of Settings), Termi-nous also asks by itself when the last check was a day or more ago: it looks at that a few seconds after it starts, and every hour while it is open. When it last did is kept in `settings.json` as `lastUpdateCheck` (in UTC), and shown on the General page; a check that fails isn't recorded, so it is tried again an hour later, or at the next start. A newer version is told of once until Termi-nous is started again, in a banner, *Termi-nous 0.1.5 is available. Click here to update.*, which stays for five minutes, and in a Windows notification (when `notifications` is on) saying the same. Clicking either shows what changed, with *Download and install*. Nothing is downloaded until you ask, and nothing is sent to GitHub but the request itself.

## Limitations

- **Telnet isn't encrypted.** Anyone on the network path can read it, including passwords.
- **Serial sessions** haven't been tested with real hardware.
- **SSH passwords** are asked for by the OpenSSH client, not by Termi-nous, unless the host names a saved one.
