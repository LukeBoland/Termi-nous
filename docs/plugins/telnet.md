# Telnet

The Telnet plugin connects to telnet servers: switches, routers, embedded boards, old Unix machines and other equipment that doesn't speak SSH. It has a telnet client of its own, so nothing else needs to be installed. You save each host by name, with its address and port, and optionally a production warning and the host's timezone. In a session you can send and receive files with XMODEM, YMODEM and ZMODEM, and show the bytes that arrive in hex.

New to it? Its [help](../../plugins/telnet/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is the plugin `telnet.dll`, listed as *Telnet* in **Settings > Plugins**. It adds the *Telnet* tab to the tab bar, the *Telnet Hosts* window, nine commands in the command palette, and a page of its own in Settings. Its hosts are kept in the host lookup list, `hostLookup` in `settings.json`, which other plugins share.

## Requirements

- Termi-nous with `telnet.dll` in its `plugins` folder, loaded (ticked in **Settings > Plugins**).
- A telnet server you can reach over the network (port 23 unless the host says otherwise).
- For file transfers, a program on the server that speaks the same protocol, such as `sz`/`rz` (lrzsz) on Linux.

Nothing else needs to be installed. Windows' own Telnet Client feature isn't used.

## Using it

### Saving a host

Open the *Telnet* tab's submenu and choose *Add a host...*, or choose *Telnet Hosts...* in the command palette and press *Add...*. Enter a name, the host name or IP address, and the port, and press *OK* in both windows. See [Windows and dialogs](#windows-and-dialogs) for each field.

The *Telnet* tab lists each host as *Telnet: name*. With none saved, the submenu says *No telnet hosts*. Hosts marked as production show a *PROD* mark in the submenu and the session launcher.

### Opening a session

Choose a host in the *Telnet* tab's submenu, or in the session launcher (`Ctrl+Shift+T`). The session is named after the host's name.

The session shows its own messages in grey, in square brackets, each on a line of its own:

- `[Connecting to 10.0.0.2 port 23 (telnet is not encrypted)]` as it starts.
- `[Could not connect to 10.0.0.2: ...]` with Windows' reason, if it can't. The session then ends.
- `[Connection lost: ...]` if the network fails during the session.
- `[Connection closed by 10.0.0.2]` when the server ends the session, such as after `exit`.

Connecting tries each address the name has (IPv4 and IPv6), waiting up to 15 seconds for each. The connection uses TCP keep-alives, and sends what you type at once (no delay to gather keys).

### In the session

- **Typing** is sent as you type. `Enter` sends CR LF, as telnet expects.
- **Echo:** if the server says it will echo what you type (most login prompts and shells do), the plugin leaves that to it. If not, the plugin shows what you type itself: letters, digits and symbols, `Enter` as a new line, and `Backspace` rubbing out a character. Keys such as the arrows aren't shown. A server can switch echo on and off, as it does around a password prompt.
- **Window size:** if the server asks for it, the plugin tells it the session's columns and rows, and tells it again whenever the pane is resized, so full-screen programs such as `vim` and `top` fit the pane.
- **Terminal type:** if the server asks, the plugin says `xterm-256color`.
- **Production hosts** show the production warning banner and border on the session; **a host's timezone** shows its local time at the top right of the session. See [Remote hosts and files](../remote.md) for how these work everywhere.
- **Closing the tab** closes the connection, even while it is still connecting.

### Telnet options

The plugin only answers what the server asks; it doesn't ask for anything itself. It answers each change once, so the two sides never answer each other for ever.

| Option | Server asks | The plugin |
|---|---|---|
| ECHO (1) | *WILL ECHO* / *WONT ECHO* | Agrees, and stops or starts showing your typing itself. |
| SUPPRESS-GO-AHEAD (3) | *WILL* or *DO* | Agrees, either way round. |
| TERMINAL-TYPE (24) | *DO*, then *SEND* | Agrees, and answers `xterm-256color`. |
| NAWS, window size (31) | *DO* | Agrees, sends the columns and rows at once, and again on each resize. |
| Anything else | *WILL* / *DO* | Refuses (*DONT* / *WONT*). |

Other telnet commands, such as Go Ahead or Are You There, are taken out of what is shown and need no answer. A byte 255 in the data arrives and is sent doubled, as telnet requires. A carriage return followed by NUL arrives as a carriage return. Binary mode isn't negotiated.

### File transfers

In a telnet session, the command palette's *Telnet:* commands send and receive files. Only one transfer runs in a session at a time.

| Command | What it does |
|---|---|
| *Telnet: Send Files with ZMODEM...* | Asks for one or more files, then sends them with ZMODEM. It first types `rz` and `Enter`, which starts the receiver on a Linux shell. |
| *Telnet: Send Files with YMODEM...* | Asks for one or more files, then sends them as a YMODEM batch, with their names and sizes. |
| *Telnet: Send a File with XMODEM...* | Asks for one file, then sends it with XMODEM-1K (1K blocks). |
| *Telnet: Receive Files with ZMODEM* | Starts receiving with ZMODEM, into the folder for received files. |
| *Telnet: Receive Files with YMODEM* | Starts receiving a YMODEM batch, into the folder for received files. |
| *Telnet: Receive a File with XMODEM...* | Asks for a name to save under (*received.bin* to start with, in the folder for received files), then starts receiving with XMODEM. |
| *Telnet: Cancel the File Transfer* | Cancels the transfer under way. |

The protocols:

- **ZMODEM** streams the file in 1K pieces, with CRC-32 if the receiver offers it and CRC-16 if not. When a piece arrives damaged, the receiver asks for the file again from that point, rather than from the start. When receiving, it offers CRC-32. ZMODEM escapes the bytes telnet treats specially (255 and CR), so it is the best choice over telnet.
- **YMODEM** sends a batch of files with names and sizes, in 1K blocks (a last piece of 128 bytes or less goes in a 128-byte block). The receiver cuts the padding off using the size.
- **XMODEM** sends one file in 1K blocks (XMODEM-1K), with a CRC, or a checksum if the receiver asks for one. Receiving takes 128-byte and 1K blocks. It asks for a CRC first, and falls back to a checksum if the sender hasn't answered after four tries (about 12 seconds). XMODEM sends no name or size, so the name is the one you choose, and the padding (`Ctrl+Z` bytes) at the end of the last block is taken off.

**Over telnet,** the bytes a transfer sends are framed as telnet needs them: 255 is doubled, and each CR is followed by NUL. The server undoes this. What arrives is unframed the same way before the transfer sees it. XMODEM and YMODEM rely on the server doing this properly; ZMODEM doesn't need it.

**ZMODEM downloads start by themselves.** When the server starts a ZMODEM send (such as `sz file`), receiving starts at once, into the folder for received files, without a command. Turn this off with `"autoZmodem": false` (see [Settings](#settings)).

**Where files go:** your Downloads folder, or the folder set in `fileTransfers.folder`. Only the name the other side gives is used, never a folder in it. Characters Windows doesn't allow are left out, and an existing file is never replaced: the new one becomes *name (2).ext*, *name (3).ext* and so on. The exception is XMODEM, which sends no name: its file is saved under the name chosen in the save box, which asks before replacing a file.

**While a file goes:**

- The session shows a progress line in cyan, such as `[ZMODEM: receiving] log.txt  120.0 KB of 300.0 KB (40%)  12.0 KB/s`, updated four times a second. Before the other side starts, it says what it is waiting for, and *Ctrl+C cancels.*
- Typing isn't sent. `Ctrl+C`, or `Esc` on its own, cancels the transfer.
- At the end, a line in green (it worked) or red (it didn't) says how it ended, such as `[YMODEM: sending] Sent 3 files (1.2 MB).`
- Cancelling sends eight CAN characters and eight backspaces, which every one of these protocols takes as "stop".
- If the connection closes, the transfer ends with *The connection closed.*
- After a ZMODEM receive, the `OO` that the sender sends last is dropped rather than shown.

**Timeouts:**

- An XMODEM or YMODEM sender waits up to 60 seconds for the receiver to start, then resends a block after 10 seconds without an answer, up to 10 times.
- An XMODEM or YMODEM receiver asks the sender to start every 3 seconds, and gives up after about 30 seconds. Once a file is coming, it gives up after 10 bad blocks or quiet spells of 10 seconds in a row.
- A ZMODEM receiver asks every 5 seconds before a file starts, and every 10 seconds within a file, and gives up when six of those go unanswered. A ZMODEM sender repeats itself every 10 seconds without an answer, and gives up after six times.

### The hex view

*Telnet: Show Received Bytes in Hex, or as Text* switches the session between the two. In hex, each batch of bytes that arrives from the server is shown as lines of up to 16 bytes, each byte as two hex digits, with the printable characters beside them (others as `.`):

```
48 65 6C 6C 6F 0D 0A                             Hello..
```

The telnet commands have already been taken out, so you see the data only. The hex starts on a line of its own. The plugin's own messages and its local echo stay as text. A banner says which it is now: *Bytes received are shown in hex.* or *Bytes received are shown as text again.* It is off when a session opens, and isn't saved. File transfers aren't affected: their bytes go to the transfer, not the screen.

## Windows and dialogs

### Telnet Hosts

Opened by *Telnet Hosts...* in the command palette, *Manage Telnet Hosts...* on the plugin's Settings page, or the *Settings...* button in **Settings > Plugins**. *Add a host...* in the tab's submenu, and *Add Telnet Host...* on the Settings page, open it with the *Add Telnet Host* box already showing.

- *Saved telnet hosts:* the list, with columns *Name* and *Address* (the host, followed by *port N* when it isn't 23).
- *Add...* opens *Add Telnet Host*.
- *Edit...* (or a double-click on a row) opens *Edit Telnet Host* for the selected one.
- *Remove* (or `Delete`) removes the selected one, without asking.
- *OK* saves the list to `settings.json`; *Cancel* forgets everything changed in the window, including additions and removals.

*Edit...* and *Remove* are greyed out until a row is selected.

### Add Telnet Host and Edit Telnet Host

| Field | What it is |
|---|---|
| *Name:* | The host's name, shown in the tab as *Telnet: name* and as the session's name. Left empty, the host is used. Up to 100 characters, no control characters, and not the same as another's. |
| *Host:* | A host name or IP address (IPv6 too). Letters, digits and `.`, `-`, `_`, `:` and `%` only, up to 255 characters, not starting with `-`. Required. |
| *Port:* | 1 to 65535; 23 to start with. |
| *Timezone:* | Leave empty, choose one of the common zones in the list, or type an IANA name (such as `America/New_York` or `UTC`), a Windows timezone name, or a UTC offset (such as `UTC+9` or `UTC-05:30`). Shows the host's local time on the session. |
| *Production system (show warning banner)* | Marks the host as production: a red warning on its sessions, and *PROD* in menus. |

Below the fields, the box reminds you: *Telnet is not encrypted: anyone on the network path can read what you send, including passwords.*

*OK* checks the fields and says what is wrong in a message box, such as *The port must be between 1 and 65535.* or *There is already a telnet host called "Lab".*, leaving the box open. The changes are saved only when you press *OK* in the *Telnet Hosts* window as well.

### Choosing files

The send commands open Windows' file picker, titled *Files to send* (several can be chosen) or *File to send* (XMODEM, one). *Receive a File with XMODEM...* opens Windows' save box, titled *Save the file received as*. Cancelling any of them starts nothing.

## Commands and shortcuts

None of the commands has a default shortcut. Give them one in `keybindings` in `settings.json`, by their action names, which start with `telnet.`. You can also do it under **Settings > Shortcuts**.

| Command palette | Action name | What it does |
|---|---|---|
| *Telnet Hosts...* | `telnet.hosts` | Opens the *Telnet Hosts* window. |
| *Telnet: Send Files with ZMODEM...* | `telnet.sendZ` | Sends files with ZMODEM. |
| *Telnet: Send Files with YMODEM...* | `telnet.sendY` | Sends files with YMODEM. |
| *Telnet: Send a File with XMODEM...* | `telnet.sendX` | Sends a file with XMODEM-1K. |
| *Telnet: Receive Files with ZMODEM* | `telnet.recvZ` | Receives with ZMODEM. |
| *Telnet: Receive Files with YMODEM* | `telnet.recvY` | Receives with YMODEM. |
| *Telnet: Receive a File with XMODEM...* | `telnet.recvX` | Asks for a name, then receives with XMODEM. |
| *Telnet: Cancel the File Transfer* | `telnet.cancelTransfer` | Cancels the transfer under way, or says *No file transfer is running.* |
| *Telnet: Show Received Bytes in Hex, or as Text* | `telnet.hex` | Switches the hex view on or off for this session. |

All but *Telnet Hosts...* act on the telnet session in use. In any other kind of session they say *Switch to a telnet session first.*

The *Telnet* tab's submenu opens with `Ctrl+Alt+F1` to `F12`, by the tab's place in the bar. Besides the saved hosts and the open telnet sessions, it has *Add a host...*: the *Telnet Hosts* window, with *Add Telnet Host* open.

## Settings

### `telnetHosts`

An array in `settings.json` (`%APPDATA%\Termi-nous\settings.json`), one object a host. You can write hosts here by hand and choose *Reload settings.json* in the command palette. The *Telnet Hosts* window saves them in the [host lookup list](#the-host-lookup-list) instead, with the same fields.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `name` | string | the `host` | The host's name. Up to 100 characters, no control characters, unique. |
| `host` | string | (required) | Host name or IP address: letters, digits, `.`, `-`, `_`, `:` and `%`, up to 255 characters, not starting with `-`. |
| `port` | number | `23` | 1 to 65535. |
| `production` | boolean | `false` | Show the production warning on its sessions. Written only when `true`. |
| `timezone` | string | none | The host's timezone: an IANA name, a Windows timezone name or a UTC offset. Written only when set. |

A host that breaks these rules, or has the same name as one before it, is left out. A banner says so, for the first one, such as *Telnet host Bad was skipped: The port must be between 1 and 65535.*

```jsonc
"telnetHosts": [
  { "name": "Core switch", "host": "10.0.0.2", "port": 23, "production": true, "timezone": "Europe/London" },
  { "name": "Lab board", "host": "lab-board.local", "port": 2323 }
]
```

**From earlier versions:** telnet hosts in the `hosts` list that SSH and telnet used to share (entries with `"protocol": "telnet"`) are read too, unless `telnetHosts` already has one of the same name. They are moved to the host lookup list with the others, and taken out of `hosts`.

Hosts can also come from [shared connection books](../remote.md), which merge their telnet hosts into yours.

### The host lookup list

Each computer is saved once, in `hostLookup` in `settings.json`, with its telnet hosts and what the other plugins have for it. The telnet part is under `telnet`: one entry, or a list of them, such as for two ports.

```jsonc
"hostLookup": [
  { "name": "Core switch", "host": "10.0.0.2", "production": true, "timezone": "Europe/London",
    "plugins": { "telnet": [ { "port": 23 }, { "name": "Core switch console", "port": 2003 } ] } }
]
```

- **Shared:** the address, *Production* mark and timezone are the computer's, so changing them in *Telnet Hosts* changes them for every plugin that has it. An entry can have a `name`, `production` or `timezone` of its own under `telnet`. The port is telnet's alone.
- **Removing** a host in *Telnet Hosts* leaves the computer in the other plugins that use it.
- ***All Hosts...*** in the command palette shows every computer in one window, and can hide one from this plugin. What telnet has for it is kept, but it isn't listed here.
- **Hosts under `telnetHosts`,** from version 0.1.23 or earlier or written by hand, are moved here when Termi-nous starts (after a copy of the settings is kept next to `settings.json`), or the next time hosts are saved.

The whole format is in the [Network Scanner's help](../../plugins/scanner/HELP.MD#the-host-lookup-list).

### `fileTransfers`

Shared with the Serial plugin. Both fields are optional.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `folder` | string | your Downloads folder | Where received files go. |
| `autoZmodem` | boolean | `true` | Start receiving by itself when the server starts a ZMODEM send. |

```jsonc
"fileTransfers": {
  "folder": "D:\\Received",
  "autoZmodem": false
}
```

A change to `autoZmodem` or `folder` reaches open sessions when settings are reloaded. The receive commands read `folder` each time they start.

### Its page in Settings

The *Telnet* page, among the plugin pages on the left of the Settings dialog, says *Saved Telnet devices with X/Y/ZMODEM file transfers, hex view, Production warnings, and per-host timezones.* and *Hosts are stored under "telnetHosts" in settings.json.*

| Row | Value |
|---|---|
| *Saved Telnet hosts* | How many hosts are saved. |
| *Host: name* (one each) | `host:port`, then `[PROD]` for a production host and the timezone in brackets, such as `10.0.0.2:23  [PROD]  (Europe/London)`. |

| Button | What it does |
|---|---|
| *Manage Telnet Hosts...* | Opens the *Telnet Hosts* window. |
| *Add Telnet Host...* | Opens the *Telnet Hosts* window with *Add Telnet Host* open. |

## Files and programs

- **Reads and writes** its hosts in `hostLookup` (and `telnetHosts`, and once `hosts`) in `settings.json`, and reads `fileTransfers`. It changes no other setting.
- **Connects** over TCP to the hosts you open, and nowhere else.
- **Reads** the files you choose to send, and **writes** received files to the folder for them (Downloads, or `fileTransfers.folder`).
- Starts no other programs.

## Security

- **Telnet isn't encrypted.** Anyone on the network path can read the session, including passwords, and can change it. The host box and the *Connecting* message both say so. Use it only on networks you trust, or for equipment that has nothing better; use SSH where you can.
- **No passwords are saved.** You sign in as the server asks, each time.
- **Host names are checked:** only letters, digits and `.`, `-`, `_`, `:` and `%`, and never starting with `-`.
- **What the server doesn't take is bounded:** if it stops reading and 16 MB are waiting for it, the session ends with *Connection ended: &lt;host&gt; doesn't take what is sent to it*.
- **What the server sends is bounded:** an option's subnegotiation is cut at 512 bytes, options the plugin doesn't know are refused, and the telnet parser is fuzz-tested.
- **Names from the other side can't escape the folder:** a received file keeps only the last part of its name. Characters Windows forbids and control characters are dropped, trailing dots and spaces are removed, names are cut to 200 characters, Windows' reserved names (`CON`, `NUL`, `COM1` and so on) get a `_` in front, and an empty name becomes *received.bin*. Nothing is ever written over an existing file.
- **ZMODEM commands are refused:** a sender that asks the receiver to run a command (ZCOMMAND) is cancelled with *The other side asked to run a command, which isn't allowed.*
- **Automatic ZMODEM receiving** means that the server, or anything that can inject into an unencrypted connection, can start writing files into your Downloads folder (with safe names, never replacing anything). Set `"autoZmodem": false` if you don't want that.
- **Typing is held back** during a transfer, so keys don't corrupt it.
- **Production hosts** are marked so you don't mistake them for test ones.

## Unloading

Untick *Telnet* in **Settings > Plugins** to unload it. If telnet sessions are open, Termi-nous asks first: *Telnet has 2 sessions open, which will close. Unload it?* Choosing *No* keeps it loaded. Choosing *Yes* closes those tabs (if they were all the tabs there were, a new default shell opens first), stops any transfer without telling the other side, and closes the connections. The *Telnet* tab, its commands, its Settings page and its windows go with it. Tick it again to bring them back.

A connection that is still looking up its host name when the plugin is unloaded keeps `telnet.dll` in memory until the lookup has finished; it shows nothing and calls nothing once closed.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| Message | Meaning and what to do |
|---|---|
| `[Could not connect to host: No connection could be made because the target machine actively refused it.]` | Nothing listens on that port. Check the port, and that the device's telnet server is on. |
| `[Could not connect to host: A connection attempt failed ...]` | No answer within 15 seconds: the host is off, unreachable, or a firewall drops the connection. |
| `[Could not connect to host: No such host is known.]` | The name can't be looked up. Check its spelling, or use the IP address. |
| `[Connection lost: ...]` | The network failed during the session. Open it again. |
| `[Connection closed by host]` | The server ended the session. |
| *Failed to start ...: That telnet host is no longer saved.* | It was renamed or removed since the session was saved (for example, in a workspace). |
| *Failed to start ...: The connection couldn't be started.* | Windows couldn't start the connection's thread. |
| *Telnet host X was skipped: ...* | A host in `settings.json` is invalid or its name is used twice; the message says why. Fix it in `settings.json`. |
| *The telnet hosts couldn't be saved: ...* | `settings.json` couldn't be written. The message gives the reason. |
| *Switch to a telnet session first.* | A *Telnet:* command was chosen while another kind of session was in use. |
| *This session has ended.* | The connection has closed, so no transfer can start. Open the session again. |
| *A file transfer is already running in this session.* | Wait for it, or cancel it. |
| *No file transfer is running.* | *Cancel the File Transfer* was chosen with nothing to cancel. |
| What you type shows twice | The server echoes without saying so. There is no setting to turn the plugin's echo off; it stops when the server says *WILL ECHO*. |
| What you type doesn't show | The server said it would echo but doesn't, as at a password prompt. |
| A full-screen program is the wrong size | The server didn't ask for the window size. Set it on the server, such as with `stty rows 40 cols 120`. |

Transfer endings (in red at the end of the transfer):

| Message | Meaning |
|---|---|
| *Cancelled.* | You cancelled it. |
| *The connection closed.* | The session ended during the transfer. |
| *The other side cancelled.* | The other program stopped the transfer. |
| *The other side didn't start receiving.* | An XMODEM or YMODEM send waited 60 seconds for the receiver. Start the receiver (`rx`, `rb`) first, or soon after. |
| *Nothing was sent.* | A receive waited for a sender that never started. |
| *The other side stopped answering.* / *The other side stopped sending.* | The other side went quiet partway. |
| *Too many damaged blocks.* | More than 10 bad XMODEM or YMODEM blocks in a row; often the server isn't undoing telnet's framing. Use ZMODEM. |
| *Blocks came out of order.* | The XMODEM or YMODEM sender skipped a block. |
| *Couldn't open name.* / *Couldn't create name.* | A file to send couldn't be read, or a received file couldn't be created in the folder (for XMODEM and YMODEM). Check the folder exists and can be written. A ZMODEM file that can't be created is skipped. |
| *The other side asked to run a command, which isn't allowed.* | See [Security](#security). |

## Limitations

- **Not encrypted,** and no TLS (telnets) option.
- **The plugin only answers options;** it never asks for one. A server that waits to be asked (to echo, say) gets local echo instead. There is no binary mode, no LINEMODE, no environment (NEW-ENVIRON) and no way to send Break, Are You There or Interrupt Process.
- **The terminal type is always `xterm-256color`.**
- **No transfers with other programs yet:** only Termi-nous's own protocols against each other have been tested (over telnet, to the test peer), not `sz`/`rz`, Tera Term or a device's boot loader.
- **Untested in the running program:** sending several files at once from the picker, and *Receive a File with XMODEM...*. Real programs using Kitty graphics over telnet are untested too.
- **The hex view** shows each batch of bytes as it arrived, so a line may hold fewer than 16 bytes.
- **No ZMODEM resume or overwrite:** a file received again is saved under a new name, never continued or replaced. File dates and modes aren't sent or kept.
- **Files over 4 GB** can't go by ZMODEM, whose positions are 32-bit.
- **XMODEM** can't tell `Ctrl+Z` bytes at the very end of a file from padding, so those are taken off. Choosing an existing file in its save box, and agreeing to replace it, replaces it.
- **Automatic ZMODEM** starts only when the start of the sender's first header arrives in one piece, which it normally does.
- **Kermit isn't supported.**

## For developers

### Source files

| File | Its job |
|---|---|
| [TelnetPlugin.cpp](../../plugins/telnet/TelnetPlugin.cpp) | The plugin table (`TnGetPlugin`): the *Telnet* section and its menu, a profile per host (`host:name`, with `TN_PROFILE_PRODUCTION` and the timezone), `OpenSession` and the session's `Write`/`Resize`/`Close`, the commands, the Settings page (`GetSettingsTab`, `RunSettingsAction`), reloading and saving `telnetHosts` (moving old `hosts` entries across), and `Unload`. Received data goes to the transfer runner first, then to the screen as text or hex; the client's notices and local echo go straight to the screen. |
| [Telnet.h](../../plugins/telnet/Telnet.h), [Telnet.cpp](../../plugins/telnet/Telnet.cpp) | `TelnetCodec`: the protocol (RFC 854), separating data from commands, answering ECHO, SGA, TERMINAL-TYPE and NAWS, encoding typed input, and the window size message. `TelnetClient`: the connection on a thread of its own (Winsock, non-blocking connect with a 15-second timeout, then an event loop), local echo, `WriteRaw` for transfers, and `Close`. The thread holds a reference to the DLL (released by `FreeLibraryAndExitThread`), and no callback runs once `Close` has returned. |
| [TelnetDialog.h](../../plugins/telnet/TelnetDialog.h), [TelnetDialog.cpp](../../plugins/telnet/TelnetDialog.cpp) | The *Telnet Hosts* list and the *Add/Edit Telnet Host* box, built from in-memory dialog templates (`DialogKit.h`); the timezone list comes from `CommonTimezones` in [../../src/Timezone.cpp](../../src/Timezone.cpp). |
| [TelnetHosts.h](../../plugins/telnet/TelnetHosts.h), [TelnetHosts.cpp](../../plugins/telnet/TelnetHosts.cpp) | `TelnetHost`; `ValidateTelnetHost`, `TelnetHostToJson`, `LoadTelnetHosts` (from `telnetHosts` and the old shared `hosts`, with warnings) and `WithoutTelnetHosts`. |
| [telnet.vcxproj](../../plugins/telnet/telnet.vcxproj) | The Visual Studio project; CMake builds the same as `plugin_telnet`, with the protocol and hosts in the static library `tn_telnet`. |
| [../transfer/FileTransfer.h](../../plugins/transfer/FileTransfer.h), [../transfer/FileTransfer.cpp](../../plugins/transfer/FileTransfer.cpp) | Shared with Serial (static library `tn_transfer`): XMODEM, XMODEM-1K and YMODEM senders and receivers, ZMODEM's reader, receiver and sender, `SafeFileName`, `FreePath`, CRC-16 and CRC-32, `HexLines`, auto-start detection, and `Runner`, which runs one transfer over a line on a 100 ms tick thread and draws the progress line. The protocols take bytes and time and hand back bytes, so they can be tested against each other without a line. |
| [../transfer/TransferCommands.h](../../plugins/transfer/TransferCommands.h) | Shared with Serial, header only: the eight transfer and hex commands and running them, the file pickers, and the `fileTransfers` settings (`ReceiveFolder`, `AutoZmodem`). |

### Tests

Unit tests in [../../tests/core_tests.cpp](../../tests/core_tests.cpp):

- `TestTelnetHosts`: loading `telnetHosts` and the old `hosts` list (the plugin's own list winning a name both have), a bad host skipped with a warning, `WithoutTelnetHosts`, the round trip through JSON, and port validation.
- `TestTelnetCodec`: data and commands separated, an escaped 255, a CR NUL, option answers (and no answer to what is already so), unknown options refused, the window size and terminal type only once agreed (and a size of 255 escaped), commands split across reads, an endless subnegotiation, and `Enter` encoded as CR LF.
- `TestTelnetSession`: a real connection to a server on this machine: echo left to the server, the window size sent and resent, *Connection closed* on its own line, closing the session closing the connection, a flood of output waiting for the window, closing while the reader waits, a refused connection, and closing at once while still connecting, 20 times.
- `TestFileTransfer`: the CRCs' check values, `SafeFileName`, `HexLines`, ZMODEM detection, each protocol against itself with time simulated (XMODEM with CRC and 1K blocks, a name never overwritten, the checksum fallback, YMODEM batches with an empty and a one-byte file, ZMODEM with CRC-32, a damaged byte and CRC-16), `rz`'s first header byte for byte, cancelling, and a receiver giving up.

Robustness and fuzzing ([../../tests/fuzz_targets.h](../../tests/fuzz_targets.h), run by `robustness_tests`, [../../tests/fuzz_main.cpp](../../tests/fuzz_main.cpp) and [../../tests/run_fuzz.py](../../tests/run_fuzz.py)): `telnet` (the codec fed arbitrary bytes), `transfers` (every receiver fed arbitrary bytes, plus the detectors, `SafeFileName` and `HexLines`), `transfer-sender` (every sender fed arbitrary answers), and `settings-more` (`LoadTelnetHosts` on arbitrary JSON).

[../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp) calls the plugin's table with null pointers and guarded buffers, and opens 43 telnet sessions against a local server that negotiates and floods them with output (`ServeTelnet`), closing them while connecting and while output arrives and leaving some for `Unload`; no callback may arrive after a session is closed, and no thread may be left running.

Test servers: [../../tests/xfer_peer.cpp](../../tests/xfer_peer.cpp) is a telnet server on loopback that sends files (`send-z`, `send-y`, `send-x`), receives them (`recv-z`, `recv-y`), sends text, or echoes, with telnet framing on its side. [../../tests/fake_telnetd.py](../../tests/fake_telnetd.py) is a small telnet server with bash behind it, run in WSL by [../../tests/wsl_test_servers.sh](../../tests/wsl_test_servers.sh).

Live: [../../tests/live_wsl_test.py](../../tests/live_wsl_test.py) opens a *Telnet* tab to `fake_telnetd.py` in Ubuntu and runs `vim` through a zoom, the window size going by NAWS. [../../tests/live_transfers_test.py](../../tests/live_transfers_test.py) checks `folder`, `autoZmodem` off, a 30 MB file, and the tab closed and the plugin unloaded during a transfer. Other transfers were run in the program against `xfer_peer` (a ZMODEM send received by itself, a YMODEM batch, the hex view, a receive cancelled with `Ctrl+C`, a transfer ended by the connection closing, and the three send commands); those runs are recorded in `progress.MD` (kept locally, not in the repository). [../../tests/live_scanner_test.py](../../tests/live_scanner_test.py) and [../../tests/live_all_hosts_test.py](../../tests/live_all_hosts_test.py) check telnet hosts in the host lookup list: added, listed, hidden, shown again and removed. [../../tests/live_errors_test.py](../../tests/live_errors_test.py) checks that a refused connection and a host that can't be saved are reported. What is still untested is listed in [../../remaining_tests.MD](../../remaining_tests.MD).

## License

Copyright © 2026 Luke Boland. The Telnet plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/telnet/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [SSH](ssh.md): the encrypted way, where the other side has it
- [Serial](serial.md): the same equipment by cable
- [TFTP Server](tftp.md): loading firmware and configurations
- [Network Scanner](scanner.md): finds computers on the network and adds them here
- [Network Map](netmap.md): opens a computer's telnet port here
- [Remote hosts and files](../remote.md): what the *Production* mark and a timezone do, all your hosts in one window, and sharing them with a team
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
