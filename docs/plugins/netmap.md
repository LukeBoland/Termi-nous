# Network Map

The Network Map plugin shows your hosts as a map that you arrange: what each one is, and what it is connected to. You set that by hand, or read it with SNMP and from UniFi and Omada controllers. Right-clicking a device lists its open ports and opens each in the right tab.

New to it? Its [help](../../plugins/netmap/HELP.MD) says how to do each thing, which values to give and which not to, and what it is good for.

It is `netmap.dll` in the `plugins` folder next to `Termi-nous.exe`, and adds the *Network Map* tab, commands in the command palette and a page to the Settings dialog. Its plugin id is `netmap`.

## Menu and commands

| Command | Action name | What it does |
|---|---|---|
| *Network Map* | `netmap.open` | Opens the map in a tab |
| *Network Map: Controllers...* | `netmap.controllers` | The UniFi and Omada controllers to read |
| *Network Map: SNMP Sign-in...* | `netmap.snmp` | The sign-in for all the devices asked with SNMP |

None has a shortcut at first. Give them one in `keybindings` in `settings.json`, or in *Settings > Shortcuts*. The tab's menu has *+ New Network Map*, *Controllers (UniFi, Omada)...* and *SNMP sign-in...*. The map can be open in several tabs: they show the same map.

## What is on the map

- **The hosts of the [host lookup list](../remote.md#the-host-lookup-list).** They come and go with the list. A host that is renamed there, or gets another address, keeps its place, kind and connections. Several at one address are one device.
- **What the sources report:** devices and clients of a controller, and the neighbours of a device asked with SNMP. They are on the map only, and aren't added to the lookup list until you open one in a plugin. Clients can be left out.
- **Devices you add by hand**, with or without an address.

**One IP address is one device.** That is so for hosts of the lookup list, devices that are reported and those added by hand alike. When two turn out to be at the same address, they become one, with what you set for either, the connections of both and all their ports. A host known by its name is compared by the address that name has. It is looked up when the map is opened, when such a host is added, and by *Refresh*. If the name has several addresses, the one that is on the map counts. If a name of the local network isn't found (`nas`, or `nas.local`, `.lan`, `.home`, `.internal` and `.home.arpa`), *Refresh* takes the only device that a controller or switch says is called so. Maps saved by version 0.1.23 or before are brought together when they are opened. If the address of a device that is gone is given to a new one, the map takes the new one for it, unless the same source says that the old one is at another address now.

## What a line says

A connection is drawn as five stripes, and the legend, always in one of the map's corners, has their colours:

- **The two on the outside** are its type: copper, fibre or wireless. Wireless has dashes too.
- **The two inside those** are its VLAN. The five on the map with the lowest numbers have a colour each, and the others share one. A connection that carries several VLANs, a trunk, is white on a dark background and black on a light one.
- **The one in the middle** is its speed: below 1 Gbps, 1 Gbps, 2.5 to 5, 10, or 25 Gbps and more.
- **Grey** is not known.

Lines go across and down only, with a gap between those beside each other. From a switch, each port has a line of its own; from any other device, connections of the same type, speed and VLAN are drawn as one line that branches.

A switch is drawn from the front, as wide as its ports need, with those in use in the colour of their speed. How many it has is read from its description ("24-Port ... with 4 SFP+"); if that doesn't say, it is the usual size that has the highest port in use, and 8 at least.

*Arrange* gives each device a strip of the map for all that hangs from it, so that no lines cross, unless connections make a ring. Lines of devices placed by hand can cross.

The port is shown at each end, if it is known. Type, speed, VLAN and ports can each be [set by hand](../../plugins/netmap/HELP.MD#connections), which goes before what is found.

## Limits

A map has at most 3000 devices and 12000 connections.

## What you set stays

Each source is known by its name, and what it reported is replaced by what it says next. What you set is kept apart from that:

| You | A refresh |
|---|---|
| place a device | never moves it. Devices placed automatically can move. |
| choose its kind, name or MAC address | doesn't change it |
| connect two devices | keeps the connection, whether anything reports it or not. It can add its type, speed, VLAN and ports. |
| set a connection's type, speed, VLAN or ports | doesn't change them |
| take a connection away | doesn't bring it back, until you connect the two yourself |
| hide a device | leaves it hidden |

Device kinds that aren't set by hand are a guess from the name and description, such as *printer* for "LaserJet".

A source that fails changes nothing: what it said before stays. Removing a controller, or turning *Ask with SNMP* off for a device, takes away what only it reported.

A reported device is taken to be one that is on the map if it has the same MAC address, or else the same IP address. Names in the lookup list are looked up for that. A switch's neighbour that gives only its name is taken to be the device with that name, if there is just one.

A controller may list a client on the port that leads to another switch. It is then shown on that other switch, or on the one further on where SNMP says it is, unless you connected the two by hand.

## Refreshing

Nothing is asked by itself: only *Refresh* asks, and only the controllers you added and the devices you chose. Up to 8 are asked at a time, reading only. *Stop* ends it and leaves the map as it was.

### SNMP

Versions 2c and 3. Version 1 isn't supported. Version 3 has user names, with these:

| | Supported |
|---|---|
| Authentication | SHA-256, SHA-512, SHA-1, MD5, none |
| Privacy (encryption) | AES-128, DES, none |

One sign-in is used for all the devices asked, on one UDP port (161 unless changed). Version 2c sends its community unprotected.

What is read: the system group (name, description, services), the interfaces' names, types, speeds and MAC addresses, what their Ethernet runs over (from the MAU-MIB or LLDP's 802.3 part), the ARP table, the bridge and VLAN forwarding tables, the VLANs of each port, and the LLDP and CDP neighbours. Neighbours become connections with the port's name, and the neighbour's own port if it says so by name. Copper or fibre is known only where the device names the exact kind, such as 1000BASE-T or 10GBASE-SR. A MAC address that is the only one on a port of a switch becomes a connection too; ports with several lead to another switch, and are left out. A port's VLANs are read from the Q-BRIDGE-MIB: one that sends any VLAN on with its tag is a trunk, and another is in the VLAN of what it gets without a tag. TP-Link switches are asked for TP-Link's own VLAN tables (TPLINK-DOT1Q-VLAN-MIB) first, as they may not have the standard ones. If a switch gives neither, the VLAN stays not known. Only the VLANs in the standard tables are seen, so some Cisco switches list fewer computers than they have.

### UniFi

UniFi Network's Integration API, which needs UniFi Network 9 or later and an API key, sent in the `X-API-KEY` header. It is asked at `/proxy/network/integration`, where UniFi's own consoles have it. If yours has it elsewhere, type that path after the address.

It gives the devices, what each is connected to, and the clients. It doesn't say which port of a switch something is on, nor its VLAN. A device's own port and speed are taken from it when only one of its ports is in use, and an RJ45 port is copper. An SFP port takes both, so its type stays not known.

### Omada

The Omada Open API of TP-Link's controllers, from version 5.13, with an application's client ID and secret, or from 6.4 with an API key.

It gives the devices and the clients with their switch port or access point. What a switch or access point is itself connected to is asked for in turn, until it is known:

1. The list of devices. TP-Link documents it there from version 5.15.24, but a real 5.15 controller didn't give it.
2. `devices/uplink-info`, for all of them at once, from 6.0.
3. For each access point still without one, `aps/<mac>/wired-uplink` and then, for a mesh, `aps/<mac>`: from 5.13. It names only a switch that the controller has adopted.
4. For each switch still without one, `stat/switches/<mac>` (from 6.0), and then `switches/<mac>/lldp-neighbors` (from 6.1). These also give the ports.

When devices are left without a connection and one of these failed, *Refresh* says so with the reason, and it is in the error log. Connect those by hand, or ask the switches with SNMP. Between devices, the speed is given, but only for access points asked one at a time whether it is copper.

The VLAN of a wired client is in the list of clients on some controllers (TP-Link documents it from 5.15.24). What that doesn't say is worked out from the site's settings, so the API key has to be allowed to read them:

- **The networks** (`lan-networks`) give the VLAN of a client whose network is named.
- **The ports** (`switches/ports/overview` from 6.0, and before that `switches/<mac>` with `lan-profiles`) give the VLAN of the other connections, between switches and access points too. A port that carries several is a trunk.
- **The Wi-Fi networks** (`wireless-network/wlans`) give that of a wireless client. A Wi-Fi without a VLAN of its own is in that of its access point's port.

If one of these can't be read and a VLAN is missing, the reason is in the error log.

### Certificates

Controllers are asked over HTTPS only, without a proxy, and redirects aren't followed. A certificate that Windows trusts for the address is accepted. Any other is refused until you accept its SHA-256 fingerprint, and then only that one is, for that controller. The check is made on every connection before anything is sent, so another certificate gets neither the key nor the question.

Answers over 16 MB are refused, and lists are read up to a limit.

## Secrets

The community, SNMP passwords, API keys and client secrets are [saved passwords](../passwords-and-logs.md#secret-vault): `settings.json` has only where they are, such as `vault:unifi`. They aren't written to the error log or shown in messages, and are wiped from memory after a refresh.

## Opening ports

A device's menu first looks for its open ports, with the [Network Scanner](scanner.md)'s checks and [its list of port services](../../plugins/scanner/HELP.MD#what-each-port-is-for): those that are for a plugin. What is found is saved with the map, so the menu opens at once the next time; *Look for open ports again* says when that was, and looks afresh.

The hosts that your plugins already have at that address are in the menu too, with what the plugin calls each and whether they answered or not. Their ports are looked at with the others.

*Name ports...* gives a device's ports names of your own, such as *Grafana* for 3000. They are shown in the menu instead of what was found, and kept with the map for that device alone. [The help](../../plugins/netmap/HELP.MD#names-of-ports) has more.

Choosing one saves the host for that plugin in the host lookup list, if it isn't there yet, and opens it: SSH, Telnet, Remote Desktop, VNC, RCON and Web Consoles in a tab, FTP in its window. User names and passwords are then set in the plugin's own window, such as *SSH Hosts*.

*Copy IP*, below the ports, puts the device's IP address on the clipboard. The name of a host known by name is looked up then, for at most 2 seconds. It is greyed out for a device without an address.

*Port Scan...*, below that, scans that one device in the [Network Scanner](scanner.md)'s window, for the ports set there. It is only there while that plugin is on.

## Settings

`networkMap` in `settings.json` has the devices, connections, controllers and the SNMP sign-in. [The help](../../plugins/netmap/HELP.MD#the-settings-file) has its format. It is saved a moment after each change, with everything that *Refresh* and the port checks found, so a restart shows the same map without asking the network again.

## Accessibility

Everything can be done from the keyboard. Termi-nous's own shortcuts with `Ctrl` or `Alt`, such as `Ctrl+Shift+P`, work in the map too, except those for the text size. With the map popped out, they bring the panel forward with the map's tab in use, and `Esc` in the command palette goes back to the map. Closing the popped-out map closes its tab too. The map's text for screen readers is the device selected: its name, kind, address and what it is connected to. That says its ports, and the type, speed, VLAN and ports of its connections in words too. Colours follow the light or dark theme, and those of the stripes were checked for the common kinds of colour blindness.

## Files

| File | What it has |
|---|---|
| [Map.cpp](../../plugins/netmap/Map.cpp), [Map.h](../../plugins/netmap/Map.h) | The devices and connections, putting a source's report on the map (`Apply`), arranging (`Place`), where the lines go (`Routes`), saving and reading |
| [Snmp.cpp](../../plugins/netmap/Snmp.cpp), [Snmp.h](../../plugins/netmap/Snmp.h) | SNMP messages, signing and encryption, asking a device (`AskSnmp`) and what its answers mean (`ReadFacts`) |
| [Controllers.cpp](../../plugins/netmap/Controllers.cpp), [Controllers.h](../../plugins/netmap/Controllers.h) | Reading UniFi and Omada controllers, and HTTPS with the certificate check (`PinnedHttps`) |
| [MapView.cpp](../../plugins/netmap/MapView.cpp) | The map's window: drawing, mouse, keyboard and menus |
| [MapDialogs.cpp](../../plugins/netmap/MapDialogs.cpp) | The windows for controllers, SNMP, one device and one connection |
| [Netmap.h](../../plugins/netmap/Netmap.h) | What the window, the dialogs and the plugin share |
| [NetmapPlugin.cpp](../../plugins/netmap/NetmapPlugin.cpp) | Refreshing, looking for ports and opening them, and the plugin's `TnPlugin` table |

`core_tests` covers the map, SNMP (with the examples of RFC 3414) and the controllers' answers, malformed ones too, and `robustness_tests` gives all three damaged input. `tests/live_netmap_test.py` drives the running program against an SNMP agent, a UniFi and an Omada controller of its own on loopback. Tried on real equipment: an Omada controller 5.15, and three TP-Link Omada switches with SNMP 2c. Some of those never answer for a part of the tree that they don't have (Cisco's CDP), so `AskSnmp` goes on without it, and asks for fewer values at a time when nothing comes. `ApplyPorts` adds a switch's ports and speeds to connections that are known already.

## See also

- [Network Scanner](scanner.md): finding hosts for the map
- [The host lookup list](../remote.md#the-host-lookup-list): the hosts the map starts with
- [Web Consoles](webconsoles.md), [SSH](ssh.md), [Telnet](telnet.md), [Remote Desktop](rdp.md), [VNC](vnc.md), [FTP](ftp.md) and [RCON](rcon.md): where ports are opened
- [Plugins](../plugins.md): all of them, and turning them on and off
