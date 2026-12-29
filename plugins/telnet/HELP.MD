# Telnet: help

How to use each part of the Telnet plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/telnet.md) has the full details.

**Telnet isn't encrypted.** Anyone on the network path can read what you type, passwords included. Use SSH where the device offers it.

## What it's good for

- Setting up switches, routers and other equipment that only offers telnet, on a management network you trust.
- Terminal servers that give each console line a TCP port of its own (`10.0.0.5`, port `2003`).
- Lab boards, emulators and bulletin boards.
- Sending firmware or configuration files to a device with XMODEM, YMODEM or ZMODEM.
- Seeing the exact bytes a device sends, with the hex view.

## How to use each function

| To do this | Do this |
|---|---|
| Save a host | *Telnet Hosts...* in the command palette, *Add...* (or *Add a host...* in the tab's menu), fill in *Host*, *OK*, then *OK* in the list. Nothing is saved until the second *OK*. |
| Connect | Open the *Telnet* tab's menu and choose the host. |
| Change or remove a host | *Telnet Hosts...*, choose it, *Edit...* or *Remove*. *Remove* doesn't ask first; *Cancel* undoes it. |
| Send files | Start the receiving program on the device (`rz` for ZMODEM), then *Telnet: Send Files with ZMODEM...* and choose the files. |
| Receive files with ZMODEM | Run `sz file` on the server. Receiving starts by itself. If it doesn't, use *Telnet: Receive Files with ZMODEM*. |
| Use YMODEM | *Telnet: Send Files with YMODEM...* or *Telnet: Receive Files with YMODEM*, for devices without ZMODEM. |
| Use XMODEM | *Telnet: Send a File with XMODEM...* or *Telnet: Receive a File with XMODEM...*. One file at a time, and you name the file you receive. |
| Stop a transfer | *Telnet: Cancel the File Transfer*. |
| See the bytes received | *Telnet: Show Received Bytes in Hex, or as Text*. Choose it again to go back. |

The commands other than *Telnet Hosts...* work on the session in use. None has a shortcut until you give it one in `keybindings` in `settings.json`, such as `"telnet.hosts": "ctrl+alt+t"`. You can also do it under **Settings > Shortcuts**.

## Settings: correct and incorrect values

### Each host (*Telnet Hosts...*, or `telnetHosts` in `settings.json`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* / `name` | `Core switch` | the name of another host; over 100 characters | Names must be unique. Left empty, the host is used. |
| *Host* / `host` | `10.0.0.2`, `switch.lan`, `fd00::12` | `telnet://10.0.0.2`, `10.0.0.2 23`, `-switch`, empty | Only the name or address: no `telnet://`, spaces or port. IPv6 goes without brackets here. |
| *Port* / `port` | `23`, `2323` | `0`, `70000`, `"23"` in quotes | A number from 1 to 65535. |
| *Timezone* / `timezone` | `Europe/London`, `UTC+9`, empty | `Nowhere/Atall`, `London` | An IANA name Windows knows, a Windows timezone name, or a UTC offset. The editor refuses others. One written by hand in `settings.json` may load, but shows no right time. |
| *Production system* / `production` | `true`, `false` | `"yes"` | Shows a red warning on the host's sessions. |

### File transfers (`fileTransfers` in `settings.json`, shared with Serial)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `folder` | `"D:\\Received"`, left out | `"D:\Received"` | In JSON, each `\` is written twice. Left out, your Downloads folder is used. |
| `autoZmodem` | `true`, `false` | `"off"` | Whether receiving starts by itself when the server sends with ZMODEM. |

```json
"telnetHosts": [
  { "name": "Core switch", "host": "10.0.0.2", "production": true, "timezone": "Europe/London" },
  { "name": "Lab board", "host": "lab-board.local", "port": 2323 }
],
"fileTransfers": { "folder": "D:\\Received", "autoZmodem": true }
```

**Shared with the other plugins:** each computer is saved once, in the host lookup list, with its hosts here and what the other plugins have for it. Its address, *Production* mark and timezone are the same for all of them. *All Hosts...* in the command palette shows every computer in one window, and can hide one from this plugin. The *Network Scanner*'s help says [how they are kept](../scanner/HELP.MD#the-host-lookup-list).

## If something goes wrong

| What you see | What to do |
|---|---|
| *Telnet host X was skipped: ...* | That entry in `settings.json` breaks a rule above. The message says which. |
| The connection is refused or times out | Check the address and port, that telnet is turned on at the device, and that no firewall is in the way. |
| *Switch to a telnet session first.* | The command works on a telnet session. Click one, then choose it again. |
| What you type shows twice, or not at all | The server decides who echoes. See *Limitations* in the [reference](../../docs/plugins/telnet.md). |
| A transfer never starts | Start the other side first, and use the same protocol on both. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
