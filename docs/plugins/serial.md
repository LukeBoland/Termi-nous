# Serial

The Serial plugin opens sessions on the computer's serial ports: real COM ports, USB serial adapters and virtual ports. You save a configuration by name, with its speed, data bits, parity, stop bits, flow control, sending delays, local echo and what `Enter` sends. A configuration can use a fixed port, or ask which port to open each time. In a session you can send and receive files with XMODEM, YMODEM and ZMODEM, and show the bytes that arrive in hex.

New to it? Its [help](../../plugins/serial/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is the plugin `serial.dll`, listed as *Serial* in **Settings > Plugins**. It adds the *Serial* tab to the tab bar, the *Serial Ports* window, nine commands in the command palette, and a page of its own in Settings. Its configurations are kept under `serialPorts` in `settings.json`.

## Requirements

- Termi-nous with `serial.dll` in its `plugins` folder, loaded (ticked in **Settings > Plugins**).
- A serial port that Windows knows, with its driver installed. USB adapters (FTDI, CP210x, CH340 and so on) need the maker's driver if Windows doesn't have one. The port must not be open in another program: Windows lets only one program use a port at a time.
- For file transfers, a program on the other side that speaks the same protocol, such as `sz`/`rz` (lrzsz) on Linux, or a device's boot loader.

Nothing else needs to be installed.

## Using it

### Saving a configuration

Open the *Serial* tab's submenu and choose *Add a serial port...*, or choose *Serial Ports...* in the command palette and press *Add...*. Give it a name, choose the port (or *Ask each time*), set the line settings, and press *OK* in both windows. See [Windows and dialogs](#windows-and-dialogs) for each field.

The *Serial* tab lists each configuration as *Serial: name*. With none saved, the submenu says *No serial ports*.

### Opening a session

Choose a configuration in the *Serial* tab's submenu, or in the session launcher (`Ctrl+Shift+T`).

- **A fixed port** opens at once.
- **Ask each time:** the row has `...` after its name. Choosing it turns the submenu into a list of the computer's ports, such as *Open COM3 - USB Serial Device*, in number order (COM2 before COM10). The description is Device Manager's, where it has one. With no ports at all, the list says *Nothing to choose from*. The session is named after the configuration and the port, such as *Switch console - COM3*, and the port is kept with the workspace, so the session opens on the same port when Termi-nous starts again.

When the port opens, the session shows `[Connected to COM3 @ 115200 baud]` in cyan. If it can't open, a banner says *Failed to start ...* with the reason (see [Troubleshooting](#troubleshooting)).

### In the session

- **Typing** goes to the port as it is typed. `Enter` sends what the configuration's *Enter sends* says: CR, LF or CR LF. Other keys, and pasted text, are sent unchanged.
- **Local echo,** when turned on, shows what you type in the session as well as sending it. Use it for devices that don't echo.
- **Delays:** with a delay per character, the plugin pauses that long after each byte it sends. With a delay per line, it pauses that long (on top of the character delay) after each CR or LF. Sending happens in the background, so a long delay never holds up the window. The delays apply to file transfers too, so leave them at 0 for speed.
- **Flow control:** *RTS/CTS* and *DTR/DSR* use the handshake lines; *XON/XOFF* pauses and resumes in both directions with `Ctrl+S` and `Ctrl+Q`. With *None* (or *XON/XOFF*), DTR and RTS are turned on and left on.
- **The session ends** if the port goes away, such as an adapter being unplugged. Closing the tab closes the port.

The session has no window size to send, so resizing the pane changes nothing on the device.

### File transfers

In a serial session, the command palette's *Serial:* commands send and receive files. Only one transfer runs in a session at a time.

| Command | What it does |
|---|---|
| *Serial: Send Files with ZMODEM...* | Asks for one or more files, then sends them with ZMODEM. It first types `rz` and `Enter`, which starts the receiver on a Linux shell. |
| *Serial: Send Files with YMODEM...* | Asks for one or more files, then sends them as a YMODEM batch, with their names and sizes. |
| *Serial: Send a File with XMODEM...* | Asks for one file, then sends it with XMODEM-1K (1K blocks). |
| *Serial: Receive Files with ZMODEM* | Starts receiving with ZMODEM, into the folder for received files. |
| *Serial: Receive Files with YMODEM* | Starts receiving a YMODEM batch, into the folder for received files. |
| *Serial: Receive a File with XMODEM...* | Asks for a name to save under (*received.bin* to start with, in the folder for received files), then starts receiving with XMODEM. |
| *Serial: Cancel the File Transfer* | Cancels the transfer under way. |

The protocols:

- **ZMODEM** streams the file in 1K pieces, with CRC-32 if the receiver offers it and CRC-16 if not. When a piece arrives damaged, the receiver asks for the file again from that point, rather than from the start. When receiving, it offers CRC-32.
- **YMODEM** sends a batch of files with names and sizes, in 1K blocks (a last piece of 128 bytes or less goes in a 128-byte block). The receiver cuts the padding off using the size.
- **XMODEM** sends one file in 1K blocks (XMODEM-1K), with a CRC, or a checksum if the receiver asks for one. Receiving takes 128-byte and 1K blocks. It asks for a CRC first, and falls back to a checksum if the sender hasn't answered after four tries (about 12 seconds). XMODEM sends no name or size, so the name is the one you choose, and the padding (`Ctrl+Z` bytes) at the end of the last block is taken off.

**ZMODEM downloads start by themselves.** When the other side starts a ZMODEM send (such as `sz file` on Linux), receiving starts at once, into the folder for received files, without a command. Turn this off with `"autoZmodem": false` (see [Settings](#settings)).

**Where files go:** your Downloads folder, or the folder set in `fileTransfers.folder`. Only the name the other side gives is used, never a folder in it. Characters Windows doesn't allow are left out, and an existing file is never replaced: the new one becomes *name (2).ext*, *name (3).ext* and so on. The exception is XMODEM, which sends no name: its file is saved under the name chosen in the save box, which asks before replacing a file.

**While a file goes:**

- The session shows a progress line in cyan, such as `[ZMODEM: receiving] log.txt  120.0 KB of 300.0 KB (40%)  12.0 KB/s`, updated four times a second. Before the other side starts, it says what it is waiting for, and *Ctrl+C cancels.*
- Typing isn't sent to the port. `Ctrl+C`, or `Esc` on its own, cancels the transfer.
- At the end, a line in green (it worked) or red (it didn't) says how it ended, such as `[YMODEM: sending] Sent 3 files (1.2 MB).`
- Cancelling sends eight CAN characters and eight backspaces, which every one of these protocols takes as "stop".
- If the port closes, the transfer ends with *The port closed.*
- After a ZMODEM receive, the `OO` that the sender sends last is dropped rather than shown.

**Timeouts:**

- An XMODEM or YMODEM sender waits up to 60 seconds for the receiver to start, then resends a block after 10 seconds without an answer, up to 10 times.
- An XMODEM or YMODEM receiver asks the sender to start every 3 seconds, and gives up after about 30 seconds. Once a file is coming, it gives up after 10 bad blocks or quiet spells of 10 seconds in a row.
- A ZMODEM receiver asks every 5 seconds before a file starts, and every 10 seconds within a file, and gives up when six of those go unanswered. A ZMODEM sender repeats itself every 10 seconds without an answer, and gives up after six times.

### The hex view

*Serial: Show Received Bytes in Hex, or as Text* switches the session between the two. In hex, each batch of bytes that arrives is shown as lines of up to 16 bytes, each byte as two hex digits, with the printable characters beside them (others as `.`):

```
48 65 6C 6C 6F 0D 0A                             Hello..
```

A banner says which it is now: *Bytes received are shown in hex.* or *Bytes received are shown as text again.* It is off when a session opens, and isn't saved. File transfers aren't affected: their bytes go to the transfer, not the screen. With local echo on, what you type is shown in hex too.

## Windows and dialogs

### Serial Ports

Opened by *Serial Ports...* in the command palette, *Manage Serial Presets...* on the plugin's Settings page, or the *Settings...* button in **Settings > Plugins**. *Add a serial port...* in the tab's submenu, and *Add Preset...* on the Settings page, open it with the *Add Serial Port* box already showing.

- *Saved serial ports:* the list, with columns *Name*, *Port* (*Ask each time* when it has no fixed port) and *Settings* (shorthand such as `115200 8N1`).
- *Add...* opens *Add Serial Port*.
- *Edit...* (or a double-click on a row) opens *Edit Serial Port* for the selected one.
- *Remove* (or `Delete`) removes the selected one, without asking.
- The note at the bottom: *Without a fixed port, you choose one each time you open a session.*
- *OK* saves the list to `settings.json`; *Cancel* forgets everything changed in the window, including additions and removals.

*Edit...* and *Remove* are greyed out until a row is selected.

### Add Serial Port and Edit Serial Port

| Field | What it is |
|---|---|
| *Name:* | The configuration's name, shown in the tab as *Serial: name*. Required, up to 100 characters, no control characters, and not the same as another's. |
| *Port:* | *Ask each time*, or a port. The list shows the computer's ports with their descriptions, such as *COM3 - USB Serial Device*. You can also type a port name, such as `COM7`, for a port that isn't plugged in now; it is saved in capitals, without the description. |
| *Speed (baud):* | Choose 300, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800 or 921600, or type another speed from 1 to 20000000. Whether the speed works depends on the port's driver. |
| *Data bits:* | 5, 6, 7 or 8. |
| *Parity:* | *None*, *Odd*, *Even*, *Mark* or *Space*. |
| *Stop bits:* | 1, 1.5 or 2. |
| *Flow control:* | *None*, *XON/XOFF*, *RTS/CTS* or *DTR/DSR*. |
| *Enter sends:* | *CR*, *LF* or *CR LF*. |
| *Delay per character:* | Milliseconds to wait after each byte sent, 0 to 1000. |
| *ms, per line:* | Milliseconds to wait after each CR or LF sent, 0 to 10000. |
| *Show what is typed (local echo)* | Shows what you type in the session too. |

*OK* checks the fields and says what is wrong in a message box, such as *There must be 5 to 8 data bits.* or *There is already a serial port called "Lab".*, leaving the box open. The changes are saved only when you press *OK* in the *Serial Ports* window as well.

### Choosing files

The send commands open Windows' file picker, titled *Files to send* (several can be chosen) or *File to send* (XMODEM, one). *Receive a File with XMODEM...* opens Windows' save box, titled *Save the file received as*. Cancelling any of them starts nothing.

## Commands and shortcuts

None of the commands has a default shortcut. Give them one in `keybindings` in `settings.json`, by their action names, which start with `serial.`. You can also do it under **Settings > Shortcuts**.

| Command palette | Action name | What it does |
|---|---|---|
| *Serial Ports...* | `serial.ports` | Opens the *Serial Ports* window. |
| *Serial: Send Files with ZMODEM...* | `serial.sendZ` | Sends files with ZMODEM. |
| *Serial: Send Files with YMODEM...* | `serial.sendY` | Sends files with YMODEM. |
| *Serial: Send a File with XMODEM...* | `serial.sendX` | Sends a file with XMODEM-1K. |
| *Serial: Receive Files with ZMODEM* | `serial.recvZ` | Receives with ZMODEM. |
| *Serial: Receive Files with YMODEM* | `serial.recvY` | Receives with YMODEM. |
| *Serial: Receive a File with XMODEM...* | `serial.recvX` | Asks for a name, then receives with XMODEM. |
| *Serial: Cancel the File Transfer* | `serial.cancelTransfer` | Cancels the transfer under way, or says *No file transfer is running.* |
| *Serial: Show Received Bytes in Hex, or as Text* | `serial.hex` | Switches the hex view on or off for this session. |

All but *Serial Ports...* act on the serial session in use. In any other kind of session they say *Switch to a serial session first.*

The *Serial* tab's submenu opens with `Ctrl+Alt+F1` to `F12`, by the tab's place in the bar. Besides the saved configurations and the open serial sessions, it has:

- *Add a serial port...*: the *Serial Ports* window, with *Add Serial Port* open.
- *Ports in Device Manager...* (marked *Windows*): opens Device Manager, where the ports are listed under *Ports (COM & LPT)*, with their drivers and COM numbers.

## Settings

### `serialPorts`

An array in `settings.json` (`%APPDATA%\Termi-nous\settings.json`), one object a configuration. The *Serial Ports* window writes it; you can also write it by hand and choose *Reload settings.json* in the command palette.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `name` | string | (required) | The configuration's name. Up to 100 characters, no control characters, unique. |
| `port` | string | none: ask each time | The port, such as `"COM3"`. Letters, digits, `_` and `-` only, up to 32 characters. Leave it out to choose a port each time. |
| `baudRate` | number | `115200` | Speed in baud, 1 to 20000000. |
| `dataBits` | number | `8` | 5 to 8. |
| `parity` | string | `"none"` | `"none"`, `"odd"`, `"even"`, `"mark"` or `"space"` (any case). |
| `stopBits` | string or number | `"1"` | `"1"`, `"1.5"` or `"2"`. The numbers `1`, `1.5` and `2` are taken too. |
| `flowControl` | string | `"none"` | `"none"`, `"xonxoff"`, `"rtscts"` or `"dtrdsr"` (any case). |
| `charDelayMs` | number | `0` | Pause after each byte sent, 0 to 1000 ms. |
| `lineDelayMs` | number | `0` | Pause after each CR or LF sent, 0 to 10000 ms. |
| `localEcho` | boolean | `false` | Show what is typed. |
| `newline` | string | `"cr"` | What `Enter` sends: `"cr"`, `"lf"` or `"crlf"` (any case). |

A configuration that breaks these rules, or has the same name as one before it, is left out. A banner says so, for the first one, such as *Serial port Lab was skipped: There must be 5 to 8 data bits.*

```jsonc
"serialPorts": [
  { "name": "Switch console", "baudRate": 9600 },
  { "name": "Router", "port": "COM3", "baudRate": 115200, "dataBits": 8, "parity": "none", "stopBits": "1",
    "flowControl": "rtscts", "charDelayMs": 0, "lineDelayMs": 50, "localEcho": false, "newline": "cr" }
]
```

**From earlier versions:** profiles in `profiles` with `"type": "serial"` and a `serial` object holding these fields are read too, named as the profile is, less any *Serial: * at the front (hidden ones are skipped; one without a `port` uses `COM1`). The next save from the *Serial Ports* window moves them into `serialPorts` and takes them out of `profiles`.

Configurations can also come from [shared connection books](../remote.md), which merge their `serialPorts` into yours. They aren't part of the host lookup list or *All Hosts...*, as they have no address.

Serial configurations have no production warning and no remote timezone.

### `fileTransfers`

Shared with the Telnet plugin. Both fields are optional.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `folder` | string | your Downloads folder | Where received files go. |
| `autoZmodem` | boolean | `true` | Start receiving by itself when the other side starts a ZMODEM send. |

```jsonc
"fileTransfers": {
  "folder": "D:\\Received",
  "autoZmodem": false
}
```

A change to `autoZmodem` or `folder` reaches open sessions when settings are reloaded. The receive commands read `folder` each time they start.

### Its page in Settings

The *Serial* page, among the plugin pages on the left of the Settings dialog, says *Saved serial COM port presets with speed, framing, flow control, and X/Y/ZMODEM file transfers.* and *Presets are stored under "serialPorts" in settings.json.*

| Row | Value |
|---|---|
| *Saved serial presets* | How many configurations are saved. |
| *Preset: name* (one each) | The port, or *Ask port*, and the shorthand, such as `COM3  115200 8N1`. |

| Button | What it does |
|---|---|
| *Manage Serial Presets...* | Opens the *Serial Ports* window. |
| *Add Preset...* | Opens the *Serial Ports* window with *Add Serial Port* open. |

## Files and programs

- **Reads and writes** `serialPorts` (and, once, `profiles`) in `settings.json`, and reads `fileTransfers`. It changes no other setting.
- **Reads** the list of ports from the registry (`HKEY_LOCAL_MACHINE\HARDWARE\DEVICEMAP\SERIALCOMM`), which includes virtual ports, and their descriptions from Device Manager's *Ports* class.
- **Opens** the port chosen, as `\\.\COM3` and so on, for its own use only.
- **Reads** the files you choose to send, and **writes** received files to the folder for them (Downloads, or `fileTransfers.folder`).
- **Starts** Device Manager (`devmgmt.msc`) from *Ports in Device Manager...*.
- Termi-nous keeps the port chosen for an *Ask each time* session in `workspace.json`, with the rest of the open tabs.

## Security

- **Port names are checked:** only letters, digits, `_` and `-`, up to 32 characters. A `port` in `settings.json` can't name a file or another kind of device.
- **Names from the other side can't escape the folder:** a received file keeps only the last part of its name. Characters Windows forbids and control characters are dropped, trailing dots and spaces are removed, names are cut to 200 characters, Windows' reserved names (`CON`, `NUL`, `COM1` and so on) get a `_` in front, and an empty name becomes *received.bin*. Nothing is ever written over an existing file.
- **ZMODEM commands are refused:** a sender that asks the receiver to run a command (ZCOMMAND) is cancelled with *The other side asked to run a command, which isn't allowed.*
- **Automatic ZMODEM receiving** means that whatever is on the other end of the line can start writing files into your Downloads folder (with safe names, never replacing anything). Set `"autoZmodem": false` if you don't want that.
- **Typing is held back** during a transfer, so keys don't corrupt it.
- **Local echo shows passwords too.** With it on, a password you type, or that a password manager types for you, is shown in the session like any other typing.
- The transfer code and the configuration reader are fuzz-tested (see [For developers](#for-developers)).

## Unloading

Untick *Serial* in **Settings > Plugins** to unload it. If serial sessions are open, Termi-nous asks first: *Serial has 2 sessions open, which will close. Unload it?* Choosing *No* keeps it loaded. Choosing *Yes* closes those tabs (if they were all the tabs there were, a new default shell opens first), stops any transfer without telling the other side, and closes the ports. The *Serial* tab, its commands, its Settings page and its windows go with it. Tick it again to bring them back.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| Message | Meaning and what to do |
|---|---|
| *Failed to start ...: Failed to open COM3: Access is denied.* | Another program has the port open (a terminal, a flashing tool, a modem manager), or another Termi-nous session does. Close it there. |
| *Failed to start ...: Failed to open COM3: The system cannot find the file specified.* | There is no such port now: the adapter is unplugged, or its number changed. Check *Ports in Device Manager...*. |
| *Failed to start ...: COM3 didn't accept these settings (...): ...* | The driver refused the settings, usually a speed or framing it doesn't support. |
| *Failed to start ...: COM3 didn't answer as a serial port should: ...* or *COM3 didn't accept time limits: ...* | The driver didn't answer as a serial port should. Try unplugging and plugging in the adapter. |
| `[COM3 stopped: ... Was the device unplugged?]` | The device went away while the session was open. Plug it in again, then start the session again. |
| *Failed to start ...: Choose a port to open.* | An *Ask each time* configuration was opened without a valid port. |
| *Failed to start ...: That serial configuration is no longer saved.* | It was renamed or removed since the session was saved (for example, in a workspace). |
| *Nothing to choose from* | Windows lists no serial ports. Plug the adapter in, or install its driver. |
| *Serial port X was skipped: ...* / *Serial profile X was skipped: ...* | A configuration in `settings.json` is invalid or its name is used twice; the message says why. Fix it in `settings.json`. |
| *The serial ports couldn't be saved: ...* | `settings.json` couldn't be written. The message gives the reason. |
| *Windows couldn't open Device Manager* | `devmgmt.msc` didn't start. |
| *Switch to a serial session first.* | A *Serial:* command was chosen while another kind of session was in use. |
| *This session has ended.* | The port has closed, so no transfer can start. Open the session again. |
| *A file transfer is already running in this session.* | Wait for it, or cancel it. |
| *No file transfer is running.* | *Cancel the File Transfer* was chosen with nothing to cancel. |
| Garbled text | The speed, data bits, parity or stop bits don't match the device's. |
| Nothing arrives, or output stops | Check the flow control: *RTS/CTS* or *DTR/DSR* waits for lines the cable may not wire. Try *None*. |
| Lines overwrite each other, or are double-spaced | Change *Enter sends*, or the device's own line ending. |

Transfer endings (in red at the end of the transfer):

| Message | Meaning |
|---|---|
| *Cancelled.* | You cancelled it. |
| *The port closed.* | The session ended during the transfer. |
| *The other side cancelled.* | The other program stopped the transfer. |
| *The other side didn't start receiving.* | An XMODEM or YMODEM send waited 60 seconds for the receiver. Start the receiver (`rx`, `rb`) first, or soon after. |
| *Nothing was sent.* | A receive waited for a sender that never started. |
| *The other side stopped answering.* / *The other side stopped sending.* | The other side went quiet partway. Check the line and flow control. |
| *Too many damaged blocks.* | More than 10 bad XMODEM or YMODEM blocks in a row. Check the speed and the cable, or try a lower speed. |
| *Blocks came out of order.* | The XMODEM or YMODEM sender skipped a block. |
| *Couldn't open name.* / *Couldn't create name.* | A file to send couldn't be read, or a received file couldn't be created in the folder (for XMODEM and YMODEM). Check the folder exists and can be written. A ZMODEM file that can't be created is skipped. |
| *The other side asked to run a command, which isn't allowed.* | See [Security](#security). |

## Limitations

- **No device has been tested.** The dev PC has no COM port, so sessions on a real port, flow control, the delays, local echo, transfers over a real line (with RTS/CTS and XON/XOFF) and the hex view of a device's output are untested. Only the configurations, their checks and errors have been tried, and the transfer protocols over telnet.
- **No transfers with other programs yet:** only Termi-nous's own protocols against each other have been tested, not `sz`/`rz`, Tera Term or a boot loader.
- **Untested in the running program:** sending several files at once from the picker, *Receive a File with XMODEM...*, unloading or closing the tab during a transfer (over telnet both are tested), closing serial sessions under load (their reader thread is stopped before the port is closed, untried on a port), Sixel images from a serial session, and a serial session's text reflowed when the pane is resized. *Ports in Device Manager...* opened Device Manager in one run but couldn't be checked again.
- **No BREAK, and no manual DTR or RTS:** there is no command to send a serial break or to raise and lower the control lines.
- **Local echo shows the keys as typed,** except that `Enter` is shown as a new line (CR LF) whatever *Enter sends* is. Local echo also goes through the hex view when it is on.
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
| [SerialPlugin.cpp](../../plugins/serial/SerialPlugin.cpp) | The plugin table (`TnGetPlugin`): the *Serial* section and its menu, a profile per configuration (`preset:name`, with `TN_PROFILE_CHOOSE_VARIANT` when there's no port), `Variants` listing the ports, `OpenSession` and the session's `Write`/`Close`, the commands, the Settings page (`GetSettingsTab`, `RunSettingsAction`), reloading and saving `serialPorts` (moving old `profiles` across), and `Unload`. Received bytes go to the transfer runner first, then to the screen as text or hex. |
| [SerialConfig.h](../../plugins/serial/SerialConfig.h), [SerialConfig.cpp](../../plugins/serial/SerialConfig.cpp) | `SerialSettings` and `SerialPreset`; `IsPortName`, `ValidateSerial`, reading and writing JSON, `DescribeSerial` (`9600 8N1`), and `LoadSerialPresets` (from `serialPorts` and old `type: serial` profiles, with warnings). |
| [SerialDialog.h](../../plugins/serial/SerialDialog.h), [SerialDialog.cpp](../../plugins/serial/SerialDialog.cpp) | The *Serial Ports* list and the *Add/Edit Serial Port* box, built from in-memory dialog templates (`DialogKit.h`). |
| [SerialPorts.h](../../plugins/serial/SerialPorts.h), [SerialPorts.cpp](../../plugins/serial/SerialPorts.cpp) | `EnumerateSerialPorts`: the registry's `SERIALCOMM` list, with descriptions from SetupAPI, sorted numerically. |
| [SerialSession.h](../../plugins/serial/SerialSession.h), [SerialSession.cpp](../../plugins/serial/SerialSession.cpp) | A session on a port: opening it with `CreateFileW`, setting the `DCB` (speed, framing, flow control) and timeouts, a reader thread, sending through `PacedWriter` ([../../src/PacedWriter.cpp](../../src/PacedWriter.cpp)) for the delays, local echo and the newline. `Close` stops the reader before closing the handle. |
| [serial.vcxproj](../../plugins/serial/serial.vcxproj) | The Visual Studio project; CMake builds the same as `plugin_serial`, with the port code in the static library `tn_serial`. |
| [../transfer/FileTransfer.h](../../plugins/transfer/FileTransfer.h), [../transfer/FileTransfer.cpp](../../plugins/transfer/FileTransfer.cpp) | Shared with Telnet (static library `tn_transfer`): XMODEM, XMODEM-1K and YMODEM senders and receivers, ZMODEM's reader, receiver and sender, `SafeFileName`, `FreePath`, CRC-16 and CRC-32, `HexLines`, auto-start detection, and `Runner`, which runs one transfer over a line on a 100 ms tick thread and draws the progress line. The protocols take bytes and time and hand back bytes, so they can be tested against each other without a line. |
| [../transfer/TransferCommands.h](../../plugins/transfer/TransferCommands.h) | Shared with Telnet, header only: the eight transfer and hex commands and running them, the file pickers, and the `fileTransfers` settings (`ReceiveFolder`, `AutoZmodem`). |

### Tests

Unit tests in [../../tests/core_tests.cpp](../../tests/core_tests.cpp):

- `TestSerialPresets`: validation of every field (bad names, port names such as `..\x` and `COM3:`, speeds, data bits, parity, stop bits, flow control, newline, delays), `DescribeSerial`, loading `serialPorts` and old serial profiles with warnings, the round trip through JSON, and the chosen port kept in the workspace.
- `TestPacedWriter`: sending without delays, the character and line pauses kept without holding up the caller, stopping in the middle of a long pause, and a stuck sink cancelled.
- `TestFileTransfer`: the CRCs' check values, `SafeFileName`, `HexLines`, ZMODEM detection, each protocol against itself with time simulated (XMODEM with CRC and 1K blocks, a name never overwritten, the checksum fallback, YMODEM batches with an empty and a one-byte file, ZMODEM with CRC-32, a damaged byte and CRC-16), `rz`'s first header byte for byte, cancelling, and a receiver giving up.

Robustness and fuzzing ([../../tests/fuzz_targets.h](../../tests/fuzz_targets.h), run by `robustness_tests`, [../../tests/fuzz_main.cpp](../../tests/fuzz_main.cpp) and [../../tests/run_fuzz.py](../../tests/run_fuzz.py)): `transfers` (every receiver fed arbitrary bytes, plus the detectors, `SafeFileName` and `HexLines`), `transfer-sender` (every sender fed arbitrary answers), and `settings-more` (`LoadSerialPresets` on arbitrary JSON).

[../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp) calls the plugin's table with null pointers and guarded buffers, and checks it loads and unloads cleanly. Closing serial sessions under load isn't covered, as it needs a port.

Live: [../../tests/live_connection_book_test.py](../../tests/live_connection_book_test.py) checks a `serialPorts` entry synced from a connection book, and [../../tests/live_wsl_test.py](../../tests/live_wsl_test.py) opens the *Serial* tab's *Ports in Device Manager...* row and checks Device Manager appears (skipped when Device Manager is already open). The transfer protocols were tried in the running program over telnet against [../../tests/xfer_peer.cpp](../../tests/xfer_peer.cpp), with `folder` and `autoZmodem` set too ([../../tests/live_transfers_test.py](../../tests/live_transfers_test.py); see the Telnet plugin's [reference](telnet.md)). What is still untested is listed in [../../remaining_tests.MD](../../remaining_tests.MD).

## License

Copyright © 2026 Luke Boland. The Serial plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/serial/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [Telnet](telnet.md): the same file transfers, over a network
- [TFTP Server](tftp.md): loading firmware over the network
- [Remote hosts and files](../remote.md): sharing saved configurations with a team in a connection book
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
