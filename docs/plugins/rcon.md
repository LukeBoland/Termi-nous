# RCON

The RCON plugin connects to game servers' remote consoles over Source RCON, the protocol Minecraft (Java Edition), Counter-Strike 2, Team Fortress 2 and other Source games, Factorio, Ark, Palworld and many others use. Each console opens in a Termi-nous terminal pane, with its own client (no other program is needed): type a command, press Enter, and the server's answer appears, with Minecraft's colour codes shown as colours.

New to it? Its [help](../../plugins/rcon/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is `rcon.dll` in the `plugins` folder next to `Termi-nous.exe`, and adds the *RCON* tab to the tab bar, a command to the command palette, and an *RCON* page to the Settings dialog. Its plugin id is `rcon`.

## Requirements

- **A game server with RCON turned on**, and its RCON port and password. For example, Minecraft's `server.properties` needs `enable-rcon=true`, `rcon.port` and `rcon.password`.
- **A TCP connection to that port** from this PC. The plugin uses Windows' own sockets (Winsock).
- Optionally, **a saved password** in the Secret Vault, Windows Credential Manager or a password manager (see [Passwords](#passwords)).

## Using it

### Connecting

Open the *RCON* tab. Its menu lists:

- **Each saved server**, by name. Click one to open its console in a new tab. Servers marked as production show a **PROD** pill.
- **RCON Connection**, to connect once to a server that isn't saved. The menu then offers *Another game server...*, which asks for the address in the *RCON Connection* box.
- **Add an RCON server...**, which opens *RCON Game Servers* with the editor for a new server already open.
- **RCON Servers...**, the list of saved servers.

Open RCON sessions are listed in the menu too.

When you connect, the plugin first gets the password:

- If the server names a saved password (*Password from*), it is read from there. A password manager may ask for its master password first.
- Otherwise the *RCON Password* box asks for it: *RCON password for <name> (<host>:<port>):*. What you type is hidden. *Connect* goes on (an empty password is sent as it is); *Cancel* stops, and the tab says *Connection cancelled.*

Then the pane shows *Connecting to RCON host:port...*, connects, and signs in. When the server accepts the password, it says *Authenticated to <name>. Type commands or 'quit' to close.* and shows the prompt, `rcon(<name>)>` in green.

A server opened with *RCON Connection* is named after its address (`host:port`), has colour codes turned on, always asks for the password, and is never marked as production or given a timezone.

### Typing commands

The plugin edits the line itself, so the keys work the same whatever the server is:

| Key | What it does |
|---|---|
| Letters, digits, symbols | Added to the line |
| `Enter` | Sends the line as one command. An empty line just shows the prompt again |
| `Backspace` | Deletes the last character |
| `Up` / `Down` | Goes back and forward through the commands sent in this session (up to 200; a command repeated straight after itself is kept once) |
| `Ctrl+C` | Clears the line, without sending it |
| `Ctrl+D` | Closes the session |
| `exit` or `quit`, then `Enter` | Closes the session (lower case, as typed). These are not sent to the server |

Anything typed before the server has accepted the password is ignored. `Left`, `Right`, `Tab` and other control keys do nothing. Pasting several lines sends each line as a command.

Commands are those of the game: `list`, `say Hello`, `whitelist add <name>` on Minecraft; `status` or `changelevel` on Source; `/players` on Factorio, and so on. The plugin doesn't change them.

### Answers and colours

Each answer from the server is printed as it arrives, followed by the prompt again. When a server splits a long answer into several packets, each part is printed as it comes, with the prompt after each.

With *Translate game colour codes (§)* ticked (the default), Minecraft-style `§` codes become terminal colours:

| Code | Shown as |
|---|---|
| `§0` to `§f` | The 16 Minecraft colours (black, dark blue, dark green, dark aqua, dark red, dark purple, gold, grey, dark grey, blue, green, aqua, red, light purple, yellow, white) |
| `§x§R§R§G§G§B§B` | A 24-bit colour, from six hex digits |
| `§l`, `§m`, `§n`, `§o` | Bold, strikethrough, underline, italic |
| `§r` | Back to normal |
| `§k` | Removed (obfuscated text is shown plainly) |

The codes are read in either case. A code the plugin doesn't know is left as it is, and the colours are reset at the end of an answer that used them. Untick the box (`"colorCodes": false`) to see the codes as the server sends them.

### When the session ends

If the server closes the connection, or you close it, the pane says *Disconnected.* and the session ends. A wrong password ends it with *RCON authentication failed (wrong password).* Sessions that end with an error report exit code 1.

### Production and timezone

A server marked as production shows the red **⚠ PRODUCTION** banner and border on its pane, and a **PROD** pill in the menu. A server given a timezone shows the server's local time at the top right of the pane. See [Production warnings and remote timezones](../remote.md#production-warnings-and-remote-timezones).

### Passwords

The RCON password is never written to `settings.json`. A saved server can name where to read it from, under *Password from* (`passwordFrom`):

- `vault:<name>`: an entry in the Termi-nous Secret Vault;
- `cred:<name>`: a generic Windows Credential Manager entry, as `cmdkey /generic` saves them;
- a password manager's entry, as the *...* button gives it: `op:`, `bw:`, `dashlane:`, `keeper:` or `keepass:` (KeePass needs the database's path, `|`, and the entry's path).

Leave it empty to be asked each time. See [Secret Vault](../passwords-and-logs.md#secret-vault) and [Password Managers](vault.md#passwords-for-saved-hosts).

## Windows and dialogs

### RCON Game Servers

The list of saved servers, opened by *RCON Servers...* in the tab's menu or the command palette, or *Manage RCON Servers...* on the plugin's Settings page.

| Part | What it does |
|---|---|
| *Saved RCON servers* | The servers, with columns *Name*, *Server* (`host:port`, IPv6 in brackets), *Game* and *Env* (**PROD** for a production server). Double-click a row to edit it; `Delete` removes it |
| *Add...* | Opens *Add RCON Server* |
| *Edit...* | Opens *Edit RCON Server* for the selected server |
| *Remove* | Removes the selected server, without asking |
| *OK* | Saves the list to `settings.json` and updates the tab's menu |
| *Cancel* | Forgets every change made in the window |

### Add RCON Server / Edit RCON Server

| Field | What it does |
|---|---|
| *Name* | Shown in the menu, on the pane and in the prompt. Must be unique, at most 100 characters, with no control characters. Left empty, the host is used |
| *Game* | *Minecraft / Palworld (port 25575)*, *Source / CS2 / Ark (port 27015)*, *Factorio (port 27015)* or *Other Source RCON server*. It sets the usual port: changing it changes *Port* if *Port* is empty or still `25575` or `27015`. All of them use the same protocol |
| *Host* | The server's host name or IP address, with letters, digits, `.`, `-` and `_` (not starting with `-`, at most 255 characters). An IPv6 address goes in brackets, such as `[2001:db8::5]` |
| *Port* | 1 to 65535 (digits only) |
| *Translate game colour codes (§)* | `colorCodes`; ticked by default |
| *Password from* | Where the password is read from (see [Passwords](#passwords)). The list offers the Secret Vault's entries and Credential Manager's generic entries; *...* opens the box for choosing a saved password, password managers' entries included. Leave empty to be asked when connecting |
| *Timezone* | The server's timezone, typed or picked from the list (IANA names such as `Europe/Berlin`, Windows timezone names, or a UTC offset such as `UTC-05:30`). Leave empty for none |
| *Production server (show warning banner)* | `production` |
| *OK* / *Cancel* | *OK* checks the server and, if something is wrong, says what in a message box and keeps the editor open |

The editor reminds you: *Source RCON sends commands over TCP. Use an SSH tunnel or VPN when reaching public servers.*

### RCON Connection

Asked for by *RCON Connection* > *Another game server...*.

| Field | What it does |
|---|---|
| *Server (host or IP, optional :port, default 25575)* | Such as `mc.example.com`, `192.168.1.20:27015`. Without a port, `25575` is used |
| *Connect* / *Cancel* | *Connect* goes on to the password |

### RCON Password

| Field | What it does |
|---|---|
| *RCON password for <name> (<host>:<port>)* | The password, hidden as you type, up to 256 characters |
| *Connect* / *Cancel* | *Connect* uses it; *Cancel* stops |

## Commands and shortcuts

| Command (palette) | Action id | Default shortcut | What it does |
|---|---|---|---|
| *RCON Servers...* | `rcon.servers` | none | Opens the *RCON Game Servers* list |

Give it a shortcut in **Settings > Shortcuts**, or in `keybindings` in `settings.json`, such as `"keybindings": { "rcon.servers": "ctrl+alt+g" }`.

Inside an RCON pane, see [Typing commands](#typing-commands) for the keys.

## Settings

### `rconServers`

A list of saved servers in `%APPDATA%\Termi-nous\settings.json`. Termi-nous keeps them in the host lookup list (see [Where the servers are kept](#where-the-servers-are-kept)), with the same fields. Each one is an object:

| Field | Type | Default | Meaning |
|---|---|---|---|
| `name` | string | the `host` | The server's name. Must be unique, at most 100 characters, no control characters |
| `host` | string | (required) | Host name or IP address; IPv6 in brackets |
| `port` | number | `25575`, or `27015` when `game` is `source`, `cs2`, `factorio` or `ark` | The RCON port, 1 to 65535 |
| `game` | string | `"minecraft"` | `minecraft`, `source`, `factorio` or `other` (read in any case). Sets the default port and is shown in the lists; it doesn't change how the plugin talks to the server |
| `passwordFrom` | string | none | Where the password is read from: `vault:<name>`, `cred:<name>`, or a password manager's entry. Empty: asked for when connecting |
| `colorCodes` | boolean | `true` | Turn `§` colour codes into colours |
| `production` | boolean | `false` | Show the production warning on its pane and a **PROD** pill in the menu |
| `timezone` | string | none | The server's timezone: an IANA name, a Windows timezone name, or a UTC offset (`UTC+9`, `UTC-05:30`) |

Termi-nous writes only the fields that differ from their defaults (`name`, `host` and `port` are always written).

When the list is read (at start, and when `settings.json` is read again), a server that is wrong is skipped: one with no name or host, a bad host, port, `passwordFrom` or timezone, or a name already used. The first problem is shown in a banner for six seconds, such as *RCON server SMP was skipped: The port must be between 1 and 65535.* An entry that isn't an object is skipped without a word, and so is the whole key if it isn't a list.

### Example

```json
"rconServers": [
  { "name": "Survival SMP", "host": "mc.example.com", "port": 25575, "passwordFrom": "vault:mc_rcon",
    "production": true, "timezone": "Australia/Sydney" },
  { "name": "CS2 practice", "host": "192.168.1.40", "port": 27015, "game": "source", "passwordFrom": "cred:cs2-rcon" },
  { "name": "Factorio", "host": "[fd00::12]", "port": 27015, "game": "factorio", "colorCodes": false }
]
```

Use *Reload settings.json* in the command palette after editing the file by hand.

The servers can also be shared with a team through a connection book, a file that *Export Connection Book to File...* in the command palette writes. `passwordFrom` is only a name, so it is shared too; the password itself never is.

### Where the servers are kept

Each computer is kept once in `settings.json`, in the [host lookup list](../../plugins/scanner/HELP.MD#the-host-lookup-list) (`hostLookup`), which all plugins with hosts share. What this plugin has for a computer is under `"rcon"` in the computer's `plugins`, with the fields above except `host`:

```json
"hostLookup": [
  { "name": "Survival SMP", "host": "mc.example.com", "production": true, "timezone": "Australia/Sydney",
    "plugins": { "rcon": { "port": 25575, "passwordFrom": "vault:mc_rcon" } } }
]
```

- The address, *Production* mark and timezone are the computer's, so changing them here changes them for every plugin that has it. An entry has a `name`, `production` or `timezone` of its own only where it differs. A computer with two servers here has a list of entries under `"rcon"`.
- Removing a server here leaves the computer in the other plugins.
- *All Hosts...* in the command palette shows every computer, and can hide one from this plugin (`"hiddenFrom": ["rcon"]`). What the plugin has for it is kept.
- Up to version 0.1.23 the servers were kept in a list of their own, `rconServers`. That list is still read, so you can write it by hand: Termi-nous moves it to `hostLookup` when it next starts, or when hosts are next saved. When it moves hosts at the start, it first keeps a copy of the settings next to `settings.json`, as `settings.before-one-host-list-` with the date and time.

### The Settings page

**Settings** (`Ctrl+Alt+Space`) has an *RCON* tab on the left while the plugin is loaded. It shows:

| Row | Value |
|---|---|
| *Saved RCON servers* | How many servers are saved |
| *Server: <name>*, one for each server | `host:port  (game)`, then `[PROD]` and `(timezone)` where they apply |

Its buttons are *Manage RCON Servers...*, which opens the *RCON Game Servers* list, and *Add RCON Server...*, which opens it with the editor for a new server.

## Files and programs

| Path | What it is |
|---|---|
| `%APPDATA%\Termi-nous\settings.json` | The saved servers, in `hostLookup` (and `rconServers` if it is there), written by the *RCON Game Servers* list |

The plugin writes no other file and starts no program. It reads the Secret Vault and Windows Credential Manager (to list entries in *Password from*, and to read the one named when connecting) through Termi-nous, and asks a password manager plugin for its entries the same way.

## Security

- **RCON is not encrypted.** The password and every command and answer cross the network as plain text. Use it on your own network, or reach a public server through an SSH tunnel or a VPN (the editor says so too).
- **No passwords in `settings.json`.** `passwordFrom` holds only the name of the saved password. A typed or saved password is wiped from memory as soon as the sign-in packet has been sent, and the password box clears its text when it closes.
- **Addresses are checked.** Host names may hold only letters, digits, `.`, `-` and `_` (IPv6 in brackets), may not start with `-`, and ports must be 1 to 65535, both in the editor and when `settings.json` is read. Timezones and `passwordFrom` are checked too.
- **Limits on what a server can send.** A packet longer than 1 MiB, or shorter than the protocol allows, ends the session with a message, so a broken or hostile server can't make Termi-nous use unbounded memory. A command longer than 1 MiB is cut there.
- **The production banner** marks servers that are live.

## Unloading

Untick *RCON* under **Settings > Plugins** to unload it at once. If RCON sessions are open, Termi-nous asks first (*RCON has N sessions open, which will close. Unload it?*); the tabs holding them close. Each connection is closed, its thread waited for, and any password still held is wiped. The tab, its menu, the command and the Settings page go. Termi-nous remembers that the plugin is off (`disabledPlugins` in `settings.json`).

Your saved servers stay in `settings.json` and come back when you tick it again.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| Message | Where | What it means and what to do |
|---|---|---|
| *Could not resolve host "...". ...* | Pane | The host name wasn't found. Check its spelling and DNS |
| *Could not connect to host:port: ...* | Pane | Windows' reason follows. Nothing answered on that port: the server is down, RCON is off, the port is wrong, or a firewall is in the way. It gives up after 10 seconds for each address the host name has |
| *RCON authentication failed (wrong password).* | Pane | The server refused the password. Check it, and the entry *Password from* names |
| *Failed to send RCON authentication: ...* | Pane | The connection broke while signing in |
| *Failed to send command (connection closed).* | Pane | The connection broke; the command wasn't sent |
| *The server didn't answer the sign-in within 15 seconds.* | Pane | The port takes connections but isn't speaking RCON, or the server is stuck. Check that the port is the RCON port |
| *Invalid RCON packet length (N).* | Pane | The server sent something that isn't Source RCON. Check that the port is the RCON port, not the game's port |
| *RCON receive buffer exceeded limit.* | Pane | The server sent more than 2 MiB without finishing a packet |
| *Winsock initialization failed.* | Pane | Windows' networking couldn't start |
| *Disconnected.* | Pane | The connection ended |
| *Closing RCON session.* | Pane | You typed `exit`, `quit` or pressed `Ctrl+D` |
| *Connection cancelled.* | Opening a tab | *Cancel* was pressed in the password box |
| *Could not read the saved RCON password.*, or the reason the saved password couldn't be read | Opening a tab | The entry *Password from* names is missing, or the password manager couldn't give it. Fix the entry or clear *Password from* |
| *Choose a game server address (host:port) to connect to.* | Opening a tab | The *RCON Connection* address was wrong (or a restored tab's address no longer passes the checks) |
| *That RCON server is no longer saved.* | Opening a tab | The server was renamed or removed since the tab was saved |
| *The RCON servers couldn't be saved: ...* | Banner | `settings.json` couldn't be written. Nothing was changed |
| *RCON server ... was skipped: ...* | Banner at start or after *Reload settings.json* | A hand-edited entry is wrong and was left out. Only the first problem is shown; fix it and reload |
| *Enter a name.*, *The name is too long or has characters that can't be used.*, *There is already an RCON server called "...".* | Editor | Change the name |
| *Enter the server's host name or IP address.*, *The host must be a host name or IP address (IPv6 in brackets), without spaces.* | Editor | Fix the host |
| *The port must be between 1 and 65535.* | Editor | Fix the port |
| *The saved password must be vault:<name> (a Secret Vault entry), cred:<name> (a Windows Credential Manager entry), or a password manager's entry as Choose... gives it (op:, bw:, dashlane:, keeper: or keepass:).* | Editor | Fix *Password from*, or use *...* to choose it |
| *The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.* | Editor | Pick one from the list |
| *Enter a game server host or IP address, optionally followed by :port (default 25575).* | *RCON Connection* | The address is wrong |
| Typing does nothing | Pane | The server hasn't accepted the password yet; wait for *Authenticated to ...* |

## Limitations

- **Time limits.** Connecting gives up after 10 seconds for each of the host's addresses, and a server that doesn't answer the sign-in within 15 seconds is disconnected. Once signed in there is no limit: a command's answer may take as long as it takes.
- **Multi-packet answers are not joined.** Each packet is printed as it arrives, with a prompt after it, so a long answer split by the server shows the prompt between its parts.
- **Simple line editing.** Only `Backspace`, `Up`, `Down`, `Ctrl+C` and `Ctrl+D` edit the line; there is no cursor movement or completion. Command history lasts only as long as the session.
- **The *Game* list.** It offers four games. A `game` written by hand as something else (such as `cs2` or `ark`, which give port `27015`) is added to the list as *cs2 (from settings.json)* and kept when the server is saved.
- **Ad-hoc connections** (*RCON Connection*) always ask for the password and can't be marked as production.
- `Delete` and *Remove* in the list don't ask; *Cancel* undoes them.

`tests/live_rcon_test.py` runs Termi-nous against stand-in servers: an IPv6 *RCON Connection*, a command typed with other keys pressed in it, a server that never answers the sign-in, and a hand-written `game` kept by the editor. Not yet tested: the client against a real game server (Minecraft, Source, Factorio, Ark, Palworld), saved passwords read at connect, and long or multi-packet answers, which have only the unit tests and fuzzing below behind them.

## For developers

### Source files

| File | Job |
|---|---|
| [RconPlugin.cpp](../../plugins/rcon/RconPlugin.cpp) | The plugin table (`TnGetPlugin`): the section, its profiles (`server:<name>` for each saved server and `connect` for *RCON Connection*), the section menu, variants, `OpenSession` (reading the saved password or asking for it), the command, the Settings tab (`GetSettingsTab`, `RunSettingsAction`), saving the settings, and `Unload` |
| [RconCore.h](../../plugins/rcon/RconCore.h), [RconCore.cpp](../../plugins/rcon/RconCore.cpp) | No Windows code: the packet encoder (`EncodePacket`) and streaming decoder (`PacketDecoder`, 1 MiB per packet), `TranslateGameColors` (`§` codes to ANSI), `DefaultPortForGame`, `ValidateRconServer`, and `LoadRconServers` / `RconServerToJson`. Built into the static library `tn_rcon`, which the tests link |
| [RconClient.h](../../plugins/rcon/RconClient.h), [RconClient.cpp](../../plugins/rcon/RconClient.cpp) | `RconClient`: one Winsock connection on its own thread. Resolves and connects, sends the auth packet (id 1, type 3) and wipes the password, waits for the auth reply (type 2 with id 1; id -1 means refused, and any other packet before it is skipped), then sends each line as an exec packet (type 2) with increasing ids and writes answers to the pane. Also the line editing and history |
| [RconDialog.h](../../plugins/rcon/RconDialog.h), [RconDialog.cpp](../../plugins/rcon/RconDialog.cpp) | The *RCON Game Servers* list, the server editor, the *RCON Connection* box and the *RCON Password* box, built at run time with `TemplateBuilder` |

The plugin is built by CMake as `plugin_rcon` (`rcon.dll`), from `RconPlugin.cpp`, `RconClient.cpp` and `RconDialog.cpp` linked with `tn_rcon` and `ws2_32` (see [../../CMakeLists.txt](../../CMakeLists.txt)). It is in `Termi-nous.sln` too, as [rcon.vcxproj](../../plugins/rcon/rcon.vcxproj). It uses plugin API 7 (`ReadSavedPassword`, `ChooseSavedPassword`), API 8 (production and timezone) and API 9 (the Settings tab).

A session's `Close` sets `stopping_`, shuts the socket and joins the thread, so no output arrives after it; `Unload` does the same for every session still open.

### Tests

- **Unit tests:** `TestRcon` in [../../tests/core_tests.cpp](../../tests/core_tests.cpp): packets encoded and decoded one byte at a time and several in a row, lengths too short or over 1 MiB refused, `§` colours, bold and 24-bit hex codes, default ports, validation (bad port, host and timezone), and a server saved and loaded unchanged.
- **Fuzz target:** `rcon` in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h): the packet decoder (fed in two pieces), `TranslateGameColors` and `LoadRconServers` on any input. Run by `robustness_tests`, or with libFuzzer through [../../tests/run_fuzz.py](../../tests/run_fuzz.py).
- **Plugin contract:** [../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp) loads and unloads every plugin DLL, this one included, against a stand-in host with bad and long inputs.
- **Live tests** (the running program, see `live_harness.py`):
  - [../../tests/live_rcon_test.py](../../tests/live_rcon_test.py), against stand-in servers: see the end of [Limitations](#limitations).
  - [../../tests/live_errors_test.py](../../tests/live_errors_test.py) (`sessions`): a session to a port where nothing listens, written to the error log with the reason.
  - [../../tests/live_scanner_test.py](../../tests/live_scanner_test.py) (`every_plugin`): a computer of the host lookup list shown in *RCON Game Servers* and removed there, while the other plugins keep it.

## License

Copyright © 2026 Luke Boland. The RCON plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/rcon/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [Web Consoles](webconsoles.md): the web panels of game servers
- [SSH](ssh.md): the machine the server runs on
- [Network Scanner](scanner.md): finds computers on the network and adds them here
- [Password Managers](vault.md): signs in with a password from your password manager
- [Production warnings and remote timezones](../remote.md#production-warnings-and-remote-timezones): what the *Production* mark and a timezone do
- [The host lookup list](../../plugins/scanner/HELP.MD#the-host-lookup-list): computers that several plugins share
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
