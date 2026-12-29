# Building and development

Termi-nous uses no third-party libraries. Next to the program it ships Microsoft's own build of ConPTY (`conpty.dll` and `OpenConsole.exe`, MIT-licensed, as Windows Terminal uses it; see [third_party/conpty](../third_party/conpty/README.md)), and uses the older one built into Windows if they are missing.

- [Requirements](#requirements)
- [Building](#building)
- [Development](#development)

## Requirements

- 64-bit Windows 10 version 1809 or later, or Windows 11. Development and testing are done on Windows 11.
- To build: Visual Studio 2026, or the Visual Studio Build Tools, with the **Desktop development with C++** workload.

Optional: Git for Windows in Program Files for Git Bash, the OpenSSH client for SSH, and WSL for Linux.

## Building

Prebuilt Windows x64 MSI installers are available on the [GitHub Releases](https://github.com/LukeBoland/Termi-nous/releases) page. To build from source:

### Visual Studio

Open `Termi-nous.sln`, choose `Release | x64` and build. The program is written to `x64\Release\Termi-nous.exe`, and its plugins to `x64\Release\plugins`. The RCON and Web Consoles plugins and the test programs aren't in the solution; build them with CMake. Releases are built with CMake too, which also turns on the compiler's protections against memory bugs (`/guard:cf`, `/sdl`, `/CETCOMPAT`) and gives the program its version number.

### CMake

From a *Developer Command Prompt for VS*, with CMake 3.21 or later and Ninja (both come with the C++ workload):

```bat
cmake --preset windows-x64-release
cmake --build out/build/windows-x64-release
ctest --test-dir out/build/windows-x64-release --output-on-failure
```

Use `windows-x64-debug` for a debug build. The plugins are written to `plugins` in the build folder.

#### Memory-safety tests

Three test programs look for buffer overruns, leaks, use after free and null pointers. All of them run with `ctest`:

- `robustness_tests` covers every parser of outside input. That's 44 targets: the terminal and what is read back from it (copying, searching, folding, comparing), text that goes into a shell or a file's name, settings (restored from a git repository too), saved layouts and the other files and keys of JSON (AI agents' requests and the codes given for them, the *More Settings* page, connection books, icon packs, Windows Terminal's settings), `~/.ssh/config`, Sixel, telnet, FTP, SFTP and its downloads, VNC, TFTP, file transfers, AI streams, Markdown, password-manager output, Everything's replies, SNMP and network controllers' answers and more ([tests/fuzz_targets.h](../tests/fuzz_targets.h)). Each target gets:
  - no input;
  - every single byte;
  - every prefix of its sample inputs, and each byte set to 0x00 and 0xFF;
  - megabyte inputs;
  - 2000 mutations (set `TN_FUZZ_ITERATIONS` for more).

  Each input is in a block of exactly its size, so AddressSanitizer sees a read of even one byte past the end. In a Debug build the CRT heap is checked after each target for overruns and leaks. A failed assertion prints the input and saves it to `robustness-failure.bin`. Rerun it with `robustness_tests --input <target> <file>`. To run only some targets, name them (`robustness_tests terminal json`); groups can run side by side, each from its own folder. A full AddressSanitizer run in one process takes about half an hour.
- `plugin_contract_tests` loads and unloads every plugin six times against a stand-in host. It calls every function with:
  - null, empty, unknown, invalid UTF-8 and 70,000-character strings;
  - error buffers of 0 to 7 bytes, with guard bytes after them.

  It checks for crashes, writes past the buffer, a missing NUL, heap leaks, and windows whose procedure is in the unloaded DLL. It also checks for threads left running, and for growth in handles, GDI objects and USER objects. Telnet sessions are opened against a local server that floods them with output. They are closed while connecting and while output is arriving, and some are left open for Unload to close. No callback may arrive after a session is closed. Termi-nous's own side of the API is called the same way, through a probe plugin.
- `core_tests` has the rest of AI agent access: wrong codes, also from several programs at once; the pipe against programs that send wrong lengths, pieces or nothing, or hang up; `termi-nous-agent.exe` given junk; and the windows that show the code and ask, opened and closed over and over. Handles, GDI objects and USER objects must not grow.
- `plugin_contract_tests --self-test` shows that each check works. It runs the probe plugin with seven deliberate faults (`TN_PROBE_FAULT`) and expects each one to be reported.

Build with AddressSanitizer to catch any out-of-bounds read or write, on the heap or the stack, and any use after free:

```bat
cmake --preset windows-x64-asan
cmake --build out/build/windows-x64-asan --target robustness_tests plugin_contract_tests core_tests
ctest --test-dir out/build/windows-x64-asan --output-on-failure
```

To fuzz with libFuzzer, configure with the `windows-x64-fuzz` preset and build `fuzz_targets`. `python tests\run_fuzz.py --seconds 300 --jobs 5` then runs every target, or those named after the options, and lists what it found. It starts each corpus from the samples if `robustness_tests` has been built with `windows-x64-debug`. Findings are saved in `out\build\windows-x64-fuzz\findings\<target>`; delete them once fixed, or they are counted again. To run one target yourself, choose it with `TN_FUZZ_TARGET`, for example `set TN_FUZZ_TARGET=terminal` and then `fuzz_targets corpus\terminal -max_total_time=600`.

The program's own windows are checked live by `python tests\live_window_leaks_test.py [rounds] [parts]`. It opens and closes tabs, split panes, the settings dialog, the palette and find overlay, and detached panes and tabs, 15 rounds by default. The program's GDI objects, USER objects, kernel handles and top-level windows must not grow. When handles grow, it names the types and named objects there are more of ([tests/handle_types.py](../tests/handle_types.py)). Handles that NVIDIA's capture module (`nvspcap64.dll`) opens for each Direct3D device and never closes aren't counted. `python tests\live_ssh_flood_test.py [rounds]` does the same for SSH sessions: a local server floods every shell, and a duplicated SSH pane is closed while connecting, as the flood begins and after seconds of it. Each pane's `ssh.exe` must end and the server must see it go.

`python tests\live_lifetimes_test.py [parts]` does things at the moment something they use goes away: a click where a pane has just closed, a detached window closed while it asks about a paste, a plugin unloaded with a session in a detached window, Termi-nous closed with a plugin's dialog open. Run it on the AddressSanitizer build, by setting `TN_LIVE_EXE` to that `Termi-nous.exe`. The FTP part needs pyftpdlib (see [tests/ftp_test_server.py](../tests/ftp_test_server.py)).

For MSVC's static analysis, build everything in a folder of its own, from a Visual Studio developer prompt:

```bat
cmake --preset windows-x64-release -B out/build/analyze "-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /EHsc /analyze /external:anglebrackets /external:W0 /analyze:external-"
cmake --build out/build/analyze -- -k 0
```

Judge each warning from the code. Most of those there now are C6262, a function with more than 16 KB on the stack, which is fine where it isn't recursive.

`Termi-nous.exe` runs portably from wherever you put it, with its `plugins` folder beside it. To package a release build as a Windows Installer (`.msi`) with WiX (.NET tool v4/v5 and `WixToolset.UI.wixext` installed):

```bat
cmake --preset windows-x64-release
cmake --build out/build/windows-x64-release
cpack --config out/build/windows-x64-release/CPackConfig.cmake -G WIX -B out/packages
```

## Development

| File | Contents |
|---|---|
| `src/Terminal` | Terminal emulator (portable) |
| `src/Json`, `src/Utf.h` | JSON with comments, text encoding (portable) |
| `src/Config`, `src/Timezone` | Settings, profiles, shortcuts, finding shells, and per-server remote timezone clock formatting |
| `src/FindFiles`, `src/FileSearch`, `src/ShellPaths` | The Find Files window, Windows Search and the folder scan, and paths as each shell wants them |
| `src/Workspace` | Tabs, sections, split panes, saving the workspace |
| `src/Session`, `src/PacedWriter` | Panes, and shells in a pseudoconsole |
| `src/Elevated` | Administrator shells and their helper |
| `src/KeyHook` | Shortcuts that other programs hold |
| `src/Renderer` | Drawing with Direct2D and DirectWrite (including cached tab bar icons) |
| `src/AppWindow`, `src/TabBar`, `src/DetachedWindow` | The terminal window, drop-down tab bar, hotkeys, and standalone detached tab/pane windows |
| `src/MoreSettings` | The settings on the *More Settings* page: names, kinds, defaults and limits. Add new ones here |
| `src/SettingsDialog`, `src/DialogKit.h`, `src/PluginIcons.h`, `src/icons/` | Unified scrollable Settings & About dialog, dialog helpers, and multi-resolution `.ico` assets |
| `src/PaneGrid`, `src/BannerLayout`, `src/HostClockWindow` | Where a pane's grid, the banners and a remote host's clock go |
| `src/Folds`, `src/PaneDiff`, `src/SearchAll` | Folding command output, comparing panes, and finding in all sessions |
| `src/Images`, `src/KittyKeys`, `src/SyncGate`, `src/Paste` | Inline images, the Kitty keyboard protocol, synchronized output, and what is pasted |
| `src/LoadingScreen` | The window shown while plugins load |
| `src/Updater`, `src/AppUpdate.cpp` | Updates from the GitHub releases, and their boxes and banner |
| `src/AgentAccess`, `src/AgentPipe`, `src/AgentHost.cpp`, `src/AgentBox`, `src/AgentClient.cpp` | [AI agents controlling Termi-nous](ai-agents.md): requests, codes and what needs the user's yes; the pipe; doing what they ask; the windows with codes and questions; and `termi-nous-agent.exe`, the command they run |
| `src/ShellIntegration`, `src/Autostart` | The command line and *Open in Termi-nous* in Explorer, and starting at sign-in |
| `src/WtImport` | Importing from Windows Terminal's settings |
| `src/ErrorLog`, `src/GuardedProc.h`, `src/Secrets` | `errors.log`, window procedures no exception gets out of, and masking secrets |
| `src/SettingsDirectory.cpp`, `src/FileNames.h`, `src/Win32Common.h` | Where the settings are, names for local files, and shared Windows includes |
| `src/Theme`, `src/IconPack`, `src/Accessibility` | UI chrome palettes (`dark`/`light`/`highContrast`), background pictures, scheme import/export, icon packs, and Windows UI Automation screen reader support |
| `src/SecretVault`, `src/CredentialsDialog`, `src/AuditLog`, `src/ConnectionBook` | Credentials in Windows Credential Manager, with the Secret Vault (`vault:<name>`), and the one window for choosing, adding, editing and deleting them, structured `audit.jsonl` logging, and shared JSONC connection books |
| `src/SettingsRepository`, `src/SettingsRepositoryDialog` | Uploading the settings files to a git repository and restoring them: checking the address, the files for secrets and what comes back, running git, and the dialogs |
| `src/HostLookup`, `src/AllHostsDialog` | The host lookup list: a record for each computer with all that is known about it, read and saved in the form of each plugin's own list; moving hosts there from those lists; and the window that shows them |
| `src/Plugins`, `src/PluginHost` | Loading plugins, and what Termi-nous does for them |
| `include/TermiNousPlugin.h` | The [plugin interface](plugin-api.md) (API v13) |
| `plugins/PluginKit.h` | C++ helpers for plugins |
| `plugins/agents` | AI agents: finding them, natively and in WSL, and choosing a folder; Ollama's and llama.cpp's local models |
| `plugins/cloud` | Cloud & VMs: Hyper-V VMs, AWS SSM, Azure Bastion / Azure CLI, GCP IAP discovery, named scopes and saved cloud hosts |
| `plugins/containers` | Docker and Podman containers |
| `plugins/inspector` | The Output Inspector: reading JSON, YAML, CSV, column tables and Markdown (`Structured`), and its panel |
| `plugins/dosbox` | DOSBox: finding it, games, and its command line |
| `plugins/FolderKit` | Folders for plugins: a terminal's folder as a Windows one, and recent folders |
| `tests/fake_dosbox.cpp` | A stand-in for DOSBox, for testing the plugin where DOSBox isn't installed |
| `tests/xfer_peer.cpp` | A telnet server on loopback that sends and receives files, for testing transfers without a device |
| `plugins/everything` | Searching with Everything (its IPC), answering Find Files through `SearchFiles` |
| `plugins/gitbash` | Git Bash |
| `plugins/python` | Python: finding every version, in Windows and in WSL |
| `plugins/webconsoles` | Web Consoles: saved web pages in WebView2 panes, and which untrusted certificates are accepted (local network, or a page's opt-in) |
| `plugins/scanner` | The Network Scanner: reading ranges and ports, the scan, its window, and adding hosts |
| `plugins/netmap` | The Network Map: the map and what is reported onto it, SNMP, UniFi and Omada controllers, its window and dialogs |
| `plugins/rcon` | RCON: Source/Minecraft/Factorio/CS2/Ark game server RCON protocol, sessions, and server manager |
| `plugins/vault` | Password managers: reading and saving across Credential Manager, 1Password, Bitwarden, KeePassXC, Dashlane and Keeper |
| `plugins/serial` | Serial ports: finding them, configurations, sessions and their window |
| `plugins/ssh` | SSH hosts, keys and `known_hosts`, tunnels, SFTP, the files sidebar, and PR diff selective upload (`PrSync`) |
| `plugins/telnet` | Telnet protocol, sessions and hosts |
| `plugins/ftp` | The FTP client (TLS through SChannel) and its window |
| `plugins/tftp` | The TFTP server and its window |
| `plugins/assistant` | AI Assistant: secrets masked, Claude's, Gemini's and local models' requests and streamed answers, HTTP(S), and the panel |
| `plugins/vnc` | VNC: the RFB protocol (sign-in, screen updates including ZRLE, keys), zlib decompression, hosts and addresses, and the session's window |
| `plugins/rdp` | Remote Desktop: hosts and addresses, and the Remote Desktop control hosted in a window of its own, shown in the pane |
| `plugins/transfer` | XMODEM, YMODEM and ZMODEM, running a transfer over a line, and the commands the Serial and Telnet plugins share |
| `tools/powertoys-run` | The PowerToys Run plugin (C#, .NET 10): reading `launchers.json`, searching it, and starting Termi-nous with `--profile` or `--workspace`; `install.py` builds and installs it |
| `src/Help.h`, `src/HelpWindow.cpp`, `HELP.MD` | The Help button on errors, the window it opens, and Termi-nous' own help file (each plugin's is `plugins/<id>/HELP.MD`) |
| `tools/wiki.py` | Writes the GitHub wiki from `docs` and the help files, which are what to edit. `.github/workflows/wiki.yml` runs it, and updates the wiki, when they change on `main`; for a pull request it only checks the links, which has to pass before merging into `main` |
| `.github/workflows/build.yml` | The build on GitHub: builds, tests and packages every push to `main`, pull request and version tag |
| `src/plugin.rc.in` | The version information of each plugin's DLL |
| `tests/core_tests.cpp` | Unit tests |
| `tests/visual_tests.cpp` | What a pane shows, checked without a window |
| `tests/markdown_spec.cpp` | The Markdown reader against the CommonMark specification's examples (run by hand) |
| `tests/ftp_client_test.py`, `tests/ftp_client_test.cpp` | The FTP client against a local pyftpdlib server (run by hand) |
| `tests/live_*.py` | [Live tests](#live-tests), in the running program |
| `tests/robustness_tests.cpp`, `tests/fuzz_targets.h` | Every input parser given edge cases and seeded mutations, with heap checks (and libFuzzer's entry, `tests/fuzz_main.cpp`) |
| `tests/plugin_contract_tests.cpp`, `tests/probe_plugin.cpp` | The plugin API on both sides: null pointers, guarded buffers, leaks, sessions closed under load, and a self-test with deliberate faults |

### Live tests

These start the built program and work it, and look at what it does. `ctest` and GitHub don't run them. Run one from the repository's folder, in a terminal outside Termi-nous:

```bat
python tests\live_folding_test.py
```

- No Termi-nous may be running.
- `settings.json` and `workspace.json` are put back afterwards, so let a test finish.
- Most post their keys to the window, so you can go on using the PC. A few use the real mouse and keyboard.
- The comment at the top of each file says what it checks and what it needs. Shared code is in `tests/live_harness.py` and `tests/live_dialogs.py`.

| Area | Tests (`tests/live_<name>_test.py`) |
|---|---|
| Panel, tabs and windows | `bar_scroll`, `current_marker`, `cursor_focus`, `detach`, `drag_reorder`, `embedded_focus`, `focus_banner`, `lists_click`, `loading`, `notification`, `palette_hover`, `workspaces`, `window_leaks` |
| Text and shells | `blocks`, `compare`, `findall`, `fold_select`, `folding`, `images`, `images_more`, `programs_drops`, `ps_prompt`, `redact`, `reflow`, `selections`, `visual`, `wsl` (needs Ubuntu in WSL) |
| Settings, looks and Windows | `accessibility`, `autostart`, `connection_book`, `icon_pack`, `powertoys_run`, `settings_keys`, `shell`, `theme`, `themes`, `timezones` |
| Errors, logs and help | `audit_recording`, `errors`, `help`, `help_scaling` |
| Updates | `update`, `update_check_fail`, `update_failures`, `update_install` (these last three change the installed copy or the firewall: read them first) |
| Passwords | `askpass_saved`, `keepass`, `keeper`, `manager_passwords`, `password_chooser`, `saved_passwords`, `secret_vault`, `vault` |
| SSH | `jump`, `ssh_config`, `ssh_flood`, `ssh_keys`, `ssh_manager_password`, `ssh_options`, `ssh_password`, `ssh_sidebar_tunnel` |
| Other plugins | `cloud`, `containers`, `editors`, `everything`, `everything_fallback`, `everything_upload`, `ftp`, `ftp_unread_site`, `gitbash_shortcut_row`, `host_clock`, `netmap`, `plugins_reload`, `podman`, `python`, `rcon`, `rdp_saved_password`, `scanner`, `transfers`, `web_consoles` |
| AI | `agent_access`, `agents_broken`, `custom_agents`, `foundry`, `local_models`, `ollama`, `omniroute`, and those starting with `assistant_` and `inspector_` |

Setting `TN_DEBUG_LOG` to a file name makes Termi-nous write to it what it does with windows shown in panes.

The tests cover the emulator, settings, sections, shortcuts, the workspace, and the plugins' workings: SSH hosts and tunnels, SFTP, telnet, serial configurations and TFTP. Each plugin's workings are also built as a static library for them. On Windows they also run real shells, telnet connections and a TFTP server on the local machine. A test-only CMake build is meant to work on other systems:

```sh
cmake -B build -DTERMINOUS_TESTS_ONLY=ON
cmake --build build
ctest --test-dir build
```
