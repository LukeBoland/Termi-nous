# Serial: help

How to use each part of the Serial plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/serial.md) has the full details.

## What it's good for

- The console port of a switch, router, firewall or server, when the network is down or not set up yet.
- Microcontrollers and single-board computers (Arduino, ESP32, Raspberry Pi) through a USB serial adapter.
- Boot loaders that take firmware by XMODEM or YMODEM.
- Watching what a sensor or instrument sends, as text or in hex.

## How to use each function

| To do this | Do this |
|---|---|
| Find a port's number | *Ports in Device Manager...* in the *Serial* tab's menu, or the *Port* list in the editor, which shows each port's description. |
| Save a configuration | *Serial Ports...* in the command palette, *Add...* (or *Add a serial port...* in the tab's menu), fill in *Name* and *Speed*, *OK*, then *OK* in the list. Nothing is saved until the second *OK*. |
| Open a session | Open the *Serial* tab's menu and choose the configuration. With *Ask each time* as its port, you choose the port then. |
| Change or remove one | *Serial Ports...*, choose it, *Edit...* or *Remove*. *Remove* doesn't ask first; *Cancel* undoes it. |
| Send files | Start the receiving side, then *Serial: Send Files with ZMODEM...*, *Serial: Send Files with YMODEM...* or *Serial: Send a File with XMODEM...*. |
| Receive files | *Serial: Receive Files with ZMODEM*, *Serial: Receive Files with YMODEM* or *Serial: Receive a File with XMODEM...*. ZMODEM also starts by itself when the other side sends. |
| Stop a transfer | *Serial: Cancel the File Transfer*. |
| See the bytes received | *Serial: Show Received Bytes in Hex, or as Text*. Choose it again to go back. |

The commands other than *Serial Ports...* work on the session in use. None has a shortcut until you give it one in `keybindings` in `settings.json`, such as `"serial.ports": "ctrl+alt+p"`. You can also do it under **Settings > Shortcuts**.

## Settings: correct and incorrect values

The device's manual gives the speed and the format. `9600 8N1` means 9600 baud, 8 data bits, no parity, 1 stop bit.

### Each configuration (*Serial Ports...*, or `serialPorts` in `settings.json`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* / `name` | `Router` | empty; a name already used; over 100 characters | Required and unique. |
| *Port* / `port` | `COM3`, *Ask each time* (leave `port` out) | `COM 3`, `\\.\COM3`, `3:` | Just the port's name. |
| *Speed (baud)* / `baudRate` | `9600`, `115200` | `0`, `"fast"`, `9600 8N1` | A number from 1 to 20000000. Your adapter must support it too. |
| *Data bits* / `dataBits` | `8`, `7` | `9`, `4` | 5 to 8. |
| *Parity* / `parity` | `"none"`, `"odd"`, `"even"`, `"mark"`, `"space"` | `"N"`, `"no"` | The word in full. |
| *Stop bits* / `stopBits` | `"1"`, `"1.5"`, `"2"` | `0`, `3` | Only these three. |
| *Flow control* / `flowControl` | `"none"`, `"xonxoff"`, `"rtscts"`, `"dtrdsr"` | `"hardware"`, `"rts/cts"` | Use `"none"` unless the manual says otherwise. |
| *Enter sends* / `newline` | `"cr"`, `"lf"`, `"crlf"` | `"\n"`, `"enter"` | Most consoles want `"cr"`. |
| *Delay per character* / `charDelayMs` | `0`, `5` | `-1`, `5000` | 0 to 1000 ms. For devices that lose characters when you paste. |
| *per line* / `lineDelayMs` | `0`, `100` | `60000` | 0 to 10000 ms. For devices that need time after each line. |
| *Show what is typed* / `localEcho` | `true`, `false` | `"on"` | Turn it on only if you can't see what you type. |

### File transfers (`fileTransfers` in `settings.json`, shared with Telnet)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `folder` | `"D:\\Received"`, left out | `"D:\Received"` | In JSON, each `\` is written twice. Left out, your Downloads folder is used. |
| `autoZmodem` | `true`, `false` | `"off"` | Whether receiving starts by itself. |

```json
"serialPorts": [
  { "name": "Switch console", "baudRate": 9600 },
  { "name": "Router", "port": "COM3", "baudRate": 115200, "flowControl": "rtscts", "lineDelayMs": 50 }
]
```

## If something goes wrong

| What you see | What to do |
|---|---|
| The port can't be opened | Another program may have it (only one can), or the adapter is unplugged. The message gives Windows' reason. |
| Odd characters | The speed or format is wrong. Try 9600, then 115200, with 8 data bits, no parity, 1 stop bit. |
| Nothing at all | Press `Enter` once. Then check the cable (many consoles need a null-modem or the maker's own) and set flow control to *None*. |
| Pasted text arrives with gaps | Add a delay per character or per line. |
| *[COM3 stopped: ... Was the device unplugged?]* | The port went away. Plug the adapter in again and open a new session. |
| *Serial port X was skipped: ...* | That entry in `settings.json` breaks a rule above. The message says which. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
