# Windows Multi-Terminal Host Feature Spec

## Overview
A Windows multi-terminal host should feel like a modern terminal workspace: fast, flexible, and built for developers working across local shells, PowerShell, WSL, SSH, and remote sessions. The product should reduce context switching, improve multitasking, and make terminal workflows feel native to Windows.

## Core Features

### 1. Multi-tab terminal workspaces
- Make each top-level tab represent a terminal or session type (for example PowerShell, SSH, or RDP).
- When a tab is opened, show the available and currently open sessions for that type, with an option to create a new session.
- Allow each tab to hold a named working context such as Development, Infra, Git, or Ops.
- Persist tab layout and session state across restarts.
- Provide quick switching with keyboard shortcuts and a command palette.
- Show a tab bar at the top of the screen that automatically slides out of view when inactive and reappears when the pointer or keyboard focus reaches its reveal area.
- Provide a configurable Windows hotkey to hide or reveal the tab bar on demand.
- Use the F keys to switch directly between tabs, with a clear on-screen indication of the tab mapped to each key.
- Support a global "Quake-style" drop-down mode summoned or dismissed from anywhere in Windows with a configurable hotkey.
- Show visual activity and bell badges on inactive tabs and panes when a long-running command completes, outputs new data, or awaits input, with optional Windows Toast notifications.

### 2. Flexible pane management
- Split panes horizontally and vertically.
- Support resizing panes with drag handles or hotkeys.
- Allow drag-and-drop tab and pane reordering, as well as detaching tabs or panes into separate windows and merging them back.
- Enable synchronized (broadcast) input across selected panes when needed.
- Include a "focus next pane" workflow for rapid navigation.
- Support toggling a single split pane to full-window zoom and restoring it without losing the underlying grid layout.

### 3. Multiple terminal profiles
- Support PowerShell, Command Prompt, Git Bash, WSL, and custom shells.
- Let users define per-profile defaults for startup directory, font, theme, and behavior.
- Support profile inheritance and custom environment variables.
- Add per-host color and icon customization for quick recognition.
- Support DOSBox (including DOSBox-X and DOSBox Staging) as a profile type:
  - Detect installed copies and offer each as a launchable session.
  - Embed the emulator's window in a pane or tab instead of leaving it as a separate floating window, with options to pop it out or run it full screen.
  - Let each profile set the DOSBox configuration file, the directories mounted as drive letters (defaulting to the current working directory as `C:`), and startup commands such as running a program or batch file.
  - Pass keyboard focus and hotkeys correctly between the emulator and Termi-nous, so the global shortcuts still work while DOSBox has the keyboard.
- Support leading AI agents and terminal harnesses (Claude Code, OpenAI Codex CLI, Gemini CLI, GitHub Copilot CLI, Aider, OpenCode, Hermes, OpenClaw, Goose, OpenHands, Crush, Amp, Kimi CLI, Qwen Code and DeepSeek):
  - Detect which are installed, natively or in WSL, and offer each as a profile that starts in the chosen project directory.
  - Render them faithfully by supporting the terminal features they rely on: 24-bit colour, synchronized output (mode 2026), bracketed paste, the Kitty keyboard protocol for modified keys such as Shift+Enter, OSC 8 hyperlinks, and focus reporting.
  - Turn their attention signals (bell, OSC 9 and OSC 777 notifications) into tab badges and Windows notifications, so a user knows when an agent is waiting for approval or has finished.
  - Allow several agents to run side by side in split panes, each in its own directory or Git worktree.
  - Accept dropped files and images as paths the agent can read, with Windows-to-WSL path translation where needed.

### 4. Windows-native integration
- Integrate cleanly with Windows Terminal settings and modern console behavior.
- Support Windows 11 features such as acrylic/blurred backgrounds, Snap Layouts, and modern DPI scaling.
- Work nicely with high-DPI displays and multiple monitors.
- Use native clipboard and file-system integration for copy/paste and drag-to-open behavior, including automatic Windows-to-WSL path translation (`C:\...` ↔ `/mnt/c/...`).
- Allow launching individual elevated (Run as Administrator) tabs or panes inside an existing non-elevated workspace without restarting the application.
- Integrate with the Windows 11 Explorer context menu ("Open in Termi-nous"), taskbar Jump Lists, and PowerToys Run.

### 5. Session management
- Keep sessions alive across restarts when the user chooses.
- Restore the previous layout and tab order on launch.
- Allow named sessions and saved workspaces.
- Support session grouping for project-based workflows.

### 6. Command and task automation
- Run tasks as reusable commands from a terminal or sidebar.
- Support startup commands per profile or per workspace.
- Allow quick commands like "npm install", "git pull", or "docker compose up" to run in a target pane.
- Expose a command palette for common actions such as new tab, split pane, rename, copy session ID, or toggle focus mode.

### 7. Search and buffer navigation
- Search terminal output across the active pane or all panes.
- Jump to previous command output with scrollback search.
- Support semantic prompt integration (OSC 133) to group commands, exit codes, execution durations, and outputs into navigable blocks with one-click copy, folding, or re-run.
- Support copy-on-select and easy block selection for terminal text.
- Allow text selection across panes for fast comparison, plus a built-in diff view to compare selected output or buffers between two panes.
- Provide an in-app clipboard history so users can find and reuse recently copied text.
- Provide optional per-session command history that mimics the Linux `history` command for terminals without native command history; users can enable or disable it.
- Support customizable regex highlighting and triggers to colorize patterns (such as `ERROR`, `WARN`, IP addresses, or stack traces) and fire visual or audio alerts.
- Support clickable smart links (Ctrl+Click) for file paths, line numbers, URLs, Git commit hashes, and IP addresses.
- Export text-session output to files, with options to export an individual session or all text sessions.
- Integrate with Everything (voidtools) for instant local file search: find files and folders by name across all drives from the command palette or a search box, then insert the path at the cursor (quoted, or translated for WSL), open a new session in that folder, `cd` there, open the file in the editor, or upload it to a remote host through the files sidebar. Use the Everything SDK or IPC when Everything is running, and fall back to Windows Search or a plain directory scan when it isn't.

### 8. Remote, SSH, and serial support
- Connect to local Linux environments, SSH targets, and remote servers through a single interface.
- Maintain distinct profiles for local and remote sessions.
- Support creating, importing, organizing, and using cryptographic login keys for authenticated sessions.
- Protect stored private keys with Windows secure storage (DPAPI / Windows Hello), and support passphrase-protected keys, FIDO2/WebAuthn hardware keys (such as YubiKey), and external SSH agents (1Password, Bitwarden, Pageant).
- Support remote host key management, SSH agent forwarding, and multi-hop bastion/jump host (`ProxyJump`) chaining.
- Provide a dedicated SSH port-forwarding and tunnel manager for Local (`-L`), Remote (`-R`), and Dynamic SOCKS (`-D`) tunnels with live status and auto-reconnect.
- Provide a clear visual distinction between local, WSL, and remote terminals.
- Support FTP, SFTP, and TFTP connections for transferring files to and from remote hosts, including an optional SFTP sidebar that automatically follows the active SSH session's working directory.
- Support VNC and RDP connections to remote desktops from the same workspace.
- Support serial console sessions on any available COM port, with configurable connection settings (baud rate, data bits, parity, stop bits, flow control), configurable line/character transmit delays, hex/ASCII views, and XMODEM/YMODEM/ZMODEM file transfers.
- Provide a built-in TFTP server for loading firmware and configurations onto network devices and saving them back:
  - Start and stop it on demand from the tab bar or command palette, serving a chosen folder, and show it as running so it is never left on by accident.
  - Let users choose the listening address and port (69 by default), whether devices may upload as well as download, and whether existing files may be overwritten.
  - Keep transfers inside the served folder, refusing paths that try to leave it.
  - Support the common option extensions (block size, transfer size, timeout, and window size) for faster transfers of large images.
  - Show each transfer live with the device's address, file name, direction, progress, and result, and keep a log of recent transfers.
  - Offer to add the Windows Firewall rule it needs, and explain clearly when the port is already in use by another TFTP server.

### 9. Customization and theming
- Allow themes, fonts, icon packs, transparency, and background image support.
- Provide dark, light, and high-contrast modes consistently across the entire UI (tab bar, section menus, command palette, overlays, pane headers, status banners, and high-contrast borders/text).
- Support per-profile appearance settings and custom color palettes.
- Make theme presets easy to import/export.

### 10. Productivity shortcuts
- Offer keyboard-first workflows for tab creation, pane switching, resizing, and renaming.
- Provide configurable shortcuts with conflict detection.
- Support mouse-free operation for accessibility and power users.
- Include focus mode and distraction-free layout options.

### 11. Split-task workflows
- Allow a pane to be dedicated to logs, build output, or local shell while another pane is used for interactive development.
- Support multiple panes per tab with independent working directories.
- Allow quick pane duplication for repeated workflows or testing commands.

### 12. Performance and reliability
- Start quickly with low memory overhead.
- Keep large scrollback buffers manageable without freezing the UI.
- Recover gracefully from crashed sessions or process exits.
- Avoid blocking the main UI while running long-output commands.

### 13. Accessibility
- Support keyboard navigation, screen-reader labels, and readable contrast ratios.
- Allow adjustable fonts, zoom levels, and pane spacing.
- Expose accessibility-friendly terminal color themes.
- Ensure focus states and status indicators are clearly visible.

### 14. Extensibility
- Support plugins or extensions for custom commands, integrations, and workflows.
- Allow integration with Git, Docker, Kubernetes, and CI tooling.
- Make scripts and automation easy to add without editing core application logic.

### 15. AI assistant
- Provide an in-app chat interface for asking questions and getting help with terminal workflows.
- Support both cloud AI providers and local/offline LLM endpoints (such as Ollama, LM Studio, or ONNX Runtime) for privacy-sensitive or air-gapped environments.
- Offer inline natural-language-to-command translation directly at the prompt without auto-executing.
- Automatically redact or mask secrets, tokens, passwords, and private keys before sending terminal context to external AI providers.
- Allow users to explicitly grant the AI control of selected sessions, without access to other sessions by default.
- Show the AI's actions and session output clearly, and let users pause or revoke access at any time.
- Require user confirmation before executing potentially destructive or sensitive commands.
- Keep AI access and actions scoped to the sessions the user selected.

### 16. Security, auditing, and secret management
- Provide a built-in secret vault backed by Windows Credential Manager / DPAPI to inject sensitive environment variables or credentials into sessions without exposing them in plaintext config or shell history.
- Integrate with password managers (1Password, Bitwarden, KeePass/KeePassXC, Dashlane, Keeper, and the Windows Credential Manager) through their command-line tools or local APIs: fill passwords at login and `sudo` prompts and in the askpass box for tunnels and file transfers, link saved hosts to vault entries, and inject secrets as environment variables. The user unlocks the password manager and approves each use, and nothing retrieved is stored, logged, recorded, or shown on screen.
- Include smart paste protection that warns before pasting multi-line commands, privileged commands (`sudo`, `rm -rf`), or clipboard text containing hidden ANSI escape sequences.
- Support timestamped session recording and audit logging (including `asciicast` playback format) with optional automatic logging for production profiles.
- Offer a one-click privacy / screen-sharing mode that masks IP addresses, hostnames, and sensitive variables on screen during demos or calls.

### 17. Rich terminal graphics and structured output
- Support inline terminal graphics protocols including Sixel, Kitty graphics protocol, and iTerm2 inline images (OSC 1337).
- Provide an optional collapsible inspector for rendering structured command output such as JSON, YAML, CSV tables, and Markdown. *(Done, as the Output Inspector plugin: JSON, YAML, CSV, column tables and Markdown.)*

### 18. Configuration portability and dynamic discovery
- Store user configuration in a clean, schema-validated `JSONC` file for easy Git/dotfiles synchronization while keeping secrets isolated in Windows secure storage.
- Support shared, version-controlled team connection books for importing or syncing common SSH/RDP/Serial host inventories and command snippets across a team.
- Automatically discover and populate connection profiles from `~/.ssh/config`, installed WSL distributions, Docker/Podman containers, Hyper-V VMs, and cloud CLIs (AWS SSM, Azure Bastion, GCP IAP).

## Recommended UX Principles
- Keep terminal workflows fast and visual.
- Make common actions available in under three clicks or one shortcut.
- Preserve user context across sessions and restarts.
- Respect Windows conventions while supporting developer workflows from Linux and Unix environments.

## Target User Scenarios
- Full-stack development across local app, backend, database, and container terminals.
- DevOps monitoring with logs, deployment commands, and shell tasks side by side.
- System administration with local shell plus multiple remote SSH sessions.
- Power users who prefer keyboard-driven multi-pane workflows.

## Success Criteria
The experience should feel like a high-quality terminal workspace, not just a tabbed console. A successful multi-terminal host should let a user:
- manage multiple active tasks in one window,
- switch contexts instantly,
- maintain reliable local and remote sessions,
- customize the environment without friction, and
- work efficiently with minimal distraction.

## Remaining Gaps & Polish
- **Password Managers deeper integration (§16):** Fill the SSH askpass dialog (tunnels and SFTP) directly from Password Managers, and allow linking saved SSH, RDP, VNC, and FTP hosts to Secret Vault or Password Manager entries. Done for Secret Vault and Windows Credential Manager entries (`passwordFrom`) on all four, and for 1Password, Bitwarden, KeePassXC, Dashlane and Keeper entries on RDP, VNC and FTP (plugin API 7); still to do: those on SSH hosts, whose askpass program has no plugins.
- **PowerToys Run integration (§4):** Launch Termi-nous profiles, folders, and named workspaces directly from PowerToys Run. Done ([tools/powertoys-run](tools/powertoys-run)): profiles, named workspaces, and folders typed as paths.
- **Everything Search → SFTP upload (§7):** Send a file or folder found in Everything Search straight to the active SSH session's remote files (SFTP) sidebar for upload.
- **Light & High-Contrast UI polish (§9 / §13):** *(Done: unified `UiPalette` across tab bar, section menus, overlays, pane headers, dividers, status banners, and WCAG AAA high-contrast borders/focus indicators.)*
- **Documentation cleanup (`readme.MD`):** *(Done.)*
