# Remaining Tests

Tests that haven't been done yet, in the running program unless it says otherwise. When one is done, it moves from here to the testing table in [progress.MD](progress.MD); anything built without being tried is added here.

Live tests may use every monitor and the real keyboard, mouse and clipboard (allowed since 2026-12-04); the clipboard's text is put back afterwards. Each needs only Termi-nous's own test copy running, and restores `settings.json`, `workspace.json` and `known_hosts` afterwards.

## Waiting for permission

- [ ] **Monitors with different scaling:** moving the panel between them, and a plugin window in a pane at 150% or more. All three monitors here are at 100%; testing it means changing Windows' display scaling.

## Needs something not on the test machine

- [ ] **1Password** in the Password Managers plugin: listing logins through `op`, the app's unlock prompt, and typing a password. Needs the 1Password CLI with the app's CLI integration.
- [ ] **Bitwarden** in the Password Managers plugin: a locked vault, *Unlock Bitwarden...* with the master password, listing, typing a password, and *Lock Bitwarden Again*. Needs the Bitwarden CLI, logged in.
- [ ] **Podman** in the Containers plugin, alongside Docker (the names marked with their engine). Needs Podman.
- [ ] **An AI agent installed inside WSL**, found by *Look for agents in WSL*, and started in a folder from there.
- [ ] **A serial device:** sessions on a real port, flow control, delays, and local echo; file transfers over it (with RTS/CTS and XON/XOFF), and the hex view of what it sends.
- [ ] **File transfers with other programs:** `sz`/`rz` (lrzsz) on Linux, over telnet and serial, both ways; Tera Term or a device's boot loader with XMODEM and YMODEM. Only Termi-nous's own protocols against each other have been tried. In WSL, lrzsz would need installing (`sudo apt install lrzsz`), and WSL sessions go through Windows' pseudoconsole, which isn't 8-bit clean, so it would need to be over telnet or SSH from there.
- [ ] **A real network device for the TFTP server**, across a network rather than loopback.
- [ ] **SSH password logins** (not keys), in a tab and through the askpass box for tunnels and the files sidebar. Needs a test server that checks passwords.
- [ ] **PowerShell 7 installed under Program Files** (only the Microsoft Store one is installed), also as administrator, and a 32-bit or side-by-side one (such as `6` or `7-preview`) there.
- [ ] **PowerShell as a .NET tool or from Scoop**, as administrator (neither is installed), including Scoop in a folder set by `SCOOP`, and when the administrator is another account (the helper then looks in that account's folders and won't find it).

- [ ] **Remote Desktop with a Windows computer:** Windows' sign-in before connecting (NLA: the password box, and the password saved), the administrative session, a Remote Desktop Gateway, full screen from the popped-out window, zooming a pane, and a computer that can't be reached. Tested with xrdp only, as Windows Home can't be connected to.

## Can be done here

- [ ] **Clicking in the other lists drawn over the terminal:** the session launcher, clipboard history and command history, and a list scrolled down with the arrow keys before the click (the rows clicked follow the scroll).
- [ ] **AI Assistant, the rest:** a refusal and the server-side fallback (Claude), which ordinary requests don't bring about; a wrong or revoked key; no network; *Forget the saved key* in the settings dialog; *Type it* with broadcast input on (refused); the light and high contrast themes; `TN_TEXT_LAST_COMMAND` in PowerShell and WSL (tried in Command Prompt).
- [ ] **AI Agents, the rest:** an agent given a prompt and working (Claude Code's weekly limit was nearly used up; Gemini CLI needs the user's key typed into it, as Google sign-in is no longer offered to it for individuals); *Choose a folder...*; the folder remembered across restarts; the VS Code Copilot shim (it may download the Copilot CLI).
- [ ] **Antigravity CLI (`agy`) in the AI Agents tab:** found where its installer puts it (`%LOCALAPPDATA%\agy\bin`) and on the `PATH`, started in a folder, its Google sign-in in the browser, and in WSL. Unit-tested only; needs Antigravity CLI installed.
- [ ] **AI Agents:** a WSL session's folder offered through `\\wsl.localhost`, and a Windows agent starting there.
- [ ] **DOSBox:** an emulator started in the session's folder and with *Choose a folder...*, and the folder remembered (a recent folder is tested); *Add a game...* and the game it saves; the plugin unloaded while DOSBox runs.
- [ ] **DOSBox in its pane:** the keyboard going to it when its pane becomes the active one by `Alt`+arrow rather than a click; the mouse captured inside it; resizing its pane by dragging the divider (the original DOSBox keeps the size it started at); DOSBox-X's picture keeping its proportions (it stretches to the pane); full screen (`Alt+Enter`) once popped out; the panel sliding away and back with it in view (auto-hide on); a configuration file, CD images and folders as CD-ROM drives; two DOSBox panes side by side; DOSBox's audio.
- [ ] **Terminal features for agents:** synchronized output with a real program (no tearing, and an update that never ends shown after a second); an OSC 8 link to the web or a local file opened (it opens a browser or editor, which may come up on another monitor); the notification banner when Termi-nous has the focus but another pane is active; the Windows notification when another program has the focus (Windows shows it on the primary display); progress when busy without a percentage (the moving piece) and when paused, and several sessions of one section reporting at once; focus reports to a Windows program (rather than WSL); Kitty keyboard keys to a Windows program, with Alt, with flag 8 (every key), and with a non-English keyboard layout; with Claude Code, Codex or another agent itself.
- [ ] **Inline images:** JPEG, GIF (and an animated one, which shows its first frame) and BMP; `imgcat` and other real tools; an image scrolled into the scrollback and back, and out of it altogether; on the alternate screen (in `less` or `vim`); a pane resized under one; a very large image (the size and memory limits); a file that isn't really an image; Sixel from a serial session; Sixel with HLS colours.
- [ ] **Kitty graphics:** real programs (`kitten icat`, `timg`, `chafa`, yazi's previews) over SSH-less routes such as telnet or serial; raw RGBA with transparency; placements deleted by other `d=` keys (only `a`, `A`, `i` and `I` are handled; others delete all on the screen); an image shown again after the 256 kept ones have pushed it out; a very large image sent in many pieces (the 64 MB limit).
- [ ] **Output Inspector:** Markdown from a real tool (an AI agent's answer, `gh` or `glow` output) and long documents; numbered lists and lists with paragraphs between items; rows copied as CSV from the right-click menu; *Selection* and *Last command's output* as the source (the latter in a shell with OSC 133 shell integration, such as WSL with it set up); *Whole session* and the automatic fall back to it; JSON Lines, several YAML documents and a Markdown table in the running program; a large output (thousands of rows, a tree level over 20,000 items); the panel beside the remote files sidebar, each coming back when the other closes; Tab between its controls, and the mouse wheel over it; the light and high contrast themes; the plugin unloaded while the panel is open.
- [ ] **File transfers in the running program:** sending several files at once from the picker; *Receive a File with XMODEM...*, which asks for a name; `autoZmodem` off and `folder` set; a transfer under way when the plugin is unloaded or the tab closed; a large file (speed, and the progress line); the hex view in a serial session (its local echo goes through the hex view too).
- [ ] **Folding output:** a fold with the view scrolled up, and output scrolling on under it; a search match in folded output unfolding it; selecting and copying across a fold; an image in folded output; `Fold All` over many commands; resizing a pane with folds; PowerShell 7 and a profile with its own prompt (Oh My Posh); PSReadLine redrawing its prompt; `shellIntegration` off.
- [ ] **Everything Search:** *New session there*, *Open*, *Show in folder* and *Copy path*; inserting paths into WSL, Git Bash and PowerShell sessions (only unit-tested); Up and Down from the search box; *Start Everything* when it isn't running.
- [ ] **Password Managers:** *Password and Enter* and *Type user name*; the refusal while typing goes to all panes; a credential typed into a session that has the in-app command history on (unit-tested only).
- [ ] **The plugins added since the plugin tests** (AI Agents, Containers, Everything Search, Password Managers) unloaded and loaded again from the Plugins page while running, including AI Agents refusing to unload while it looks in WSL.
- [ ] **The files sidebar:** dropping files and folders onto it from Explorer, and an actual mouse drag out of it into Explorer.
- [ ] **The Administrator shells' approval prompt** (Windows is set to approve without asking).
- [ ] **The TFTP server's firewall button**, which changes the system's firewall settings, so only with a go-ahead.
- [ ] **The Session Finished notification** seen on screen.
- [ ] **Keyboard navigation** in the Settings dialog.
- [ ] **VNC, the rest:** AltGr characters and dead keys on a keyboard layout that has them, typed for real (dead keys were tested by posting the messages Windows sends); servers other than TigerVNC and x11vnc (RealVNC, UltraVNC, macOS Screen Sharing with a VNC password); ZRLE from x11vnc and other servers; a slow network (the window waits for a message being read before it paints).
- [ ] **Light and high contrast themes, and backdrops** (Mica, Acrylic), including the files sidebar and the tab bar's switches in the light theme.
- [ ] **Dragging and dropping files** onto a terminal pane, with WSL path translation.
