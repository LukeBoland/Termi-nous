# Network Scanner

The Network Scanner plugin looks for computers on the network and for open ports on them, and adds what it finds as hosts for SSH, Remote Desktop, VNC, Web Consoles, FTP, Telnet and RCON.

New to it? [HELP.MD](HELP.MD) says how to do each thing, which values to give and which not to, and what it is good for.

It is `scanner.dll` in the `plugins` folder next to `Termi-nous.exe`, and adds *Network Scanner...* to the command palette and a page to the Settings dialog. Its plugin id is `scanner`.

## What a scan does

Nothing is sent until *Scan* is chosen. Then, for each address:

1. a ping (ICMP echo);
2. a TCP connection to each port, closed again as soon as it is made. Nothing is sent over it.

Each has 0.7 seconds to answer and is tried once. At most 128 are under way at a time. A computer is listed at its first answer, including a port's refusal, and its name is then looked up (a reverse DNS query, 3 seconds at most). *Stop*, closing the window and unloading the plugin wait for the checks under way, a second or so.

*Addresses* starts with the network of the first adapter that has a gateway, cut to the 256 addresses around this computer if it is larger. One scan takes at most 4096 addresses and 1,000,000 checks. IPv4 only.

It needs no administrator rights and no other program.

## Adding hosts

*Add* gives the host to Termi-nous (`AddHost`, plugin API 13), which keeps it in the hosts directory: `hostDirectory` in `settings.json`. The plugins read it next to their own lists. [The hosts directory](HELP.MD#the-hosts-directory) in the help describes it.

- FTP on port 990 is saved with TLS from the start; on other ports, with TLS required, as a new site is.
- Web pages on 443, 8006 and 8443 are saved with `https://`, on other ports with `http://`.
- RCON on port 27015 is saved as a Source game.
- A computer looked for by name is saved by that name, otherwise by its address. If your router gives addresses out anew, reserve them there or scan by name.

## Settings

The plugin has none of its own, and saves nothing but the hosts you add. The window starts afresh each time it is opened.

## Files

| File | What it has |
|---|---|
| [Scan.cpp](Scan.cpp), [Scan.h](Scan.h) | Reading the addresses and ports typed (`ParseTargets`, `ParsePorts`), the scan and its threads (`Scanner`), and a host as each plugin has it (`Choices`, `HostEntry`) |
| [ScannerPlugin.cpp](ScannerPlugin.cpp) | The window, and the plugin's `TnPlugin` table |
| [../../src/HostDirectory.cpp](../../src/HostDirectory.cpp) | The hosts directory, in Termi-nous itself |

`core_tests` covers the addresses, ports and entries, a scan of loopback, and the directory. `tests/live_scanner_test.py` scans servers of its own on loopback, adds one, and finds it in the other plugin.
