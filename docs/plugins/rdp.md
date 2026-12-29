# Remote Desktop

The Remote Desktop plugin adds an *RDP* tab to Termi-nous. Each Remote Desktop session opens in a pane, like a terminal, and shows the remote desktop there. It uses Windows' own Remote Desktop control (`mstscax.dll`, what Remote Desktop Connection itself is built on), so sessions behave as they do in Remote Desktop Connection: Windows asks for the password and can save it, and the certificate warning is Windows' own.

New to it? Its [help](../../plugins/rdp/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is the file `rdp.dll` in the `plugins` folder next to `Termi-nous.exe`. It keeps saved hosts in `settings.json` (see [Where the hosts are kept](#where-the-hosts-are-kept)), edited in the *Remote Desktop Hosts* window, and adds a *Remote Desktop* page to the Settings dialog.

## Requirements

- **Termi-nous on 64-bit Windows**, with `rdp.dll` in its `plugins` folder and ticked in **Settings > Plugins**.
- **Windows' Remote Desktop control** (`mstscax.dll`), which comes with Windows, in a version that has the `MsRdpClient9` interface. Every edition of Windows, Home included, can connect to other computers this way.
- **A computer that accepts Remote Desktop:** Windows Pro, Enterprise or Server with Remote Desktop turned on, or another RDP server such as xrdp on Linux. TCP port 3389 by default.
- **Optional:** the Password Managers plugin (`vault.dll`), to sign in with a 1Password, Bitwarden, Dashlane, Keeper or KeePassXC entry.

## Using it

### Opening a session

Open the *RDP* tab's menu by clicking the tab, or with its `Ctrl+Alt+F` key (`Ctrl+Alt+F1` to `F12`, by the tab's place on the bar). It lists:

- **Each saved host**, by name, with a 🖥 icon. Choosing one connects to it at once.
- **Remote Desktop Connection**, with these under it:
  - **Connect to \<address\>**, for each computer Remote Desktop Connection has connected to lately (up to 10, from its own recent list).
  - **Another computer...**, which asks for an address in the *Remote Desktop Connection* box.

  These sessions use Windows' sign-in first (NLA), with no user name, no saved password and no administrative session.
- **Add a host...**, which opens the *Remote Desktop Hosts* window and starts adding a host.
- **Remote Desktop on this PC...** (marked *Windows*), which opens Windows' *Remote Desktop* settings (`ms-settings:remotedesktop`), where you choose whether this PC can be connected to.

Hosts marked as production show a **PROD** pill in the menu.

### Addresses

| You type | Meaning |
|---|---|
| `name` or `10.0.0.5` | Port 3389 |
| `name:3390` | Port 3390 |
| `[fe80::1]` or `[fe80::1%4]:3390` | An IPv6 address, which must be in brackets |

Spaces around the address are ignored. A computer name may hold letters, digits, `.`, `-` and `_`, can't start with `-`, and is at most 255 characters. An IPv6 address in brackets may hold hex digits, `:`, `.` and `%`. An IPv6 address without brackets is refused, as is anything with spaces, quotes or slashes, so nothing typed can be taken for a Remote Desktop switch. Termi-nous leaves `:3389` off when it writes an address.

### In the pane

When a session opens, the pane prints a grey line saying what happens next:

- `Remote Desktop to build01. Windows asks for the password if it hasn't saved it.` (sign-in through Windows first),
- `Remote Desktop to build01. The computer asks you to sign in.` (without it), or
- `Remote Desktop to build01, signing in with the password from vault:build.` (with *Password from*),

with `(administrative session)` after the address where it applies, and then `Closing this tab disconnects, leaving the remote session as it is.` Progress lines follow: `Connecting to build01...`, `Connected.`, `Signed in.`. Then the remote desktop covers the pane.

- **Size:** the remote desktop starts at the pane's size, and follows it when the pane or the window changes size, once the size has stopped changing. This needs a computer that allows dynamic resolution (Windows and xrdp do). Otherwise it stays at the size it started with. Sizes are kept between 200 and 8192 pixels each way.
- **The keyboard** goes to the remote computer while its pane is active, as in Remote Desktop Connection.
- **The clipboard** is shared both ways.
- **The certificate warning,** for a computer whose certificate can't be checked, comes up over the pane, as in Remote Desktop Connection. Answer it to go on, or close the tab.
- **Full screen:** the control never goes full screen by itself. To make it bigger, pop it out and maximize it.

### Signing in

- **Sign in through Windows first (NLA)**, the usual for Windows computers and what *Remote Desktop Connection* uses: Windows asks for the password before connecting, and can save it if you let it (in Windows Credential Manager, as Remote Desktop Connection saves it). The password is never seen by Termi-nous.
- **Without it**, for computers that show their own sign-in screen, such as Linux with xrdp: you sign in on the remote screen, in the pane.
- **A host's user name** is filled in for you, in Windows' box or on the remote sign-in screen. Write it as `DOMAIN\user` or `user@domain` where needed.
- **Password from:** a host can name a saved password to sign in with, so that Windows needn't ask. Termi-nous reads it as the session starts (a locked KeePass database or Bitwarden asks for its master password then), hands it to Remote Desktop and wipes its own copy. If the entry can't be read, the pane says why, followed by `So the password is asked for instead.`, and Windows asks (or the remote screen does) as usual.

### Production warnings and timezones

A host can be marked as a production system, which shows Termi-nous's red **⚠ PRODUCTION** banner and border on its session. A host can also have a timezone, which shows the remote computer's local time at the top right of its pane, over the remote desktop. See [Production warnings and remote timezones](../remote.md#production-warnings-and-remote-timezones).

### Popping out

*Pop Out or Put Back the Window in This Pane* in the command palette makes the session a window of its own, titled `Remote Desktop - <host name>`, which can be resized, maximized or moved to another monitor; the remote desktop follows its size. The same command puts it back. Closing the popped-out window disconnects, as closing the tab does.

### Ending a session

- **Closing the tab or pane disconnects**, as closing Remote Desktop Connection does. The remote session goes on, signed in, to be connected to again.
- **When the session ends on the remote computer** (you sign out, or someone disconnects it there) or the connection fails, the pane says why:
  - `Disconnected: the session was ended on the remote computer (signed out or disconnected there).`
  - `Disconnected: the remote computer ended the connection.`
  - `Disconnected.` (disconnected from this side)
  - Otherwise `Disconnected: ` followed by Remote Desktop's own description of the reason.

  An ordinary end gives the session exit code 0; any other gives Remote Desktop's reason code.

## Windows and dialogs

### Remote Desktop Hosts

Opened by *Remote Desktop Hosts...* in the command palette, *Add a host...* in the RDP tab's menu, the buttons on the Remote Desktop page of Settings, or *Settings...* for Remote Desktop in **Settings > Plugins**.

- **Saved Remote Desktop hosts:** a list with the columns *Name*, *Computer* (the address, with `(admin)` for the administrative session) and *User*.
- **Add...** opens *Add Remote Desktop Host*.
- **Edit...** (or double-click a row) opens *Edit Remote Desktop Host* for the selected host.
- **Remove** (or the `Delete` key) removes the selected host.
- **OK** saves the list to `settings.json`, and the RDP menu shows the change at once. **Cancel** throws away every change made in the window.

### Add Remote Desktop Host / Edit Remote Desktop Host

| Field | What it does |
|---|---|
| *Name* | The name in the RDP menu and on the session's tab. Left empty, the computer is used. At most 100 characters, no control characters, and not the same as another host's |
| *Computer* | The host name or IP address, IPv6 in brackets, without spaces. Just the computer: the port goes in *Port* |
| *Port* | 1 to 65535, numbers only. The box shows 3389 for a new host |
| *User name* | Filled in for you when signing in, such as `EXAMPLE\builder` or `me@example.com`. At most 256 characters, with no quotes or control characters. Empty: Windows or the computer asks |
| *Password from* | A saved password to sign in with: `vault:<name>` (Secret Vault), `cred:<name>` (a generic Windows Credential Manager entry, as `cmdkey /generic` saves them), or a password manager's entry: `op:<id>` (1Password), `bw:<id>` (Bitwarden), `dashlane:<id>`, `keeper:<uid>` or `keepass:<database>\|<entry path>`, the database being one added to the Password Managers plugin. The drop-down lists the Secret Vault and Credential Manager entries there are. Empty: Remote Desktop asks |
| *...* | Opens *Choose a Saved Password*: the Secret Vault's and Credential Manager's entries at once, and *Look in password managers* adds the Password Managers plugin's (asking to unlock a locked KeePass database or Bitwarden first) |
| *Administrative session (/admin)* | Connects to the server's administrative session, as `mstsc /admin` does |
| *Sign in through Windows first (NLA)* | Ticked by default. *Untick for computers that show their own sign-in screen, such as Linux with xrdp.* |
| *Timezone* | The remote computer's timezone, for the clock on its pane: an IANA name (such as `America/New_York` or `UTC`), a Windows timezone name, or a UTC offset (such as `UTC+9`). The list offers over 200. Empty: no clock |
| *Production system (show warning banner)* | Marks the host as production |

*OK* checks the fields and shows a warning box if something is wrong (see [Troubleshooting](#troubleshooting)). The box stays open so you can fix it.

### Remote Desktop Connection

Opened by *Remote Desktop Connection > Another computer...*. One box, *Computer (name or IP address, and :port if not 3389)*, and *Connect*. An address that can't be read brings a warning, and the box stays open.

### Windows' own boxes

Windows' password box (with sign-in through Windows first) and the certificate warning come from Remote Desktop itself, not from Termi-nous.

## Commands and shortcuts

| Command or key | Where | Default shortcut | What it does |
|---|---|---|---|
| The RDP tab | Tab bar | `Ctrl+Alt+F1` to `F12`, by its place on the bar | Opens the tab's menu |
| *Remote Desktop Hosts...* | Command palette (`rdp.hosts`) | None | Opens the *Remote Desktop Hosts* window |
| *Add a host...* | RDP tab's menu | None | Opens *Remote Desktop Hosts* and starts adding a host |
| *Remote Desktop Connection > Connect to \<address\>* | RDP tab's menu | None | Connects to a computer from Remote Desktop Connection's recent list |
| *Remote Desktop Connection > Another computer...* | RDP tab's menu | None | Asks for an address and connects |
| *Remote Desktop on this PC...* | RDP tab's menu | None | Opens Windows' Remote Desktop settings |
| *Pop Out or Put Back the Window in This Pane* | Command palette (Termi-nous's own) | None | Makes the session a window of its own, or puts it back |

You can give *Remote Desktop Hosts...* a shortcut in **Settings > Shortcuts**, or in `keybindings` in `settings.json`, as `rdp.hosts`.

## Settings

### `rdpHosts` in settings.json

An array of saved hosts. Termi-nous keeps them in the host lookup list (see [Where the hosts are kept](#where-the-hosts-are-kept)), with the same fields. Each host is an object:

| Field | Type | Default | Meaning |
|---|---|---|---|
| `name` | string | the `host` value | The name shown in the menu and on the tab. At most 100 characters, no control characters, unique among Remote Desktop hosts |
| `host` | string | (required) | Host name or IP address, IPv6 in brackets. Letters, digits, `.`, `-` and `_`, not starting with `-`, at most 255 characters |
| `port` | number | `3389` | TCP port, 1 to 65535. Left out when it is 3389 |
| `user` | string | none | The user name filled in when signing in. At most 256 characters, no `"` or control characters |
| `admin` | boolean | `false` | Connect to the administrative session (`/admin`) |
| `nla` | boolean | `true` | Sign in through Windows first (Network Level Authentication). `false` for computers with their own sign-in screen, such as xrdp |
| `passwordFrom` | string | none | A saved password to sign in with: `vault:<name>`, `cred:<name>`, `op:<id>`, `bw:<id>`, `dashlane:<id>`, `keeper:<uid>` or `keepass:<database>\|<entry path>`. Only the name is kept here, never the password |
| `production` | boolean | `false` | Show the production warning on the session |
| `timezone` | string | none | IANA name, Windows timezone name, or UTC offset, for the clock on the pane |

Fields left at their defaults aren't written. A host that fails these checks, or has the same name as one before it, is skipped when the settings are read, and a banner says so (for the first one), such as `Remote Desktop host Lab was skipped: The user name has characters that can't be used.` After editing `settings.json` by hand, use *Reload settings.json* in the command palette.

```jsonc
"rdpHosts": [
  { "name": "Build server", "host": "build01.example.com", "user": "EXAMPLE\\builder" },
  { "name": "Lab", "host": "10.0.0.20", "port": 3390, "admin": true, "passwordFrom": "vault:lab-admin" },
  { "name": "Linux desktop", "host": "192.0.2.30", "user": "me", "nla": false },
  { "name": "Payroll", "host": "pay01.example.com", "production": true, "timezone": "America/New_York" }
]
```

`rdpHosts` can also be shared through a [connection book](../remote.md#shared-connection-books). `passwordFrom` is only a name, so it is shared too; the password itself never is.

### Where the hosts are kept

Each computer is kept once in `settings.json`, in the [host lookup list](../../plugins/scanner/HELP.MD#the-host-lookup-list) (`hostLookup`), which all plugins with hosts share. What this plugin has for a computer is under `"rdp"` in the computer's `plugins`, with the fields above except `host`:

```json
"hostLookup": [
  { "name": "Lab", "host": "10.0.0.20", "timezone": "Europe/London",
    "plugins": { "rdp": { "port": 3390, "admin": true, "passwordFrom": "vault:lab-admin" } } }
]
```

- The address, *Production* mark and timezone are the computer's, so changing them here changes them for every plugin that has it. An entry has a `name`, `production` or `timezone` of its own only where it differs. A computer with two hosts here has a list of entries under `"rdp"`.
- Removing a host here leaves the computer in the other plugins.
- *All Hosts...* in the command palette shows every computer, and can hide one from this plugin (`"hiddenFrom": ["rdp"]`). What the plugin has for it is kept.
- Up to version 0.1.23 the hosts were kept in a list of their own, `rdpHosts`. That list is still read, so you can write it by hand: Termi-nous moves it to `hostLookup` when it next starts, or when hosts are next saved. When it moves hosts at the start, it first keeps a copy of the settings next to `settings.json`, as `settings.before-one-host-list-` with the date and time.

### The Remote Desktop page in Settings

Each loaded plugin has its own page on the left of the Settings dialog. The *Remote Desktop* page shows:

- *Saved Windows Remote Desktop (RDP) hosts with NLA, saved credentials, Production warnings, and per-host timezones.*
- **Saved RDP hosts:** how many there are.
- **Host: \<name\>**, one row per host: `user@address` (or just the address when there is no user name), then `(admin)`, `[PROD]` and `(<timezone>)` where they apply.
- *Hosts are stored under "rdpHosts" in settings.json.* (They are now in `hostLookup`: see [Where the hosts are kept](#where-the-hosts-are-kept).)
- **Manage RDP Hosts...** opens the *Remote Desktop Hosts* window.
- **Add RDP Host...** opens the *Remote Desktop Hosts* window and starts adding a host.

## Files and programs

| What | Where | Read or written |
|---|---|---|
| Saved hosts | `"hostLookup"` in `settings.json`, and `"rdpHosts"` if it is there | Read at start and when settings change; written by the *Remote Desktop Hosts* window |
| Remote Desktop Connection's recent computers | The registry: `HKEY_CURRENT_USER\Software\Microsoft\Terminal Server Client\Default`, values `MRU0` to `MRU9` | Read only, each time the *Remote Desktop Connection* submenu opens. Entries that aren't plain addresses are left out |
| Passwords Windows saves | Windows Credential Manager, saved by Remote Desktop itself when you let it | Not read or written by the plugin |
| *Password from* entries | The Secret Vault, Windows Credential Manager, or a password manager through the Password Managers plugin | Read only, as a session starts |
| Windows' Remote Desktop control | `mstscax.dll`, loaded through COM (`MsRdpClient9NotSafeForScripting`) | Hosted in the session's window |
| Windows' Remote Desktop settings | `ms-settings:remotedesktop` | Opened by *Remote Desktop on this PC...* |

The plugin doesn't run `mstsc.exe` and writes no `.rdp` files.

## Security

- **The password stays with Windows.** With sign-in through Windows first, Windows asks for the password and saves it if you let it; Termi-nous never sees it. Without it, you type it on the remote screen.
- **Password from** is the one case where Termi-nous handles the password: it reads the entry as the session starts, hands it to Remote Desktop and wipes its own copy at once. `settings.json` holds only the entry's name.
- **The computer's identity is checked.** The control is set to warn when the computer can't be verified (authentication level 2), so a computer with a certificate Windows doesn't trust brings Windows' certificate warning, over the pane.
- **Encryption** is Remote Desktop's own: the control is left to negotiate its security layer with the computer, as Remote Desktop Connection does.
- **Addresses and user names are checked** before anything connects: no spaces, nothing starting with `-`, IPv6 only in brackets, and no quotes or control characters in user names, so nothing can be read as a switch.
- **Closing a tab during the certificate warning** is handled safely: the control is taken out of the pane and torn down only once Remote Desktop's question has gone. If no other Remote Desktop session is open, the question is answered *No* for you. The plugin won't unload meanwhile.
- **Closing a tab disconnects but doesn't sign out.** The remote session keeps running, signed in, as with Remote Desktop Connection. Sign out on the remote computer to end it.

## Unloading

Untick *Remote Desktop* in **Settings > Plugins** to unload it. If Remote Desktop sessions are open, Termi-nous asks `Remote Desktop has N sessions open, which will close. Unload it?`. *Yes* closes them, which disconnects each (the remote sessions stay signed in), and *No* keeps the plugin loaded. If those were the only tabs, a new tab with your default profile opens first, so that Termi-nous stays open.

The plugin refuses to unload while a closed session is still waiting for one of Remote Desktop's questions (such as the certificate warning) to go: `A closed Remote Desktop session is still waiting for Remote Desktop's question to be answered.` Answer or close the question, then try again. When Termi-nous itself closes, anything left is torn down regardless.

Unloading takes away the RDP tab, its menu, its command and its Settings page. Saved hosts stay in `settings.json`. Termi-nous remembers that the plugin is off. Tick it again to load it.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

### Messages in the pane

| Message | What it means | What to do |
|---|---|---|
| `Disconnected: <Remote Desktop's description>` | The connection failed or ended for a reason Remote Desktop describes, such as the computer not being found or refusing the sign-in | Follow what it says, as you would in Remote Desktop Connection |
| `Disconnected: the session was ended on the remote computer (signed out or disconnected there).` | You signed out, or the session was disconnected on the remote computer | Open the host again to reconnect |
| `Disconnected: the remote computer ended the connection.` | The remote computer closed the connection | Open the host again |
| `<why> So the password is asked for instead.` | The host's *Password from* entry couldn't be read, for example `There is no saved password vault:lab-admin in Windows Credential Manager.` or the Password Managers plugin isn't loaded | Save the entry or fix its name. Meanwhile, sign in as usual |
| `Windows' Remote Desktop control is too old for this.` | The control has no `MsRdpClient9` interface | Update Windows |
| `Remote Desktop couldn't start the connection.` | The control refused to connect | Check the address and port |
| `Remote Desktop had an error it couldn't recover from.` | The control reported a fatal error | Close the tab and connect again |

When there is no saved password and Windows sign-in is off, the remote sign-in screen covers the pane at once, so the note about the missing entry may not be seen.

### Messages elsewhere

| Message | Where | What it means |
|---|---|---|
| `Choose a computer to connect to.` | The session doesn't open | *Remote Desktop Connection* was opened without an address |
| `That Remote Desktop host is no longer saved.` | The session doesn't open | The host was removed or renamed |
| `Windows' Remote Desktop control (mstscax.dll) couldn't be loaded.` | The session doesn't open | The control isn't installed or registered |
| `Windows' Remote Desktop control couldn't be shown.` / `Its window couldn't be made.` | The session doesn't open | Windows couldn't place the control in its window |
| `The Remote Desktop hosts couldn't be saved: <why>` | Banner | `settings.json` couldn't be written |
| `Remote Desktop host <name> was skipped: <why>` | Banner | A host in `settings.json` failed the checks |
| `A closed Remote Desktop session is still waiting for Remote Desktop's question to be answered.` | Settings > Plugins | See [Unloading](#unloading) |

### Messages in the host editor and the address box

`Enter a name.`, `The name is too long or has characters that can't be used.`, `Enter the computer's name or IP address.`, `The computer must be a host name or IP address (IPv6 in brackets), without spaces.`, `The port must be between 1 and 65535.`, `The user name has characters that can't be used.`, `There is already a Remote Desktop host called "<name>".`, the *Password from* message (`The saved password must be vault:<name> ..., cred:<name> ..., or a password manager's entry as Choose... gives it (op:, bw:, dashlane:, keeper: or keepass:).`), and `The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.`

The *Remote Desktop Connection* box says `Enter a computer's name or IP address, with :port after it if it isn't 3389.`

### Other problems

- **Linux with xrdp doesn't connect, or doesn't show its sign-in screen:** untick *Sign in through Windows first (NLA)* for that host, and save it as a host (*Another computer...* always uses NLA). xrdp has no NLA.
- **The remote desktop doesn't follow the pane's size:** the computer doesn't allow dynamic resolution. Close the tab and connect again to start at the new size.
- **A computer isn't in the recent list:** only addresses Remote Desktop Connection itself has used, and only plain `name`, `name:port` or `[IPv6]:port` entries, are shown.

## Limitations

- **No Remote Desktop Gateway, RemoteApp or `.rdp` files.** Hosts have only the fields listed above.
- **No choice of what is shared:** the clipboard is shared; drives, printers, sound and the other redirections are left as the control has them by default.
- **No full screen** inside the pane, and no scaling (smart sizing) of a desktop that can't change size.
- **The recent list** is read only: Termi-nous doesn't add to it.
- **Not yet tested** (from [remaining_tests.MD](../../remaining_tests.MD)). Tested with xrdp only, as Windows Home can't be connected to:
  - A Windows computer: sign-in through Windows first (the password box, and the password saved), the administrative session, a Remote Desktop Gateway, full screen from the popped-out window, zooming a pane, and a computer that can't be reached.
  - *Password from* with NLA, where Windows would otherwise ask.
  - The *...* chooser beside *Password from* in the RDP host editor (the box itself is tested live, and so is VNC's chooser, which is the same one).
  - A password manager entry for RDP (1Password, Bitwarden, Dashlane and Keeper CLIs weren't installed), and a locked KeePass database or Bitwarden asking for its master password as a session starts.
  - The keyboard given back to the terminal when an RDP tab is left, live (the same code is tested with a web console).
  - The host clock over the remote desktop at 150% display scaling.

## For developers

### Source files

| File | Job |
|---|---|
| [RdpPlugin.cpp](../../plugins/rdp/RdpPlugin.cpp) | The plugin table (`TnGetPlugin`): the RDP section and its profiles (`host:<name>` for each saved host, `connect` for *Remote Desktop Connection*), the section menu (*Add a host...*, *Remote Desktop on this PC...*), the variants (Remote Desktop Connection's recent list from the registry, and *Another computer...*), opening and closing sessions (embedding the control's window in the pane), reading *Password from*, the command, the Settings page (`GetSettingsTab`, `RunSettingsAction`), loading and saving `rdpHosts`, `CanUnload` and `Unload` |
| [RdpHosts.cpp](../../plugins/rdp/RdpHosts.cpp), [RdpHosts.h](../../plugins/rdp/RdpHosts.h) | `RdpHost`, its checks (`ValidateRdpHost`), JSON (`RdpHostToJson`, `LoadRdpHosts`), and addresses (`ParseRdpAddress`, `RdpAddress`) |
| [RdpDialog.cpp](../../plugins/rdp/RdpDialog.cpp), [RdpDialog.h](../../plugins/rdp/RdpDialog.h) | The *Remote Desktop Hosts* window, *Add/Edit Remote Desktop Host* and the *Remote Desktop Connection* box, built from in-memory dialog templates |
| [RdpControl.cpp](../../plugins/rdp/RdpControl.cpp), [RdpControl.h](../../plugins/rdp/RdpControl.h) | One session: Windows' RDP ActiveX control (`MsRdpClient9NotSafeForScripting`, interfaces imported from mstscax.dll's type library) hosted in place in a window of the plugin's own (class `TermiNousRdpSession`), with a minimal OLE site. It sets the server, port, user, NLA (CredSSP), authentication level, clipboard, administrative session and password, connects once the pane has sized the window, follows the pane's size with `UpdateSessionDisplaySettings`, turns the control's events into pane lines, and handles a tab closed while Remote Desktop's own question (the certificate) runs a message loop: the control is handed over and torn down only once the question has gone (`ClosingPending`, `FinishClosing`). Everything runs on Termi-nous's window thread |
| [rdp.vcxproj](../../plugins/rdp/rdp.vcxproj) | The project. It also compiles `src/Json.cpp`, `src/SecretVault.cpp` and `src/Timezone.cpp` |

[../PluginKit.h](../../plugins/PluginKit.h) has the shared helpers it uses (`plugin::Setting`, `SaveSetting`, `Banner`, `ReadSavedPassword`, `ChooseSavedPassword`, `OpenWindowsSettings`, `ProvideSettingsTab`).

### Tests

- **Unit tests** in [../../tests/core_tests.cpp](../../tests/core_tests.cpp), `TestRdp`: addresses (ports, IPv6 with a zone, and text that could be taken for a switch, such as `/admin`, `-v` or a bare IPv6 address, refused), `RdpAddress`, saved hosts (a host name with a space, port 0 and a user name with a quote refused; duplicates and broken hosts skipped with warnings; `admin`, `nla` and `passwordFrom` written and read back; a `passwordFrom` that can't name an entry refused).
- **Fuzz targets** in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h), run by [../../tests/robustness_tests.cpp](../../tests/robustness_tests.cpp) and by libFuzzer through [../../tests/fuzz_main.cpp](../../tests/fuzz_main.cpp): `addresses` (`ParseRdpAddress`, with others) and `json` (`LoadRdpHosts` on any settings that parse).
- **Plugin contract tests** in [../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp) load and call every plugin, this one included, through the plugin interface.
- **Live tests** (the running program, see `live_harness.py`):
  - [../../tests/live_rdp_saved_password_test.py](../../tests/live_rdp_saved_password_test.py) (`saved`, `missing`, `load`), against xrdp in Docker: a host with `passwordFrom` signing in by itself; a missing entry leaving the sign-in to xrdp's screen with the user name filled in; tabs closed under load (while connecting, after the certificate question, and signed in), with and without another RDP session open. Run on the release and AddressSanitizer builds.
  - [../../tests/live_editors_test.py](../../tests/live_editors_test.py): the host editor's *Password from*.
  - [../../tests/live_host_clock_test.py](../../tests/live_host_clock_test.py) (`rdp`, `embedded-split rdp`): the timezone clock over a Remote Desktop screen.
  - [../../tests/live_connection_book_test.py](../../tests/live_connection_book_test.py): connection books, which carry `rdpHosts`.
  - [../../tests/live_popped_out_remote_test.py](../../tests/live_popped_out_remote_test.py) (`rdp`, `signed-in`), against xrdp in Docker: a session popped out and its window closed; the connection ends, the tab stays, the remote session goes on, and the host can be opened again. The comment at its top has the Docker commands.
  - [../../tests/live_errors_test.py](../../tests/live_errors_test.py) (`helped`): a failed connection written to the error log with its reason.
  - [../../tests/live_scanner_test.py](../../tests/live_scanner_test.py) (`every_plugin`): a computer of the host lookup list shown in *Remote Desktop Hosts* and removed there, while the other plugins keep it.
  - [../../tests/live_wsl_test.py](../../tests/live_wsl_test.py) opens the RDP menu's *Windows* row.
  - Sessions against xrdp with the real keyboard and mouse (the hosts window, the certificate warning, xrdp's sign-in, typing, popping out and resizing, the clipboard, closing and reconnecting, signing out there, the recent list) are recorded in `progress.MD` (kept locally, not in the repository).

## License

Copyright © 2026 Luke Boland. The Remote Desktop plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/rdp/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [VNC](vnc.md): screens of computers without Remote Desktop
- [SSH](ssh.md): a tunnel to a computer behind another
- [Cloud & VMs](cloud.md): virtual machines
- [Network Scanner](scanner.md): finds computers on the network and adds them here
- [Password Managers](vault.md): signs in with a password from your password manager
- [Production warnings and remote timezones](../remote.md#production-warnings-and-remote-timezones): what the *Production* mark and a timezone do
- [The host lookup list](../../plugins/scanner/HELP.MD#the-host-lookup-list): computers that several plugins share
- [Shared connection books](../remote.md#shared-connection-books): sharing saved hosts with a team
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
