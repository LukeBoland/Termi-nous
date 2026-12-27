# Network Scanner

The Network Scanner plugin looks for computers on the network and for open ports on them, and adds what it finds as hosts for SSH, Remote Desktop, VNC, Web Consoles, FTP, Telnet and RCON.

New to it? Its [help](../../plugins/scanner/HELP.MD) says how to do each thing, which values to give and which not to, and what it is good for.

It is `scanner.dll` in the `plugins` folder next to `Termi-nous.exe`, and adds *Network Scanner...* (`scanner.open`) to the command palette and a page to the Settings dialog. Its plugin id is `scanner`.

## What a scan does

Nothing is sent until *Scan* is chosen, or *Port Scan...* in the menu of a device on the [Network Map](netmap.md), which scans that device alone. Then, for each address:

1. a ping (ICMP echo);
2. a TCP connection to each port, closed again as soon as it is made. Nothing is sent over it;
3. for an open port that isn't in the list of port services, a request for a web page: `GET /` over HTTP, then over HTTPS if there was no answer or a *400*. Only the headers are read, up to 16 KB. Redirects, cookies, sign-in and the proxy are off, and the certificate isn't checked for this request alone. 2 seconds each, and at most 100 ports of one computer.

Last, each address that answered nothing is looked up in Windows' own table of the devices on this PC's network (ARP): a device there has to answer that, whatever its firewall does. Entries from before the scan are asked for again. It doesn't reach beyond a router or a VPN.

The first two have 0.7 seconds to answer. The ports that didn't, of computers that are there, are tried once more at the end, as the first connections to a device can get lost. At most 128 checks are under way at a time, the web requests among them. A computer is listed at its first answer, including a port's refusal, and its name is then looked up (a reverse DNS query, 3 seconds at most). *Stop*, closing the window and unloading the plugin wait for the checks under way, a second or so.

*Addresses* starts with the network of the first adapter that has a gateway, cut to the 256 addresses around this computer if it is larger. One scan takes at most 4096 addresses and 1,000,000 checks. IPv4 only.

A computer added by hand is listed with nothing sent to it, and kept by later scans until the window closes. *Scan Selected* scans the ports of the one selected and leaves the rest of the list as it is.

It needs no administrator rights and no other program.

## Adding hosts

*Add* gives the host to Termi-nous (`AddHost`, plugin API 13), which keeps it in the host lookup list: `hostLookup` in `settings.json`. The plugins read it next to their own lists. [The host lookup list](../../plugins/scanner/HELP.MD#the-host-lookup-list) in the help describes it.

- FTP on port 990 is saved with TLS from the start; on other ports, with TLS required, as a new site is.
- Web pages on 443, 8006 and 8443 are saved with `https://`, on other ports with `http://`.
- RCON on port 27015 is saved as a Source game.
- A computer looked for by name is saved by that name, otherwise by its address. If your router gives addresses out anew, reserve them there or scan by name.

## New open ports

When a scan ends or is stopped, the open ports in the list are compared with the plugins' hosts (`GetHosts`) and with those asked about before. If any are left, one box asks whether to make them available for direct connection, and *Yes* opens *Open Ports With*, with a plugin for each. They are then added like the others. [The help](../../plugins/scanner/HELP.MD#new-open-ports) says what counts as new. A device's menu on the [Network Map](netmap.md) looks for ports without asking this; *Port Scan...* there asks.

## Settings

`portServices` in `settings.json` is the list of what each port is for, once you have changed it in *Port Services...*; without it, the built-in one is used. [The help](../../plugins/scanner/HELP.MD#what-each-port-is-for) has its format. `scannedPorts` has the ports you answered about, under each computer. Nothing else is saved but the hosts you add. The window starts afresh each time it is opened.

## Files

| File | What it has |
|---|---|
| [Scan.cpp](../../plugins/scanner/Scan.cpp), [Scan.h](../../plugins/scanner/Scan.h) | Reading the addresses and ports typed (`ParseTargets`, `ParsePorts`), the scan and its threads (`Scanner`), what each port is for (`BuiltInServices`, `LoadServices`), the request for a web page (`AskForPage`), a host as each plugin has it (`Choices`, `HostEntry`), and which ports are new (`NewPorts`) |
| [ServicesDialog.cpp](../../plugins/scanner/ServicesDialog.cpp), [ServicesDialog.h](../../plugins/scanner/ServicesDialog.h) | The *Port Services* and *Open Ports With* windows |
| [ScannerPlugin.cpp](../../plugins/scanner/ScannerPlugin.cpp) | The window, and the plugin's `TnPlugin` table |
| [../../src/HostLookup.cpp](../../src/HostLookup.cpp) | The host lookup list, in Termi-nous itself |

`core_tests` covers the addresses, ports, port services and entries, scans of its own servers on loopback, computers added by hand, and the host lookup list. `tests/live_scanner_test.py` does the same in the running program, with servers of its own on loopback, and finds what it adds in the other plugins.

## See also

- [SSH](ssh.md): and [Remote Desktop](rdp.md), [VNC](vnc.md), [Telnet](telnet.md), [FTP](ftp.md), [RCON](rcon.md) and [Web Consoles](webconsoles.md), which the computers found can be added to
- [The host lookup list](../remote.md#the-host-lookup-list): computers that several plugins share
- [Network Map](netmap.md): the computers you added, as a map
- [Production warnings and remote timezones](../remote.md#production-warnings-and-remote-timezones): marking what you add
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
