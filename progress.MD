# Termi-nous Development Progress

## Completed Components (Milestone 1 — Native Visual C++ MVP)

- [x] **Feature Specification ([features.MD](file:///home/bolandl/Documents/dev/Windows/Termi-nous/features.MD))**:
  - 18-category specification covering multi-tab workspaces, split panes, profiles, Windows 11 native integration, session management, task automation, search/buffer navigation, remote/SSH/serial, theming, shortcuts, accessibility, extensibility, AI assistant, security/auditing, terminal graphics, and config portability.
- [x] **UTF & JSONC Foundation ([src/Utf.h](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Utf.h), [src/Json.h](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Json.h), [src/Json.cpp](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Json.cpp))**:
  - Zero-dependency UTF-8 / UTF-16 / UTF-32 conversion utilities.
  - Full JSONC parser (supports `//` and `/* */` comments and trailing commas) and formatted serializer.
- [x] **Portable VT/Xterm Terminal Emulator ([src/Terminal.h](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Terminal.h), [src/Terminal.cpp](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Terminal.cpp))**:
  - Screen + alternate screen buffer (`?1049h/l`), configurable scrollback, resize with scrollback push/pull.
  - CSI/ESC/OSC sequences, SGR attributes (bold, faint, italic, underline, inverse, strikethrough, 16-color, 256-color, 24-bit TrueColor), DEC special graphics, wide CJK/Emoji cells.
  - Semantic shell integration (`OSC 133` A/B/C/D command marks & exit codes), working directory tracking (`OSC 7` and `OSC 9;9`), window title (`OSC 0/2`).
  - Block (`Alt+Drag`) and linear text selection/extraction and case-sensitive/insensitive scrollback search.
- [x] **Configuration & Dynamic Discovery ([src/Config.h](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Config.h), [src/Config.cpp](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Config.cpp))**:
  - `%APPDATA%\Termi-nous\settings.json` loader and default generator.
  - Profile inheritance (`defaults` + `inherits` chain), custom environment variables, startup commands, color schemes (*Campbell*, *One Half Light*, *High Contrast*, *Dracula*).
  - Configurable keyboard shortcuts with automatic conflict detection.
  - Dynamic profile discovery for Windows PowerShell, PowerShell 7 (`pwsh`), Command Prompt, Git Bash, installed WSL distributions (via `HKCU\Software\Microsoft\Windows\CurrentVersion\Lxss`), and `~/.ssh/config` hosts.
- [x] **Session Transports ([src/Session.h](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Session.h), [src/Session.cpp](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Session.cpp))**:
  - `ConPtySession`: Windows Pseudo Console (`CreatePseudoConsole`), custom environment blocks, working directory, startup command injection, background reader thread.
  - `SerialSession`: Win32 COM port (`DCB`, baud rate, data bits, parity, stop bits, RTS/CTS, DTR/DSR, XON/XOFF, character & line transmit delays, local echo, newline mode).
  - `PaneSession`: Regex trigger highlighting & alerts, per-session command history (`history` command emulation), and asciicast v2 (`.cast`) session recording.
- [x] **SSH and Telnet Hosts (src/Telnet.h, src/Telnet.cpp, src/SettingsDialog.cpp)**:
  - A Hosts page in the settings dialog adds, edits and removes SSH and telnet hosts, saved as `hosts` in `settings.json` and listed in the SSH and Telnet sections. SSH runs the OpenSSH client; telnet is built in (echo, window size, terminal type).
- [x] **Saved Serial Ports (src/SerialPorts.h, src/SerialPorts.cpp, src/SettingsDialog.cpp)**:
  - A Serial page in the settings dialog saves named serial configurations as `serialPorts` in `settings.json`, with a fixed port or one chosen from the available ports each time.
- [x] **Elevated Shells (src/Elevated.h, src/Elevated.cpp)**:
  - `Ctrl+Shift+A` (Command Prompt), `Ctrl+Shift+S` (Windows PowerShell), `Ctrl+Shift+G` (Git Bash) or their submenus, which also offer PowerShell 7 if installed, open a shell as administrator inside a non-elevated workspace, through an elevated helper process limited to those shells. Marked `ADMIN` in the submenu and pane header; never restored elevated.
- [x] **Workspace & Split-Pane Tree ([src/Workspace.h](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Workspace.h), [src/Workspace.cpp](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Workspace.cpp))**:
  - Recursive horizontal/vertical split-pane binary tree, pixel layout calculator, drag-resizable divider hit-testing.
  - Directional neighbor focus (`Alt+Arrows`), next-pane cycling (`Ctrl+Shift+O`), single-pane zoom toggle (`Ctrl+Shift+Z`), synchronized broadcast input (`Ctrl+Shift+B`), and JSON workspace serialization (`%APPDATA%\Termi-nous\workspace.json`).
- [x] **Direct2D + DirectWrite Renderer ([src/Renderer.h](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Renderer.h), [src/Renderer.cpp](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/Renderer.cpp))**:
  - Drop-down panel at the top of the active monitor: a tab bar with the terminal attached, sliding together (auto-hiding or pinned; settings dialog on `Ctrl+Alt+Space`) with one always-present tab per session type (PowerShell, Command Prompt, Git Bash, WSL, Serial, Telnet, SSH, then custom profiles), each opening a submenu of its sessions with `Ctrl+Alt+F1` to `F12`, activity/bell dots, per-profile color accents, session kind pills (`LOCAL`, `WSL`, `SSH`, `SERIAL`).
  - Hardware-accelerated terminal cell renderer, scrollbar, selection/search/trigger highlights, privacy/screen-share mode masking (`Ctrl+Shift+M`), and interactive overlays.
- [x] **Main Application Window ([src/AppWindow.h](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/AppWindow.h), [src/AppWindow.cpp](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/AppWindow.cpp), [src/main.cpp](file:///home/bolandl/Documents/dev/Windows/Termi-nous/src/main.cpp))**:
  - Per-Monitor V2 DPI scaling, Windows 11 dark mode & Mica/Acrylic backdrop (`DwmSetWindowAttribute`), show/hide global hotkey (`Ctrl+Alt+~`), `Ctrl+Alt+F1`–`F12` tab switching, `Ctrl+Click` smart links (`http(s)://` and `file:line`), Smart Paste Protection dialog, Windows-to-WSL drag-and-drop path translation, and session text export (`Ctrl+Shift+E`).
- [x] **Build System & Visual Studio 2026 Project Files**:
  - [Termi-nous.sln](file:///home/bolandl/Documents/dev/Windows/Termi-nous/Termi-nous.sln) and [Termi-nous.vcxproj](file:///home/bolandl/Documents/dev/Windows/Termi-nous/Termi-nous.vcxproj) for direct Visual Studio 2026 solution builds.
  - [CMakeLists.txt](file:///home/bolandl/Documents/dev/Windows/Termi-nous/CMakeLists.txt) and [CMakePresets.json](file:///home/bolandl/Documents/dev/Windows/Termi-nous/CMakePresets.json) for CMake builds and cross-platform unit testing.
  - [tests/core_tests.cpp](file:///home/bolandl/Documents/dev/Windows/Termi-nous/tests/core_tests.cpp) unit test suite (all tests passing).

---

## How to Build in Visual Studio 2026
1. **Option A — Solution File**: Open [Termi-nous.sln](file:///home/bolandl/Documents/dev/Windows/Termi-nous/Termi-nous.sln) in Visual Studio 2026, select `Debug | x64` or `Release | x64`, and press `F5` (Build & Run).
2. **Option B — CMake Folder**: In Visual Studio 2026, choose **File → Open → Folder...**, select the `Termi-nous` folder, and build the `Termi-nous.exe` target.

---

## Next Steps (Milestone 2+)
- [ ] **Phase 2 — Native SSH Tunnel Manager & Follow-CWD SFTP Sidebar**:
  - Add an SFTP file-tree sidebar synced to the active SSH pane's `OSC 7` working directory, plus a visual Local (`-L`) / Remote (`-R`) / Dynamic SOCKS (`-D`) port-forwarding manager.
- [ ] **Phase 3 — Scoped AI Assistant Sidebar**:
  - Add an in-app chat & inline `#` prompt translator supporting local Ollama/LM Studio and cloud endpoints, with automatic secret redaction and per-pane session permission toggles.
- [ ] **Phase 4 — Embedded Remote Desktops (RDP & VNC) & Serial File Transfers**:
  - Embed the Windows RDP ActiveX control and VNC viewer inside workspace tabs, and add hex/ASCII split view + X/Y/ZMODEM file transfer to `SerialSession`.
- [ ] **Phase 5 — Rich Terminal Graphics & Structured Output Inspector**:
  - Add Sixel / Kitty / iTerm2 (`OSC 1337`) inline image rendering and a collapsible JSON/YAML/CSV inspector pane.
