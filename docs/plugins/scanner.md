# Network Scanner

The Network Scanner plugin looks for computers on the network and for open ports on them, and adds what it finds as hosts for SSH, Remote Desktop, VNC, Web Consoles, FTP, Telnet and RCON.

New to it? Its [help](../../plugins/scanner/HELP.MD) says how to do each thing, which values to give and which not to, and what it is good for.

It is `scanner.dll` in the `plugins` folder next to `Termi-nous.exe`, and adds *Network Scanner...* (`scanner.open`) to the command palette and a page to the Settings dialog. Its plugin id is `scanner`. It has no tab and no sessions: its window is one of its own.

**Scan only networks that are yours, or that you may scan.** Trying many ports looks like an attack to whoever watches the network.

## Requirements

- Termi-nous with `scanner.dll` in its `plugins` folder, loaded (ticked in **Settings > Plugins**).
- An IPv4 network. IPv6 addresses can't be scanned.

It needs no administrator rights and no other program. The plugins that you add hosts to can be turned off meanwhile: the hosts are there once you turn them on.

## Using it

1. Choose *Network Scanner...* in the command palette. *Addresses* has this computer's network already, and *Ports and ranges* the ports that Termi-nous has a plugin for.
2. Change either, then choose *Scan*. Computers are listed as they answer.
3. When the scan ends, it asks about [new open ports](#new-open-ports). Or select a computer, choose a plugin and port in *Add to*, then *Add*.

With *Ports and ranges* empty, computers are only pinged, so you see who is there.

### Addresses

Several can be given, separated by commas, semicolons or spaces.

| Form | Example | Notes |
|---|---|---|
| A network | `192.168.1.0/24` | Prefixes of 0 to 32. The first and last address are left out, but not for `/31` and `/32`. |
| A range | `192.168.1.1-50`, `192.168.1.200-192.168.2.20` | The end comes after the start. There can be spaces around the `-`. |
| One address | `192.168.1.5` | From 1.0.0.0 to 223.255.255.255. |
| A name | `nas`, `nas.lan` | Letters, digits, `.`, `-` and `_`, up to 100 characters, not starting with `-`. The name alone, without `http://` or a port. |

An address given twice is scanned once. One scan takes at most 4096 addresses.

*Addresses* starts with the network of the first adapter that has a gateway, cut to the 256 addresses around this computer if it is larger. It is empty if there is none. With a VPN or a virtual switch it can be the wrong one: type yours.

### Ports

Numbers from 1 to 65535 and ranges, such as `22, 80, 8000-8100`.

It starts with the ports in [the list of port services](#what-each-port-is-for) that are for a plugin: 21, 22, 23, 80, 443, 990, 2222, 3389, 5900, 5901, 8006, 8080, 8443, 25575 and 27015, unless you changed that list. The box follows your changes to it until you type other ports.

One scan makes at most 1,000,000 checks: the addresses times the ports, with the ping counted as one more port. Every port of one computer is within that. It takes some minutes, and twice as long if a firewall drops them.

### Adding a computer by hand

Type a name or address in *Not found? Name or address* and choose *Add by Hand*, or press `Enter` there. One at a time, and only its name or IPv4 address. This is for computers that a scan doesn't find, such as one behind a router or a VPN that ignores pings.

Nothing is sent to it. It is kept by later scans until the window closes. *Scan Selected* scans the ports of the one selected and leaves the rest of the list as it is. *Add* saves it without a scan. One that is in the list already is selected there instead.

## What a scan does

Nothing is sent until *Scan* is chosen, or *Port Scan...* in the menu of a device on the [Network Map](netmap.md), which scans that device alone. Names are looked up first (DNS, the hosts file and mDNS, 3 seconds at most). Then, for each address:

1. a ping (ICMP echo);
2. a TCP connection to each port, closed again as soon as it is made. Nothing is sent over it;
3. for an open port that isn't in the list of port services, a request for a web page: `GET /` over HTTP, then over HTTPS if there was no answer or a *400*. Only the headers are read, up to 16 KB. Redirects, cookies, sign-in and the proxy are off, no client certificate is given, and the certificate isn't checked for this request alone. 2 seconds each, and at most 100 ports of one computer.

Last, each address that answered nothing is looked up in Windows' own table of the devices on this PC's network (ARP): a device there has to answer that, whatever its firewall does. Entries from before the scan are asked for again. It doesn't reach beyond a router or a VPN.

The first two have 0.7 seconds to answer. The ports that didn't, of computers that are there, are tried once more at the end, as the first connections to a device can get lost. At most 128 checks are under way at a time, the web requests among them. A computer is listed at its first answer, including a port's refusal, and its name is then looked up (a reverse DNS query, 3 seconds at most). *Stop*, closing the window and unloading the plugin wait for the checks under way, a second or so.

*Scan* clears the list, but for the computers added by hand.

## What each port is for

*Port Services...* has the list of what is usually on each port. It is a guess from the number: any program can use any port. The list names the ports in *Computers found*, decides which plugin *Add to* offers first, and which ports are looked for at the start. Ports that aren't in it are asked for a web page.

The built-in list:

| For | Ports |
|---|---|
| SSH | 22, 2222 |
| Telnet | 23 |
| FTP | 21, 990 (FTPS) |
| Remote Desktop | 3389 |
| VNC | 5900, 5901 |
| Web Consoles, `http://` | 80, 8080 |
| Web Consoles, `https://` | 443, 8006 (Proxmox), 8443 |
| RCON | 25575, 27015 |
| No plugin: mail | 25 and 587 (SMTP), 465 (SMTPS), 110 (POP3), 995 (POP3S), 143 (IMAP), 993 (IMAPS) |
| No plugin: files | 139 (NetBIOS), 445 (SMB), 548 (AFP), 873 (rsync), 2049 (NFS) |
| No plugin: Windows and networks | 53 (DNS), 88 (Kerberos), 111 (RPC), 135 (Windows RPC), 389 (LDAP), 636 (LDAPS), 1723 (VPN, PPTP), 5985 (WinRM), 5986 (WinRM over HTTPS) |
| No plugin: databases and queues | 1433 (SQL Server), 1521 (Oracle), 3306 (MySQL), 5432 (PostgreSQL), 6379 (Redis), 27017 (MongoDB), 1883 (MQTT), 5672 (AMQP) |
| No plugin: printers | 515 (LPD), 631 (IPP), 9100 to 9102 |
| No plugin: industrial devices | 102 (Siemens S7), 502 (Modbus), 20000 (DNP3), 44818 (EtherNet/IP) |
| No plugin: others | 554 (video, RTSP), 5060 (phones, SIP), 25565 (Minecraft) |

**Keep printers and industrial devices in the list.** Some printers print whatever is sent to port 9100, and old machine controllers can be upset by a request they don't know. While their ports are in the list, they aren't asked for a web page.

## Adding hosts

*Add* gives the host to Termi-nous (`AddHost`, plugin API 13), which keeps it in [the host lookup list](#the-host-lookup-list). The plugins read their hosts from it, so it is in the plugin's tab and window at once. There you can add a user name, a saved password and the rest.

*Add to* has, in this order:

1. the open ports that are for a plugin, or that served a web page, such as *SSH, port 22*;
2. the first 10 other open ports, for each plugin;
3. each plugin with its usual port, for a computer whose port wasn't looked for.

What is saved:

- FTP on port 990 is saved with TLS from the start; on other ports, with TLS required, as a new site is.
- Web pages on 443, 8006 and 8443 are saved with `https://`, on other ports with `http://`. A port that served a web page is saved with the one that it answered to. The port is left out of the address for 80 and 443.
- RCON on port 27015 is saved as a Source game.
- A computer looked for by name is saved by that name, otherwise by its address. If your router gives addresses out anew, reserve them there or scan by name.

A new host isn't marked as production and has no timezone, unless its computer is in the list already with either. Set them in the plugin's own window, or with *All Hosts...* in the command palette.

## The host lookup list

The hosts are in `hostLookup` in `settings.json`, one record for each computer, with what each plugin needs under the plugin's id. All plugins with hosts share it, and *All Hosts...* in the command palette shows and edits it. What the scanner adds looks like this:

```json
"hostLookup": [
  { "name": "nas", "host": "192.168.1.20",
    "plugins": { "ssh": { "port": 22 },
                 "webconsoles": { "url": "https://{host}:5001/" } } }
]
```

A computer added to a second plugin gets one more entry in its record, not a record of its own. If a plugin has that address and port already, nothing is changed. A host that was hidden from the plugin in *All Hosts...* is shown in it again.

[The help](../../plugins/scanner/HELP.MD#the-host-lookup-list) describes the whole format.

## New open ports

When a scan ends or is stopped, the open ports in the list are compared with the plugins' hosts (`GetHosts`) and with those asked about before. If any are left, one box lists them, up to 12, and asks whether to make them available for direct connection. *Yes* opens *Open Ports With*, with a plugin for each. They are then added like the others.

- **A port is new** if no plugin has a host with that name or address and port, and it isn't in `scannedPorts`.
- **Ports you said *No* to,** or left at *(don't add)*, aren't asked about again. *Add to* still adds them.
- ***Cancel* in *Open Ports With*** isn't an answer: the next scan asks again. So it does about ports that couldn't be added.
- **The question waits** while another window of Termi-nous is in front, the scanner is minimised, one of its boxes is open, or a scan is running.

It goes by address: a computer that gets another one is asked about again. A device's menu on the [Network Map](netmap.md) looks for ports without asking this; *Port Scan...* there asks.

## Windows and dialogs

### Network Scanner

A window of its own, always on top, in the middle of the monitor Termi-nous is on. You can go on working in Termi-nous. The command brings an open one to the front. It starts afresh each time it is opened.

| Control | Key | What it does |
|---|---|---|
| *Addresses* | `Alt+A` | What to scan. See [Addresses](#addresses). |
| *Ports and ranges* | `Alt+P` | Which ports to look for. See [Ports](#ports). |
| *Scan* / *Stop* | `Alt+S`, `Enter` | Starts a scan, or ends it. What was found stays. |
| *Port Services...* | `Alt+V` | Opens [Port Services](#port-services). |
| *Computers found* | `Alt+C` | *Address*, *Name*, and *Open ports, and what is probably on them*, in the order they were found. It shows 30 ports of a computer, then how many more there are. A double-click does the same as *Add*. |
| *Not found? Name or address* | `Alt+N` | See [Adding a computer by hand](#adding-a-computer-by-hand). `Enter` here is *Add by Hand*. |
| *Add by Hand* | `Alt+B` | Puts it in the list. |
| *Scan Selected* | `Alt+L` | Scans only the computer selected. Greyed out with none selected and while a scan is running. |
| *Add to* | `Alt+T` | Which plugin and port to save it for. |
| *Add* | `Alt+D` | Saves it. |
| *Help* | `Alt+H` | Opens the help at the section about the last message. |
| *Close* | `Esc` | Closes the window and ends a scan. |

A bar and a line of text say how far the scan is: *Scanning: N%, N computers in the list.*, then *Finished: ...* or *Stopped: ...*, with what went wrong, if anything did.

### Port Services

The list of [what each port is for](#what-each-port-is-for), with *Port*, *Service* and *Add hosts to*. *Add...*, *Edit...* (or a double-click) and *Remove* (or `Delete`) change it. *Built-in List* goes back to the one Termi-nous comes with. Nothing is saved until *OK*.

*Add Port Service* and *Edit Port Service* have:

| Field | What it takes |
|---|---|
| *Port* | 1 to 65535, each once |
| *Service* | Its name, up to 60 characters |
| *Add hosts to* | *(none)*, SSH, Remote Desktop, VNC, Web Consoles (http or https), FTP, Telnet or RCON |

### Open Ports With

The new open ports, with *Computer*, *Open port* and *Open with*. The likeliest plugin is chosen already; the others say *(don't add)*. Select one or several (`Ctrl` or `Shift` and click), choose in *Open with*, then *OK*.

## Commands and shortcuts

| Command palette | Command name (for `keybindings`) | Default shortcut |
|---|---|---|
| *Network Scanner...* | `scanner.open` | none |

Give it a shortcut under **Settings > Shortcuts**, or in `keybindings` in `settings.json`.

## Settings

| Key in `settings.json` | What it has |
|---|---|
| `portServices` | What each port is for, once you have changed it in *Port Services...*. Without it, the built-in list is used. |
| `scannedPorts` | The open ports you answered about, under each computer's name or address |
| `hostLookup` | The hosts you add. See [The host lookup list](#the-host-lookup-list). |

Nothing else is saved.

`portServices` is the whole list, not only your changes:

```json
"portServices": [
  { "port": 22, "name": "SSH", "plugin": "ssh" },
  { "port": 3306, "name": "MySQL" },
  { "port": 9443, "name": "Router", "plugin": "webconsoles", "https": true }
]
```

| Field | Type | Default | Meaning |
|---|---|---|---|
| `port` | number | required | 1 to 65535, each once |
| `name` | string | required | Up to 60 characters |
| `plugin` | string | none | `ssh`, `rdp`, `vnc`, `webconsoles`, `ftp`, `telnet` or `rcon`. Without it, the port is only named. |
| `https` | boolean | `false` | For `webconsoles`: the address starts with `https://` |

An entry that can't be used is skipped, with a message, and is gone once you save the list from the window. If you save a list that is the same as the built-in one, `portServices` is taken out, so that ports added in later versions reach you. Take it out yourself for the built-in list.

`scannedPorts` looks like this:

```json
"scannedPorts": { "192.168.1.20": [22, 80, 3306] }
```

Take a computer's line out to be asked about it again, or all of `scannedPorts` to be asked about everything again.

### Its page in Settings

**Settings > Network Scanner** has two rows, *This computer's network* (what *Addresses* starts with) and *Scanning* (*Yes* or *No*), and the button *Open Network Scanner...*.

## Security

- **Nothing is sent by itself:** only when you choose *Scan*, *Scan Selected*, or *Port Scan...* on the Network Map.
- **What is sent** is a ping, connections with nothing in them, and to ports that aren't in the list, a request for `/`. No password or cookie is ever sent.
- **The certificate** isn't checked for that request, and none is saved as trusted: Web Consoles asks about it when you open the page.
- **What the network answers** isn't trusted: names are cleaned before they are shown or saved, and answers are cut at 16 KB.

## Unloading

Untick *Network Scanner* in **Settings > Plugins** to unload it. Its window closes and a scan is stopped, which can take a second or so. While a box is open over its window, it can't be unloaded: *Close the window that is open over the Network Scanner, then try again.* The hosts you added stay. The Network Map's *Port Scan...* goes away with it; the map still looks for open ports itself.

## Troubleshooting

The reasons for failures are also in `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| What you see | What it means, and what to do |
|---|---|
| A computer that is on isn't listed | It may be asleep. Beyond a router or a VPN, its firewall may ignore pings and drop the ports looked for. Add it by hand, or look for a port that is open on it. |
| An open port isn't shown | It was slow to answer. Use *Scan Selected* to try again. |
| A web page's port has no name | It took more than 2 seconds to answer, or wants something other than a request for `/`. Use *Scan Selected* to ask again. |
| It doesn't ask about an open port | You answered about it before, or a plugin has it already. Use *Add to*. |
| Every address seems to be in use | A router or VPN answers for them. Look at the ports instead, or scan from inside that network. |
| *There is no computer called ... on the network.* | The name wasn't found. Check it, or use the address. A name in `~/.ssh/config` isn't known to the network. |
| *... isn't an address.*, *... ends before it starts.*, *... has addresses that no computer has* | See [Addresses](#addresses). |
| *... can't be scanned: only IPv4 addresses and names can, without http:// or a port.* | Type the name or IPv4 address alone. |
| *... makes it more than 4096 addresses.*, *... is too much for one scan* | Scan a smaller range, or fewer ports, at a time. |
| *... isn't a port.* | See [Ports](#ports). |
| *... is added to SSH.* | It is in the SSH tab. |
| *SSH has it already, as ...* | A host with that address and port is saved there. Nothing was changed. |
| *... is saved for Telnet, which is turned off.* | Tick *Telnet* in **Settings > Plugins** to use it. |
| *Close the window that is open in Termi-nous first.* | A window such as *SSH Hosts* is open. Saving that would undo this. |
| *... couldn't be added to ...* | The reason follows. `settings.json` may have an error in it, or be open in another program. |
| *Skipped entry N of "portServices"* | That entry can't be used, for the reason given. The rest are. |
| *The Network Scanner is busy with another scan.* | *Port Scan...* was chosen on the Network Map during a scan. Stop it, or wait. |

## Limitations

- IPv4 only, TCP ports only.
- A service is guessed from its port number. Only web pages are asked for.
- Computers that ignore pings and drop every port looked for are found on this PC's own network only.
- The list of computers isn't saved.
- **Not yet tested** (see [remaining_tests.MD](../../remaining_tests.MD)): the range suggested on a VPN or with several adapters, the request for a web page against real devices, running as a user who isn't an administrator, thousands of ports of a computer whose firewall drops them, and the windows at 150% scaling.

## For developers

The source files are listed under [Files](#files).

### For other plugins

`HandleAction` lets another plugin use the scanner, as the Network Map does for *Port Scan...*:

| Action | Payload | What it does |
|---|---|---|
| `available` | none | Returns 1: the scanner is loaded |
| `scan` | one name or address | Opens the window, puts it in *Addresses* and scans the ports in *Ports and ranges*. Returns 0 with why if it can't: not one computer, a scan is running, or a box is open. |

### Tests

- **Unit tests** in [../../tests/core_tests.cpp](../../tests/core_tests.cpp): `TestScannerInput` (addresses and ports), `TestScannerServices` (port services, and the entries for each plugin), `TestScannerScan` (scans of its own servers on loopback, and computers added by hand) and `TestHostLookup` (the host lookup list).
- **Fuzzing** ([../../tests/fuzz_targets.h](../../tests/fuzz_targets.h)): `addresses` and `settings-more` cover what is typed and what `settings.json` holds.
- **Live test:** [../../tests/live_scanner_test.py](../../tests/live_scanner_test.py) does the same in the running program, with servers of its own, and finds what it adds in the other plugins. It scans only 127.0.0.x and posts messages, so the mouse and keyboard stay free. Its parts are `main`, `every_plugin`, `ports_and_by_hand`, `new_ports` and `new_ports_rest`; without any, all run.
- **Plugin contract tests** ([../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp)) load `scanner.dll` against a stand-in host.

The second try of silent ports has no automated test, as nothing on loopback stays silent.

## Files

| File | What it has |
|---|---|
| [Scan.cpp](../../plugins/scanner/Scan.cpp), [Scan.h](../../plugins/scanner/Scan.h) | Reading the addresses and ports typed (`ParseTargets`, `ParsePorts`), the scan and its threads (`Scanner`), what each port is for (`BuiltInServices`, `LoadServices`), the request for a web page (`AskForPage`), a host as each plugin has it (`Choices`, `HostEntry`), and which ports are new (`NewPorts`). Built into the Network Map too. |
| [ServicesDialog.cpp](../../plugins/scanner/ServicesDialog.cpp), [ServicesDialog.h](../../plugins/scanner/ServicesDialog.h) | The *Port Services* and *Open Ports With* windows |
| [ScannerPlugin.cpp](../../plugins/scanner/ScannerPlugin.cpp) | The window, and the plugin's `TnPlugin` table |
| [../../src/HostLookup.cpp](../../src/HostLookup.cpp) | The host lookup list, in Termi-nous itself |

## License

Copyright © 2026 Luke Boland. The Network Scanner plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/scanner/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [SSH](ssh.md): and [Remote Desktop](rdp.md), [VNC](vnc.md), [Telnet](telnet.md), [FTP](ftp.md), [RCON](rcon.md) and [Web Consoles](webconsoles.md), which the computers found can be added to
- [Network Map](netmap.md): the computers you added, as a map
- [Remote hosts and files](../remote.md): all your hosts in one window, and marking them as production
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
