# TFTP Server

The TFTP Server plugin serves a folder over TFTP, for switches, routers, phones and other devices that load firmware and configurations that way, or save them back. Devices can download files from the folder, and, if you let them, upload files into it.

New to it? Its [help](../../plugins/tftp/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is `tftp.dll`, in the `plugins` folder, and shows as **TFTP Server** in **Settings > Plugins**. It adds *TFTP Server...* and *Stop TFTP Server* to the command palette, a **TFTP Server** tab to the Settings dialog, and, while the server runs, a green **TFTP** mark at the end of the tab bar. Everything is set up in the *TFTP Server* window.

## Requirements

- **Nothing to install:** the server is built in.
- **IPv4:** the server listens on IPv4 addresses only.
- **Windows Firewall** must let devices on other computers reach it. The window's *Allow through Windows Firewall...* button adds a rule, with administrator approval. Devices on this computer (`127.0.0.1`) don't need it.

## Using it

1. Choose *TFTP Server...* in the command palette (`Ctrl+Shift+P`), or *Open TFTP Server...* on the **TFTP Server** page of Settings.
2. Check the *Folder*. It starts as `%USERPROFILE%\TFTP`. *Browse...* chooses another, and *Open* shows it in Explorer.
3. Choose where to listen in *Listen on*, and the *Port*: TFTP's own is 69.
4. Choose whether devices may upload, and whether uploads may replace files that are already there.
5. Click *Start*. If the folder doesn't exist, Termi-nous asks *The folder &lt;folder&gt; doesn't exist. Make it?* first.
6. If devices on other computers are to reach it, click *Allow through Windows Firewall...* once. See [The firewall rule](#the-firewall-rule).
7. On the device, give this computer's address and the file's name, relative to the folder, such as `firmware/switch.bin` or `/firmware/switch.bin`.

The settings are saved when the server starts, and when you close the window without starting it (if the port is valid and there is a folder). While it runs, they are greyed out: *Stop* it to change them.

### While it runs

- **The mark:** a green **TFTP** mark sits at the end of the tab bar. Click it to open the window.
- **The window** lists each transfer as it happens. You can close it: the server carries on.
- **Banners:** while the window is closed or minimised, a banner says when each transfer ends, for 6 seconds: *TFTP: sent &lt;file&gt; to &lt;device&gt;*, *TFTP: received &lt;file&gt; from &lt;device&gt;*, or *TFTP: &lt;file&gt; for &lt;device&gt; failed. &lt;why&gt;*.
- **Stopping:** *Stop* in the window, *Stop TFTP Server* in the command palette, or *Stop Server* on the Settings page. The last two show *Stopped the TFTP server*. Stopping ends any transfer under way, which is marked *Failed: The server was stopped.*

The server doesn't start by itself: start it each time Termi-nous starts. It stops when Termi-nous closes.

### Downloads (to the device)

- **Modes:** binary (`octet`) and text (`netascii`). In `netascii`, line ends are sent as CR LF, as TFTP asks.
- **Options:** larger blocks (`blksize`), the transfer size (`tsize`), the timeout (`timeout`) and window size (`windowsize`) are agreed with devices that ask for them, which makes big images much quicker. See [Limits](#limits).
- **Resending:** if a device doesn't acknowledge in time (3 seconds, or the timeout it asked for), the server sends again, up to 5 times, then gives up with *The device stopped answering.*

### Uploads (from the device)

- **Off or on:** with *Let devices upload files to the folder* unticked, uploads are refused, and the device is told *Uploads to this server are turned off*.
- **Replacing:** by default an upload can't replace a file that is already there: the device is told *File already exists*. Tick *Let uploads replace files that are already there* to allow it. A folder is never replaced.
- **Subfolders** must exist already: an upload into a folder that isn't there is refused with *No such folder*.
- **Safely written:** an upload is written next to the file it is for, as `<name>.tftp-<number>`, and only takes its real name once it has all arrived. One that fails or is stopped is deleted, so it never leaves half a file in place of a whole one.
- **Text uploads** (`netascii`) keep CR LF line ends, as Windows uses them.

## Windows and dialogs

### The TFTP Server window

Titled *TFTP Server*. It stays on top of other windows, as the terminal panel does, and opens in the middle of the monitor Termi-nous is on. It can be minimised, but not resized. Opening it again while it is open brings it to the front.

| Part | What it does |
|---|---|
| *Folder* | The folder to serve. Devices can download what is in it (and its subfolders), and uploads go into it. Spaces and `\` at its end are trimmed. |
| *Browse...* | Chooses the folder in Windows' folder box, *Folder to serve over TFTP*. |
| *Open* | Opens the folder in Explorer. |
| *Listen on* | *0.0.0.0  (All networks)*, *127.0.0.1  (This computer only)*, or one of this computer's IPv4 addresses, with the name of its network connection. A saved address the computer doesn't have now is kept in the list as *&lt;address&gt;  (not on this computer now)*. |
| *Port* | 1 to 65535. TFTP's own is 69. |
| *Let devices upload files to the folder* | Allows uploads. |
| *Let uploads replace files that are already there* | Allows uploads to replace files. |
| *Start* / *Stop* | Starts the server with the settings shown, or stops it. |
| *Allow through Windows Firewall...* | Adds the firewall rule for the port in the window, after asking. Once that rule is there, it reads *Remove the Firewall rule...*, which removes it, after asking. The window looks for the rule again when you leave the *Port* box. |
| Status line | *Serving &lt;folder&gt; on &lt;address&gt;:&lt;port&gt;* (with *, all networks* for 0.0.0.0), then *Devices can download and upload.* or *Devices can only download.*, and how many transfers are running. Stopped, it reads *Stopped.*, or why the server couldn't start. |
| Transfers list | Newest first: *Time* (when it started), *Device* (its address and port), *File* (as the device asked for it), *Direction* (*To device* or *From device*), *Progress* (a percentage when the size is known, or how much so far), and *Result* (*Running*, *Done*, or *Failed:* and why). |
| *Clear finished* | Removes the finished transfers from the list. |
| *Help* | Opens the plugin's help: at its settings if the folder or port is what is wrong, otherwise at what to do when something goes wrong. |
| *Close* | Closes the window. The server carries on. |

`Esc` closes the window too.

### Boxes

- *The folder &lt;folder&gt; doesn't exist. Make it?* (*Yes* or *No*), when starting.
- The firewall box: see [The firewall rule](#the-firewall-rule).
- *The rule wasn't added. Windows may not have given approval.*, if the rule isn't there afterwards.

All are titled *TFTP Server*.

## Commands and shortcuts

| Command | Where | Action name | Default shortcut |
|---|---|---|---|
| *TFTP Server...* | Command palette | `tftp.open` | None |
| *Stop TFTP Server* | Command palette | `tftp.stop` | None |
| *Open TFTP Server...* | **Settings > TFTP Server** | | |
| *Stop Server* | **Settings > TFTP Server**, while it runs | | |
| The **TFTP** mark | The end of the tab bar, while it runs | | Click to open the window |

You can give `tftp.open` and `tftp.stop` shortcuts in `keybindings` in `settings.json`. You can also do it under **Settings > Shortcuts**. *Stop TFTP Server* does nothing when the server isn't running.

## Settings

### settings.json

The settings are kept under `tftp` in `%APPDATA%\Termi-nous\settings.json`. The window writes them each time the server starts. It also writes them when you close it with the server stopped, if you changed something, the port is from 1 to 65535 and the folder isn't empty.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `folder` | string | empty: the window offers `%USERPROFILE%\TFTP` | The folder to serve |
| `address` | string | `"0.0.0.0"` | The IPv4 address to listen on: `0.0.0.0` for all networks, `127.0.0.1` for this computer only, or one of this computer's addresses |
| `port` | number | `69` | The port to listen on. A number outside 1 to 65535 is read as 69 |
| `allowUploads` | boolean | `true` | Lets devices upload files |
| `allowOverwrite` | boolean | `false` | Lets uploads replace files that are already there |

```json
"tftp": {
    "folder": "C:\\Users\\me\\TFTP",
    "address": "0.0.0.0",
    "port": 69,
    "allowUploads": true,
    "allowOverwrite": false
}
```

The window reads these each time it opens. If you edit them by hand while it is open, close it and open it again.

### The TFTP Server page in Settings

**Settings > TFTP Server**: *Built-in TFTP server for serving firmware images and saving network device configurations.*

| Row | Shows |
|---|---|
| *Server state* | *Running* or *Stopped* |
| *Root folder* | The saved folder, or *(not set)* |
| *Listen address* | The saved address and port, such as `0.0.0.0:69` |
| *Allow uploads (WRQ)* | *Yes*, or *No (read-only)* |
| *Allow overwrite* | *Yes* or *No* |

The rows show what is saved in `settings.json`, which can differ from what a running server started with if you edit the file by hand.

| Button | Does |
|---|---|
| *Open TFTP Server...* | Opens the window |
| *Stop Server* | Stops the server. Shown only while it runs |

## Files and programs

- **Reads and writes** `tftp` in `%APPDATA%\Termi-nous\settings.json`.
- **Serves** files from the folder chosen, and its subfolders.
- **Writes** uploads into the folder, first as `<name>.tftp-<number>` next to the file they are for.
- **Makes** the folder, if you say yes when starting.
- **Runs** `netsh.exe advfirewall firewall show rule name="Termi-nous TFTP server (UDP <port>)"`, hidden, when the window opens and when you leave the *Port* box, to see whether the firewall rule is there.
- **Runs** `netsh.exe advfirewall firewall add rule ...` or `delete rule ...` as administrator (through `cmd.exe`, so that one approval covers removing the earlier versions' rule too), only when you click the firewall button and say yes.
- **Keeps** the list of transfers in memory only, up to the last 200. There is no log file.

## Security

- **Devices can't reach anything outside the folder.** A name with `.` or `..` in it is refused, as are drive letters (`c:`), streams (`file:hidden`), device names (`con`, `nul`, `lpt1`), and names with characters Windows doesn't allow or a trailing dot or space. A link or junction inside the folder that leads out of it is refused too. The device is told *Only files in the TFTP folder can be used.*, or that the name isn't one Windows can use.
- **TFTP has no passwords.** Anyone who can reach the port can download any file in the folder, and upload into it if uploads are on. Serve only what devices need, turn uploads off when they aren't needed, and choose *This computer only* or one network rather than *All networks* when you can.
- **Uploads don't replace files** unless you allow it, and never replace a folder.
- **Each transfer has a port of its own**, and only takes packets from the device that started it.
- **Only Termi-nous listens on the port** while it runs, so another program can't take over its requests.
- **The firewall rule** is for private and work (domain) networks only, not public ones such as cafés, and lets Termi-nous receive UDP on the server's port only. A transfer's own port needs no rule: Windows Firewall lets in the device's answers to what the server sent from it. *Remove the Firewall rule...* takes the rule away again. Versions before this one added a broader rule, named `Termi-nous TFTP server`, for UDP on any port; adding or removing a rule from the window removes that one too.
- **Limits:** no more than 64 transfers at once (more are told *Too many transfers at once; try again soon*), and text (`netascii`) transfers no bigger than 64 MB, as they are held in memory.

### The firewall rule

*Allow through Windows Firewall...* asks first:

> Devices on other computers can only reach the TFTP server if Windows Firewall lets them.
>
> This adds a rule letting Termi-nous receive UDP on port 69 only, on private and work (domain) networks, not on public ones such as cafés. Windows asks for administrator approval.
>
> Add the rule?

(with the port in the window). Saying yes runs `netsh` as administrator, which Windows asks you to approve. It adds an inbound rule named `Termi-nous TFTP server (UDP <port>)`, allowing UDP on that port to the Termi-nous program, as it is installed on this computer, on private and domain networks. Termi-nous waits up to 30 seconds for it, then checks that the rule is there. A rule is for one port: after changing the port, the button offers to add a rule for the new one.

## Unloading

Untick **TFTP Server** in **Settings > Plugins** to unload it. Unloading closes the window, stops the server and frees its port. Its commands, mark and Settings page go.

While a transfer is running, unloading is refused: *1 transfer is still running. Wait for it to finish, or stop the server first.* (or *N transfers are still running...*). Stopping the server ends them, and then it unloads.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

### Starting

| Message | What it means, and what to do |
|---|---|
| *The port must be between 1 and 65535. TFTP's own is 69.* | The *Port* is empty or out of range. |
| *Choose the folder to serve.* | The *Folder* is empty. |
| *The folder to serve doesn't exist. Choose one that does.* | The folder wasn't there and wasn't made, such as when you said no to making it. |
| *Port &lt;port&gt; is already in use, probably by another TFTP server. Stop that one, or use another port.* | Another program has the port, such as another TFTP server. Stop it, or choose another port, and set the device to match. |
| *This computer doesn't have the address &lt;address&gt;.* | The network chosen in *Listen on* isn't connected now. Choose another. |
| *&lt;address&gt; isn't an IPv4 address.* | The `address` in `settings.json` isn't one. Choose one in *Listen on*. |
| *Couldn't listen on port &lt;port&gt; (error &lt;code&gt;).*, *Couldn't make a network socket.* | Windows refused for another reason. |

### Transfers

These show in the *Result* column (after *Failed:*) and in the banners. Most are also sent to the device as a TFTP error.

| Message | What it means, and what to do |
|---|---|
| *File not found* | No such file in the folder. Check the name, and its case on the device's side. |
| *Only files in the TFTP folder can be used.* | The name leads outside the folder, through `..` or a link. |
| *"&lt;name&gt;" isn't a name Windows can use.* | The name has a drive letter, a `:`, a character Windows doesn't allow, a trailing dot or space, or is a device name such as `con`. |
| *The file name isn't text Windows can use (it must be UTF-8).* | The device sent a name in another character set. |
| *No file name was given.* | The device asked for only `/`. |
| *Only octet and netascii modes are supported* | The device asked for `mail` or another mode. |
| *Uploads to this server are turned off* | Tick *Let devices upload files to the folder*, then *Stop* and *Start*. |
| *File already exists* | Tick *Let uploads replace files that are already there*, or remove the file. |
| *That isn't a file* | An upload is for the name of a folder. |
| *No such folder* | An upload is into a subfolder that isn't there. Make it first. |
| *The file can't be read*, *The file can't be written* | Windows refused, such as for a file in use or without permission. |
| *The file couldn't be written; the disk may be full.* | Writing an upload failed. |
| *The file couldn't be put in place: ...* | The finished upload couldn't take the file's name, such as when the old file is in use. |
| *Too big to send as netascii; use octet*, *Too big to receive as netascii.* | Text transfers are limited to 64 MB. Use binary (`octet`). |
| *The device stopped answering.*, *The device stopped sending.* | Nothing came back for 6 timeouts in a row. Check the network, and the firewall rule. |
| *The device refused: ...*, *The device stopped it: ...* | The device sent an error, in its own words. |
| *The server was stopped.* | The server stopped while it ran. |
| *Couldn't open a port for the transfer.* | Windows wouldn't give the transfer a port. |

### Other problems

- **Devices on other computers time out, but `127.0.0.1` works:** Windows Firewall is blocking them. Click *Allow through Windows Firewall...*. If the device's network is marked *Public* in Windows, the rule doesn't cover it: make it private, if it is one you trust.
- **The firewall button still reads *Allow through Windows Firewall...* after saying yes:** the rule wasn't added, usually because Windows' approval was refused.
- **Opening the window takes a moment:** it runs `netsh` to look for the firewall rule first, which can take a few seconds.
- *Couldn't make its message window.* shows when the plugin can't load.

## Limitations

### Limits

| What | Limit |
|---|---|
| Block size (`blksize`) | 8 to 65464 bytes; a device asking for more gets 65464. Without it, 512 |
| Timeout (`timeout`) | 1 to 255 seconds. Without it, 3 seconds |
| Window size (`windowsize`) | 1 to 64 blocks; a device asking for up to 65535 gets at most 64. Without it, 1 |
| Resending | 5 times after the first, then the transfer fails |
| Transfers at once | 64 |
| Text (`netascii`) transfers | 64 MB |
| Transfers in the list | The last 200 |

An option with a value these don't allow (a block size under 8, a timeout of 0 or over 255, a window size of 0 or over 65535, or a value that isn't a number), or one that isn't known, is left out of the reply, as TFTP asks, and the transfer goes on without it.

### Known limits

- **IPv4 only.**
- **The server doesn't remember that it was running:** start it again each time Termi-nous starts.
- **Unfinished settings aren't saved.** Changes are lost if you close the window with an empty folder or a port that isn't valid.
- **No multicast** option, and no way to limit which devices may connect beyond the address it listens on and the firewall.
- **Not yet tested** ([remaining_tests.MD](../../remaining_tests.MD)):
  - a real network device across a network: the server has been tested over loopback only, with a test client and Windows' `curl`;
  - the *Allow through Windows Firewall...* button, which changes the system's firewall settings.

## For developers

### Source files

| File | Job |
|---|---|
| [TftpPlugin.cpp](../../plugins/tftp/TftpPlugin.cpp) | The plugin: its table (`TnGetPlugin`), the commands, the bar mark, banners for transfers that end, loading the settings from `tftp` and saving them, the Settings page (`GetSettingsTab`, `RunSettingsAction`), and unloading. The server's threads wake the window's thread through a `plugin::Mailbox`, which polls the server. |
| [TftpWindow.h](../../plugins/tftp/TftpWindow.h), [TftpWindow.cpp](../../plugins/tftp/TftpWindow.cpp) | The *TFTP Server* window: its controls, this computer's IPv4 addresses, starting and stopping, the folder box, the transfers list, and the firewall rule through `netsh` (its name and arguments are in [Tftp.cpp](../../plugins/tftp/Tftp.cpp): `FirewallRuleName`, `FirewallAddArguments`). |
| [Tftp.h](../../plugins/tftp/Tftp.h), [Tftp.cpp](../../plugins/tftp/Tftp.cpp) | The protocol (RFC 1350, with the options of RFCs 2347, 2348, 2349 and 7440): packets, `ParseRequest`, `Negotiate`, `ResolvePath`, and netascii. Then `TftpServer` (Windows only): a listening thread, and a thread and UDP port for each transfer. The protocol part is built as the `tn_tftp` library in CMake for the tests. |
| [tftp.vcxproj](../../plugins/tftp/tftp.vcxproj) | The Visual Studio project. CMake builds it as `plugin_tftp`. |

### Tests

- **Unit tests** in [../../tests/core_tests.cpp](../../tests/core_tests.cpp):
  - `TestTftpProtocol`: requests (and upper-case modes), ACK, ERROR, option agreement (limits, timeout 0 refused, unknown options left out, `tsize` for uploads), netascii both ways, and `ResolvePath` with good names and bad ones (`..`, drive letters, streams, `con`, wildcards, `/`, empty, a trailing dot).
  - `TestTftpServer`: the server over loopback with a test client: downloads (plain, larger blocks with `tsize` and `windowsize`, an exact multiple of the block size, netascii), refusals (outside the folder, a missing file), an upload put in place once complete, an existing file not replaced, resending after the agreed timeout, uploads turned off, the same port twice, and a missing folder. With `TN_TFTP_CURL` set, also against Windows' `curl.exe`: downloads with and without options, an upload, and a name outside the folder refused.
- **Fuzzing:** the `tftp` target in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h) (requests, option agreement, ERROR packets, netascii and `ResolvePath` given any bytes), run by `robustness_tests` and by libFuzzer ([../../tests/fuzz_main.cpp](../../tests/fuzz_main.cpp)).
- **Plugin contract:** [../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp) loads `tftp.dll` against a stand-in host, calls every function with null pointers and tiny buffers, and checks that loading and unloading leaves nothing behind.
- **In the running program:** `progress.MD` (kept locally, not in the repository) records the window, the bar mark, the banners and unloading (the port freed) as checked in the running program. `python tests\live_errors_test.py tftp` ([../../tests/live_errors_test.py](../../tests/live_errors_test.py)) starts the server from the window and checks that the error log has a file that isn't there, a device that gives up, and the server stopped halfway. [../../tests/live_help_test.py](../../tests/live_help_test.py) presses the window's *Help* button. No live test covers the rest of the window.

## License

Copyright © 2026 Luke Boland. The TFTP Server plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/tftp/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [Serial](serial.md): and [Telnet](telnet.md), for the console of the device being loaded
- [FTP](ftp.md): files on FTP servers
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
