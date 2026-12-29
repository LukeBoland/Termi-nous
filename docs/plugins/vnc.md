# VNC

The VNC plugin adds a *VNC* tab to Termi-nous. Each VNC session opens in a pane, like a terminal, and shows the remote computer's screen there. The keyboard, mouse and clipboard are shared with it. The plugin has a VNC client of its own (the RFB protocol, with its own zlib decompressor for ZRLE), so nothing else needs to be installed on your PC.

New to it? Its [help](../../plugins/vnc/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is the file `vnc.dll` in the `plugins` folder next to `Termi-nous.exe`. It keeps saved hosts in `settings.json` (see [Where the hosts are kept](#where-the-hosts-are-kept)), edited in the *VNC Hosts* window, and adds a *VNC* page to the Settings dialog.

## Requirements

- **Termi-nous on 64-bit Windows**, with `vnc.dll` in its `plugins` folder and ticked in **Settings > Plugins**.
- **A VNC server** on the remote computer (TigerVNC, x11vnc, RealVNC, UltraVNC and so on) that allows either a VNC password or no sign-in at all. Servers that insist on another kind of sign-in (VeNCrypt or TLS, as TigerVNC does by default, RA2, Tight's own, Apple's) can't be used as they are: set them to allow a VNC password, for example TigerVNC with `-SecurityTypes VncAuth`.
- **A network path to it:** TCP, by default port 5900 for display 0. VNC's password sign-in doesn't encrypt the session, so outside your own network go through an SSH tunnel (see [Tunnels](ssh.md#tunnels) in SSH).
- **Optional:** the Password Managers plugin (`vault.dll`), to sign in with a 1Password, Bitwarden, Dashlane, Keeper or KeePassXC entry.

## Using it

### Opening a session

Open the *VNC* tab's menu by clicking the tab, or with its `Ctrl+Alt+F` key (`Ctrl+Alt+F1` to `F12`, by the tab's place on the bar). It lists:

- **Each saved host**, by name, with a 📺 icon. Choosing one connects to it at once.
- **VNC Connection**, with *Another computer...* under it. That asks for an address in the *VNC Connection* box and connects to it. These sessions use no saved password and aren't view only.
- **Add a host...**, which opens the *VNC Hosts* window and starts adding a host.

Hosts marked as production show a **PROD** pill in the menu.

### Addresses

Computers are written as VNC writes them:

| You type | Meaning |
|---|---|
| `name` or `10.0.0.5` | Display 0, port 5900 |
| `name:1` | Display 1, port 5901. Displays go up to `:99` |
| `name::5999` | Port 5999, given directly |
| `[fe80::1]`, `[fe80::1]:1`, `[fe80::1]::5999` | An IPv6 address, which must be in brackets |

Spaces around the address are ignored. A computer name may hold letters, digits, `.`, `-` and `_`, can't start with `-`, and is at most 255 characters. An IPv6 address in brackets may hold hex digits, `:`, `.` and `%` (for a zone, such as `[fe80::1%4]`).

An IPv6 address without brackets is read the VNC way, as `host::port`. So `fe80::1` means port 1 on a computer called `fe80`, as other VNC clients read it. Put IPv6 addresses in brackets.

Termi-nous writes an address back in the shortest form: `name` for port 5900, `name:N` for ports 5901 to 5999, and `name::port` for any other port.

### In the pane

When a session opens, the pane prints a grey line such as `VNC to lab:1. Closing this tab disconnects.` (with `, view only` for a view-only host). Progress lines follow as it connects: `Connecting to lab:5901...`, then `Connected to <desktop name> (1280 x 800).` (and `View only.` for a view-only host). Then the remote screen covers the pane.

- **Scaling:** the remote screen is scaled to fit the pane, larger or smaller, keeping its shape. Black bands fill the rest of the pane where the shapes differ. When the server changes its screen size (for example with `xrandr`), the picture follows.
- **The pointer:** over the remote screen, the Windows pointer becomes a small dot. The pointer you see is the one the remote computer draws into its screen.
- **The mouse:** the left, middle and right buttons, dragging, and the vertical wheel go to the remote computer. Clicking the screen gives it the keyboard.
- **The keyboard** goes to the remote computer while its pane has it:
  - Ctrl and Alt shortcuts go as they are. `Ctrl+C` is sent as Control and `c`.
  - Characters typed with AltGr go as the characters they make (Ctrl and Alt are let go on the remote side first, so they aren't taken for a shortcut).
  - Dead keys work as Windows composes them: `´` then `e` sends `é`, and `´` then a key it doesn't combine with sends both characters.
  - Keys without a character are sent as themselves: `F1` to `F24`, the arrows, `Home`, `End`, `Page Up`, `Page Down`, `Insert`, `Delete`, `Backspace`, `Tab`, `Enter` (the number pad's `Enter` as its own key), `Esc`, left and right Shift, Ctrl and Alt, the Windows keys, the Menu key, `Caps Lock`, `Num Lock`, `Scroll Lock`, `Pause` and `Print Screen`.
  - Holding a key down repeats it. When the pane loses the keyboard, any keys and mouse buttons still held are let go on the remote side.
- **Ctrl+Alt+Del:** Windows keeps that key combination for itself, so use *VNC: Send Ctrl+Alt+Del* in the command palette to send it to the active VNC pane.
- **The clipboard** is shared both ways. Text you copy in Windows is sent to the remote computer as soon as you copy it. Text copied on the remote computer arrives on Windows' clipboard. VNC's clipboard carries Latin-1 only, so characters outside it (such as `€` or emoji) arrive on the remote side as `?`. Line endings are converted each way.
- **The bell:** when the remote computer rings its bell, Windows plays its default sound.
- **Shared sessions:** the plugin asks the server to share the desktop, so other VNC viewers already connected stay connected.

### View-only hosts

A host with *View only* ticked shows the screen but sends nothing: no keys, no mouse, no *Send Ctrl+Alt+Del* and no clipboard either way: nothing from Windows goes to it, and text copied on the remote computer doesn't land on Windows' clipboard, where it could be pasted into a terminal unseen.

### Passwords

When the server asks for a password, the plugin tries, in this order:

1. **The host's *Password from* entry**, if it names one. It is read as the session starts (a locked KeePass database or Bitwarden asks for its master password then). If the entry can't be read, the pane says why, such as `There is no saved password cred:lab-vnc in Windows Credential Manager.`, and the plugin goes on to the next step. If the server refuses it, the pane says `The password from cred:lab-vnc was refused.` and the plugin goes on to the next step. The entry itself is never changed.
2. **A password remembered by Termi-nous** for this server, in Windows Credential Manager. *Credentials and Secret Vault...* in the command palette lists it, kept in *Termi-nous*; it isn't offered under *Password from*. If the server refuses it, it is deleted and the pane says `The saved password was refused, so it has been forgotten.`
3. **The *VNC Password* box**, which asks `The password for the VNC server at lab:5901:`. Tick *Remember it (in Windows Credential Manager)* to keep it for next time. It is saved only once the server has accepted it.

A password typed in the box and refused is asked for again, with `That password was refused.` at the start of the prompt, up to three times in all. After the third, the session ends with `Disconnected: The password was refused 3 times.` *Cancel* in the box ends the session (`Disconnected: No password was given.`).

VNC uses only the first 8 characters of a password (8 bytes; a character outside ASCII takes more than one). The box takes up to 64 characters.

Servers that need no password connect without any of this. If a server offers both no sign-in and a VNC password, the plugin chooses no sign-in.

### Production warnings and timezones

A host can be marked as a production system, which shows Termi-nous's red **⚠ PRODUCTION** banner and border on its session. A host can also have a timezone, which shows the remote computer's local time at the top right of its pane, over the remote screen. See [Production warnings and remote timezones](../remote.md#production-warnings-and-remote-timezones).

### Popping out

*Pop Out or Put Back the Window in This Pane* in the command palette makes the session a window of its own, titled `VNC - <host name>`, which can be resized, maximized or moved to another monitor. The screen is scaled to fit it, as in the pane. The same command puts it back. Closing the popped-out window disconnects, as closing the tab does.

### Ending a session

- **Closing the tab or pane** disconnects at once.
- **When the server ends the session**, or the connection is lost, the pane says `Disconnected.` or `Disconnected: <why>`. A session that the server closed normally, or whose password box was cancelled, ends with exit code 0; one that failed ends with 1.

## Windows and dialogs

### VNC Hosts

Opened by *VNC Hosts...* in the command palette, *Add a host...* in the VNC tab's menu, the buttons on the VNC page of Settings, or *Settings...* for VNC in **Settings > Plugins**.

- **Saved VNC hosts:** a list with the columns *Name*, *Computer* (the address in VNC's form, such as `lab:1`) and a third showing `view only` for view-only hosts.
- **Add...** opens *Add VNC Host*.
- **Edit...** (or double-click a row) opens *Edit VNC Host* for the selected host.
- **Remove** (or the `Delete` key) removes the selected host.
- **OK** saves the list to `settings.json`, and the VNC menu shows the change at once. **Cancel** throws away every change made in the window.

### Add VNC Host / Edit VNC Host

| Field | What it does |
|---|---|
| *Name* | The name in the VNC menu and on the session's tab. Left empty, the computer is used. At most 100 characters, no control characters, and not the same as another host's |
| *Computer* | The host name or IP address, IPv6 in brackets, without spaces. Just the computer: the port goes in *Port* |
| *Port* | 1 to 65535, numbers only. The box shows 5900 for a new host. *Display :1 is port 5901, :2 is 5902, and so on.* |
| *View only (no keyboard or mouse)* | Shows the screen and sends nothing. See [View-only hosts](#view-only-hosts) |
| *Password from* | A saved password to try first: `vault:<name>` (Secret Vault), `cred:<name>` (a generic Windows Credential Manager entry, as `cmdkey /generic` saves them), or a password manager's entry: `op:<id>` (1Password), `bw:<id>` (Bitwarden), `dashlane:<id>`, `keeper:<uid>` or `keepass:<database>\|<entry path>`, the database being one added to the Password Managers plugin. The drop-down lists the Secret Vault and Credential Manager entries there are. Empty: the password is asked for, and remembered if you choose |
| *...* | Opens *Choose a Saved Password*: the Secret Vault's and Credential Manager's entries at once, and *Look in password managers* adds the Password Managers plugin's (asking to unlock a locked KeePass database or Bitwarden first) |
| *Timezone* | The remote computer's timezone, for the clock on its pane: an IANA name (such as `America/New_York` or `UTC`), a Windows timezone name, or a UTC offset (such as `UTC+9`). The list offers over 200. Empty: no clock |
| *Production system (show warning banner)* | Marks the host as production |

*OK* checks the fields and shows a warning box if something is wrong (see [Troubleshooting](#troubleshooting)). The box stays open so you can fix it.

### VNC Connection

Opened by *VNC Connection > Another computer...*. One box, *Computer (name or IP address, and :display or ::port)*, and *Connect*. An address that can't be read brings a warning, and the box stays open.

### VNC Password

Asked when a server wants a password that the plugin doesn't have (see [Passwords](#passwords)): the password box, *Remember it (in Windows Credential Manager)* (unticked by default), a note that VNC uses only the first 8 characters, and *Connect* / *Cancel*.

## Commands and shortcuts

| Command or key | Where | Default shortcut | What it does |
|---|---|---|---|
| The VNC tab | Tab bar | `Ctrl+Alt+F1` to `F12`, by its place on the bar | Opens the tab's menu |
| *VNC Hosts...* | Command palette (`vnc.hosts`) | None | Opens the *VNC Hosts* window |
| *VNC: Send Ctrl+Alt+Del* | Command palette (`vnc.cad`) | None | Sends Ctrl+Alt+Del to the active VNC pane. If the active pane isn't a VNC session, a banner says `The active pane isn't a VNC session.` Does nothing for a view-only host or before the session has signed in |
| *Add a host...* | VNC tab's menu | None | Opens *VNC Hosts* and starts adding a host |
| *VNC Connection > Another computer...* | VNC tab's menu | None | Asks for an address and connects |
| *Pop Out or Put Back the Window in This Pane* | Command palette (Termi-nous's own) | None | Makes the session a window of its own, or puts it back |

You can give the plugin's commands shortcuts in **Settings > Shortcuts**, or in `keybindings` in `settings.json`, as `vnc.hosts` and `vnc.cad`.

## Settings

### `vncHosts` in settings.json

An array of saved hosts. Termi-nous keeps them in the host lookup list (see [Where the hosts are kept](#where-the-hosts-are-kept)), with the same fields. Each host is an object:

| Field | Type | Default | Meaning |
|---|---|---|---|
| `name` | string | the `host` value | The name shown in the menu and on the tab. At most 100 characters, no control characters, unique among VNC hosts |
| `host` | string | (required) | Host name or IP address, IPv6 in brackets. Letters, digits, `.`, `-` and `_`, not starting with `-`, at most 255 characters |
| `port` | number | `5900` | TCP port, 1 to 65535. Left out when it is 5900 |
| `viewOnly` | boolean | `false` | Show the screen only; send no keyboard, mouse or clipboard |
| `passwordFrom` | string | none | A saved password to try first: `vault:<name>`, `cred:<name>`, `op:<id>`, `bw:<id>`, `dashlane:<id>`, `keeper:<uid>` or `keepass:<database>\|<entry path>`. Only the name is kept here, never the password |
| `production` | boolean | `false` | Show the production warning on the session |
| `timezone` | string | none | IANA name, Windows timezone name, or UTC offset, for the clock on the pane |

Fields left at their defaults aren't written. A host that fails these checks, or has the same name as one before it, is skipped when the settings are read, and a banner says so (for the first one), such as `VNC host Lab was skipped: The port must be between 1 and 65535.` After editing `settings.json` by hand, use *Reload settings.json* in the command palette.

```jsonc
"vncHosts": [
  { "name": "Lab Linux", "host": "10.0.0.30", "port": 5901, "passwordFrom": "cred:lab-vnc" },
  { "name": "Kiosk", "host": "kiosk.example.com", "viewOnly": true },
  { "name": "Plant floor", "host": "[fd00::20]", "production": true, "timezone": "Europe/London" }
]
```

`vncHosts` can also be shared through a [connection book](../remote.md#shared-connection-books). `passwordFrom` is only a name, so it is shared too; the password itself never is.

### Where the hosts are kept

Each computer is kept once in `settings.json`, in the [host lookup list](../../plugins/scanner/HELP.MD#the-host-lookup-list) (`hostLookup`), which all plugins with hosts share. What this plugin has for a computer is under `"vnc"` in the computer's `plugins`, with the fields above except `host`:

```json
"hostLookup": [
  { "name": "Lab Linux", "host": "10.0.0.30", "timezone": "Europe/London",
    "plugins": { "vnc": { "port": 5901, "passwordFrom": "cred:lab-vnc" } } }
]
```

- The address, *Production* mark and timezone are the computer's, so changing them here changes them for every plugin that has it. An entry has a `name`, `production` or `timezone` of its own only where it differs. A computer with two hosts here has a list of entries under `"vnc"`.
- Removing a host here leaves the computer in the other plugins.
- *All Hosts...* in the command palette shows every computer, and can hide one from this plugin (`"hiddenFrom": ["vnc"]`). What the plugin has for it is kept.
- Up to version 0.1.23 the hosts were kept in a list of their own, `vncHosts`. That list is still read, so you can write it by hand: Termi-nous moves it to `hostLookup` when it next starts, or when hosts are next saved. When it moves hosts at the start, it first keeps a copy of the settings next to `settings.json`, as `settings.before-one-host-list-` with the date and time.

### The VNC page in Settings

Each loaded plugin has its own page on the left of the Settings dialog. The *VNC* page shows:

- *Saved VNC / RFB servers with view-only mode, saved credentials, Production warnings, and per-host timezones.*
- **Saved VNC hosts:** how many there are.
- **Host: \<name\>**, one row per host: its address, then `(view only)`, `[PROD]` and `(<timezone>)` where they apply.
- *Hosts are stored under "vncHosts" in settings.json.* (They are now in `hostLookup`: see [Where the hosts are kept](#where-the-hosts-are-kept).)
- **Manage VNC Hosts...** opens the *VNC Hosts* window.
- **Add VNC Host...** opens the *VNC Hosts* window and starts adding a host.

## Files and programs

| What | Where | Read or written |
|---|---|---|
| Saved hosts | `"hostLookup"` in `settings.json`, and `"vncHosts"` if it is there | Read at start and when settings change; written by the *VNC Hosts* window |
| Remembered passwords | Windows Credential Manager, a generic credential named `Termi-nous VNC <host>:<port>` (such as `Termi-nous VNC 10.0.0.30:5901`), user name `VNC`, kept on this PC | Written when you tick *Remember it* and the server accepts the password; deleted when the server refuses it |
| *Password from* entries | The Secret Vault, Windows Credential Manager, or a password manager through the Password Managers plugin | Read only, as a session starts |

The plugin runs no other programs. It uses Windows' own sockets (Winsock) for the connection and Windows' DES (CNG, `bcrypt.dll`) for the VNC password answer.

## Security

- **The session isn't encrypted.** VNC's password sign-in proves you know the password, but the screen, keys and clipboard cross the network as they are. Outside a network you trust, connect through an SSH tunnel.
- **VNC passwords are weak.** Only the first 8 characters count, and the sign-in uses DES, as the protocol requires.
- **Passwords are kept only where you ask.** A typed password is kept in Windows Credential Manager only if you tick *Remember it*. `settings.json` holds only a *Password from* reference, never a password. Passwords in memory are wiped once they have been used.
- **A refused remembered password is deleted**, so a wrong one isn't tried again. A *Password from* entry is never changed or deleted.
- **What the server sends is checked:** the screen size (at most 16,384 pixels each way), every rectangle against the screen (one outside it ends the session), Hextile and RRE pieces against their rectangles, a ZRLE rectangle's size (at most 64 MB compressed, and no more once decompressed than its tiles can take), and the zlib data itself. Message types and encodings that weren't asked for end the session. The desktop name is kept to 256 bytes and the server's clipboard to 1 MB.
- **Addresses are checked** before anything connects: no spaces, nothing starting with `-`, IPv6 only in brackets.
- **View only** sends nothing to the remote computer, and takes nothing from its clipboard, for screens you should only watch.

## Unloading

Untick *VNC* in **Settings > Plugins** to unload it. If VNC sessions are open, Termi-nous asks `VNC has N sessions open, which will close. Unload it?`. *Yes* closes them, which disconnects each, and *No* keeps the plugin loaded. If those were the only tabs, a new tab with your default profile opens first, so that Termi-nous stays open.

Unloading takes away the VNC tab, its menu, its commands and its Settings page. Saved hosts stay in `settings.json`, and remembered passwords stay in Credential Manager. Termi-nous remembers that the plugin is off. Tick it again to load it.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

### Messages in the pane

| Message | What it means | What to do |
|---|---|---|
| `The computer <host> wasn't found.` | The name couldn't be looked up | Check the name, or use the IP address |
| `Nothing is listening on <host> port <port> (is the VNC server running?).` | The connection was refused | Start the server, or check the display or port (`:1` is 5901) |
| `The computer didn't answer.` | The connection timed out | Check the address, the network and any firewall |
| `The connection couldn't be made.` | Another network error | Check the address and the network |
| `The connection was closed before the server said anything (is a VNC server running there?).` | Something accepted the connection and closed it | Check that it is a VNC server on that port |
| `This isn't a VNC server.` | Whatever answered didn't speak RFB | Check the port |
| `The server refused the connection: <reason>` | The server turned the client away before sign-in, for example too many connections | Read the reason the server gave |
| `The server wants a kind of sign-in that isn't supported (<kinds>). Set it to use a VNC password, or none.` | The server offers only VeNCrypt, TLS, RA2, Tight, Apple Remote Desktop or another kind | Set the server to allow a VNC password (TigerVNC: `-SecurityTypes VncAuth`) |
| `The password was refused: <reason>` / `The server closed the connection: the password may be wrong.` | The password was wrong | You are asked again, up to three times |
| `There is no saved password <ref> in Windows Credential Manager.` | The host's *Password from* entry isn't there | Save it, or fix the name. The password box asks meanwhile |
| `The password <ref> is a password manager's: the Password Managers plugin, which reads it, isn't loaded.` | A manager entry, with `vault.dll` unloaded | Load the Password Managers plugin |
| `The password from <ref> was refused.` | The entry holds the wrong password | Fix the entry. The password box asks meanwhile |
| `The saved password was refused, so it has been forgotten.` | The password remembered in Credential Manager no longer works | Type the new one, and tick *Remember it* |
| `Disconnected: The password was refused 3 times.` | Three typed passwords were refused | Check the password; open the host again |
| `Disconnected: No password was given.` | The password box was cancelled | Open the host again |
| `The server refused the sign-in: <reason>` | The server ended the sign-in after it, for some other reason | Read the reason the server gave |
| `The server's screen is W x H, which can't be shown.` / `The server's screen changed to a size that can't be shown.` | A screen of 0 or over 16,384 pixels a side | Set the server to a smaller screen |
| `The server sent a change outside its screen.`, `...an encoding that wasn't asked for (<n>).`, `...a message this client doesn't know (<n>).`, `The server's ZRLE data ...` and others like them | The server sent data that makes no sense, or that this client doesn't support | Try another server, or set the server to use another encoding |
| `Windows' DES, which VNC passwords need, isn't available.` | Windows' DES algorithm couldn't be used | Check the Windows installation |
| `Disconnected.` | The server closed the session normally | Nothing; open it again when you need it |

### Messages elsewhere

| Message | Where | What it means |
|---|---|---|
| `Choose a computer to connect to.` | The session doesn't open | *VNC Connection* was opened without an address |
| `That VNC host is no longer saved.` | The session doesn't open | The host was removed or renamed |
| `Its window couldn't be made.` | The session doesn't open | Windows couldn't make the session's window |
| `The active pane isn't a VNC session.` | Banner | *VNC: Send Ctrl+Alt+Del* was used with another kind of pane active |
| `The VNC hosts couldn't be saved: <why>` | Banner | `settings.json` couldn't be written |
| `VNC host <name> was skipped: <why>` | Banner | A host in `settings.json` failed the checks |

### Messages in the host editor and the address box

`Enter a name.`, `The name is too long or has characters that can't be used.`, `Enter the computer's name or IP address.`, `The computer must be a host name or IP address (IPv6 in brackets), without spaces.`, `The port must be between 1 and 65535.`, `There is already a VNC host called "<name>".`, the *Password from* message (`The saved password must be vault:<name> ..., cred:<name> ..., or a password manager's entry as Choose... gives it (op:, bw:, dashlane:, keeper: or keepass:).`), and `The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.`

The *VNC Connection* box says `Enter a computer's name or IP address, with :display (such as :1) or ::port after it if it isn't display 0 (port 5900).`

### Other problems

- **The screen looks soft:** it is being scaled to fit the pane. Make the pane bigger, or pop it out and maximize it.
- **A character arrives as `?` in the remote clipboard:** VNC's clipboard is Latin-1 only.
- **Typing does nothing:** click the remote screen to give it the keyboard, and check the host isn't *View only*.

## Limitations

- **Sign-in:** only VNC's password or none. VeNCrypt, TLS, RA2, Apple Remote Desktop and other kinds aren't supported, and the session itself is never encrypted.
- **Encodings:** ZRLE where the server offers it (as TigerVNC, x11vnc, RealVNC and most others do), otherwise Hextile, RRE, CopyRect and Raw, plus the screen changing size. Tight, TightPNG, ZLib, ZYWRLE and the others aren't supported. The pointer shape isn't sent separately: the server draws it into the screen.
- **The clipboard** is text only, in Latin-1.
- **The mouse wheel** is vertical only.
- **No scaling choices:** the screen is always scaled to fit the pane. There is no 1:1 view with scroll bars.
- **No server-side screen sizing:** the pane's size isn't sent to the server.
- **No file transfer**, sound or chat.
- **Displays** go up to `:99`; for higher ports write `::port`.
- **Not yet tested** (from [remaining_tests.MD](../../remaining_tests.MD)):
  - AltGr characters and dead keys typed for real on a layout that has them (dead keys were tested by posting the messages Windows sends).
  - Servers other than TigerVNC and x11vnc: RealVNC, UltraVNC, macOS Screen Sharing with a VNC password.
  - ZRLE from x11vnc and other servers (tested against TigerVNC).
  - A slow network.
  - The keyboard given back to the terminal when a VNC tab is left, live (the same code is tested with a web console).
  - The host clock over the remote screen at 150% display scaling.
  - A password manager entry other than KeePassXC (1Password, Bitwarden, Dashlane and Keeper CLIs weren't installed), and a locked KeePass database or Bitwarden asking for its master password as a session starts.

## For developers

### Source files

| File | Job |
|---|---|
| [VncPlugin.cpp](../../plugins/vnc/VncPlugin.cpp) | The plugin table (`TnGetPlugin`): the VNC section and its profiles (`host:<name>` for each saved host, `connect` for *VNC Connection*), the section menu, the *Another computer...* variant, opening and closing sessions (embedding the view's window in the pane), the commands, the Settings page (`GetSettingsTab`, `RunSettingsAction`), loading and saving `vncHosts`, and `Unload` |
| [VncHosts.cpp](../../plugins/vnc/VncHosts.cpp), [VncHosts.h](../../plugins/vnc/VncHosts.h) | `VncHost`, its checks (`ValidateVncHost`), JSON (`VncHostToJson`, `LoadVncHosts`), and addresses (`ParseVncAddress`, `VncAddress`) |
| [VncDialog.cpp](../../plugins/vnc/VncDialog.cpp), [VncDialog.h](../../plugins/vnc/VncDialog.h) | The *VNC Hosts* window, *Add/Edit VNC Host*, the *VNC Connection* box and the *VNC Password* box, built from in-memory dialog templates |
| [VncView.cpp](../../plugins/vnc/VncView.cpp), [VncView.h](../../plugins/vnc/VncView.h) | One session: its window (class `TermiNousVncSession`), the connection thread (connect, handshake, password order and retries, screen updates), painting and scaling, keyboard, mouse and clipboard, and Credential Manager for remembered passwords. The window and the password box run on Termi-nous's window thread; the socket on a thread of its own, sharing the screen under a lock |
| [Rfb.cpp](../../plugins/vnc/Rfb.cpp), [Rfb.h](../../plugins/vnc/Rfb.h) | The RFB protocol (RFC 6143) without the network: version answer (3.3, 3.7 or 3.8), security types None and VNC Authentication, the DES answer, ServerInit, the pixel format (32-bit true colour) and encodings asked for, the server's messages (FramebufferUpdate with ZRLE, Hextile, RRE, CopyRect, Raw, DesktopSize, LastRect; SetColourMapEntries read past; Bell; ServerCutText), the client's messages, X keysyms for keys and characters, and clipboard text conversion |
| [Inflate.cpp](../../plugins/vnc/Inflate.cpp), [Inflate.h](../../plugins/vnc/Inflate.h) | A zlib/deflate decompressor (RFC 1950, 1951) for ZRLE: one stream for the connection, fed a rectangle at a time, keeping the last 32 KB between pieces |
| [vnc.vcxproj](../../plugins/vnc/vnc.vcxproj) | The project. It also compiles `src/Json.cpp`, `src/SecretVault.cpp` and `src/Timezone.cpp` |

[../PluginKit.h](../../plugins/PluginKit.h) has the shared helpers it uses (`plugin::Setting`, `SaveSetting`, `Banner`, `ReadSavedPassword`, `ChooseSavedPassword`, `ProvideSettingsTab`).

### Tests

- **Unit tests** in [../../tests/core_tests.cpp](../../tests/core_tests.cpp):
  - `TestVnc`: addresses (displays, ports, IPv6, the bare-IPv6 reading, bad input), `VncAddress`, saved hosts (checks, duplicates skipped, JSON round trip, `passwordFrom`), version answers, the DES answer against the textbook vector and only 8 characters counting, handshakes (none, VNC password, refused, wrong password, unsupported sign-in, cancelled, RFB 3.3), Raw, CopyRect, RRE, Hextile (including raw tiles), rectangles outside the screen refused, the screen changing size, LastRect, the clipboard and bell, the client's messages, keysyms and clipboard text.
  - `TestInflateAndZrle`: stored, fixed and dynamic deflate blocks (made by Python's zlib), a stream in two sync-flushed pieces referring back, damaged and cut-off data; ZRLE's packed palette, plain RLE, palette RLE, raw and solid tiles across one stream, a rectangle of two tiles, and ZRLE without a stream.
- **Plugin contract tests** in [../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp): `ServeVnc` floods whole-screen Raw updates while VNC sessions (through `connect`) are opened and closed under load, and the plugin is unloaded with sessions open; no calls to the host after a session closes and no threads left behind.
- **Fuzz targets** in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h), run by [../../tests/robustness_tests.cpp](../../tests/robustness_tests.cpp) and by libFuzzer through [../../tests/fuzz_main.cpp](../../tests/fuzz_main.cpp): `rfb` (the handshake, then server messages), `rfb-messages` (server messages alone), `inflate` (the decompressor in two pieces), `addresses` (`ParseVncAddress`, with others) and `json` (`LoadVncHosts` on any settings that parse).
- **Live tests** (the running program, see `live_harness.py`):
  - [../../tests/live_saved_passwords_test.py](../../tests/live_saved_passwords_test.py): *Password from* against a local RFB 3.8 server with VNC authentication ([../../tests/vnc_test_server.py](../../tests/vnc_test_server.py)): a right entry signs in without the box; a wrong one is refused, then the box asks.
  - [../../tests/live_manager_passwords_test.py](../../tests/live_manager_passwords_test.py): a VNC host naming a KeePassXC entry signs in without the box; one naming a missing entry gets the box.
  - [../../tests/live_password_chooser_test.py](../../tests/live_password_chooser_test.py): the *Password from* box and *...* chooser in *VNC Hosts*.
  - [../../tests/live_host_clock_test.py](../../tests/live_host_clock_test.py) (`vnc`, `embedded-split vnc`): the timezone clock over a VNC screen (x11vnc in Docker).
  - [../../tests/live_popped_out_remote_test.py](../../tests/live_popped_out_remote_test.py) (`vnc`), against TigerVNC in Docker: a session popped out and its window closed; the connection ends, the tab stays, and the host can be opened again. The comment at its top has the Docker command.
  - [../../tests/live_errors_test.py](../../tests/live_errors_test.py) (`sessions`): a session to a port where nothing listens, written to the error log with the reason.
  - [../../tests/live_scanner_test.py](../../tests/live_scanner_test.py) (`every_plugin`): a computer of the host lookup list shown in *VNC Hosts* and removed there, while the other plugins keep it.
  - [../../tests/live_connection_book_test.py](../../tests/live_connection_book_test.py): connection books, which carry `vncHosts`.
  - Sessions against TigerVNC and x11vnc in Docker with the real keyboard and mouse (the hosts window, input, clipboard, view only, ZRLE, dead keys, popping out) are recorded in `progress.MD` (kept locally, not in the repository).

## License

Copyright © 2026 Luke Boland. The VNC plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/vnc/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [Remote Desktop](rdp.md): Windows' own remote screens
- [SSH](ssh.md): a tunnel, as VNC isn't encrypted
- [Network Scanner](scanner.md): finds computers on the network and adds them here
- [Password Managers](vault.md): signs in with a password from your password manager
- [Production warnings and remote timezones](../remote.md#production-warnings-and-remote-timezones): what the *Production* mark and a timezone do
- [The host lookup list](../../plugins/scanner/HELP.MD#the-host-lookup-list): computers that several plugins share
- [Shared connection books](../remote.md#shared-connection-books): sharing saved hosts with a team
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
