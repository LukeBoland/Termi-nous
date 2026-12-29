# Network Map

The Network Map plugin shows your hosts as a map that you arrange: what each one is, and what it is connected to. You set that by hand, or read it with SNMP and from UniFi and Omada controllers. Right-clicking a device lists its open ports and opens each in the right tab.

New to it? Its [help](../../plugins/netmap/HELP.MD) says how to do each thing, which values to give and which not to, and what it is good for.

It is `netmap.dll` in the `plugins` folder next to `Termi-nous.exe`, and adds the *Network Map* tab, commands in the command palette and a page to the Settings dialog. Its plugin id is `netmap`.

## Requirements

- Termi-nous with `netmap.dll` in its `plugins` folder, loaded (ticked in **Settings > Plugins**).
- To read devices with SNMP: SNMP version 2c or 3 turned on in each, for reading.
- To read a controller: UniFi Network 9 or later with an API key, or Omada Controller 5.13 or later with an application of its Open API (or an API key, from 6.4).
- *Port Scan...* in a device's menu needs the [Network Scanner](scanner.md) plugin turned on. Everything else works without it.

Without SNMP and controllers you can still set everything by hand.

**Ask only devices and controllers that are yours, or that you may ask.**

## Menu and commands

| Command | Action name | What it does |
|---|---|---|
| *Network Map* | `netmap.open` | Opens the map in a tab |
| *Network Map: Controllers...* | `netmap.controllers` | The UniFi and Omada controllers to read |
| *Network Map: SNMP Sign-in...* | `netmap.snmp` | The sign-in for all the devices asked with SNMP |

None has a shortcut at first. Give them one in `keybindings` in `settings.json`, or in *Settings > Shortcuts*. The tab's menu has *+ New Network Map*, *Controllers (UniFi, Omada)...* and *SNMP sign-in...*. The map can be open in several tabs: they show the same map.

## What is on the map

- **The hosts of the [host lookup list](scanner.md#the-host-lookup-list).** They come and go with the list. A host that is renamed there, or gets another address, keeps its place, kind and connections. Several at one address are one device.
- **What the sources report:** devices and clients of a controller, and the neighbours of a device asked with SNMP. They are on the map only, and aren't added to the lookup list until you open one in a plugin. Clients can be left out.
- **Devices you add by hand**, with or without an address.

To take a host off the map and keep it in the other plugins, choose *Hide* in its menu, or clear *Network Map* for it in *All Hosts...*.

Below a device's picture are its name, its address and its open ports, or how many there are if there are more than four.

**One IP address is one device.** That is so for hosts of the lookup list, devices that are reported and those added by hand alike. When two turn out to be at the same address, they become one, with what you set for either, the connections of both and all their ports. A host known by its name is compared by the address that name has. It is looked up when the map is opened, when such a host is added, and by *Refresh*. If the name has several addresses, the one that is on the map counts. If a name of the local network isn't found (`nas`, or `nas.local`, `.lan`, `.home`, `.internal` and `.home.arpa`), *Refresh* takes the only device that a controller or switch says is called so. Maps saved by version 0.1.23 or before are brought together when they are opened. If the address of a device that is gone is given to a new one, the map takes the new one for it, unless the same source says that the old one is at another address now.

## Using the map

The buttons are above the map, and a line of text below it says what the map has, when it was last refreshed, and how the last thing you did went. With a device selected, it says what that device is.

| Button | Key | What it does |
|---|---|---|
| *Refresh* / *Stop* | `Alt+R`, `F5` | Asks the controllers and devices, or ends that. See [Refreshing](#refreshing). |
| *Add Device...* | `Alt+A` | Adds a device by hand |
| *Arrange* | `Alt+N` | Places every device anew. It asks first if you placed some yourself. |
| *Fit* | `Alt+F` | Shows the whole map, clear of the legend and at 100% at most |
| *Controllers...* | `Alt+C` | The [controllers](#controllers) to read |
| *SNMP...* | `Alt+S` | The [SNMP sign-in](#snmp-sign-in) |
| *Help* | `Alt+H` | Opens the help |

### Mouse and keyboard

| To do this | With the mouse | With the keyboard |
|---|---|---|
| Select a device | Click it | Arrow keys go to the nearest one in that direction, `Home` to the first |
| Move a device | Drag it | `Ctrl` and an arrow key |
| Connect two devices | Drop one on the other. It goes back to its place. | `Enter`, *Connect to...*, go to the other, `Enter` |
| Open a menu | Right-click a device, a line, the legend or an empty part | `Enter` or the menu key |
| Change a device | Double-click it | `F2` |
| Change a connection | Double-click the line | *Edit connection to* in a device's menu |
| Hide or remove a device | In its menu | `Delete` |
| Move the map | Drag an empty part | |
| Zoom, from 15% to 300% | The wheel, towards the pointer | `+` and `-` |
| Show all of it | *Fit* | `0` |
| Cancel | | `Esc` |

Below 45%, names are drawn only for the device selected.

### A device's menu

| Item | What it does |
|---|---|
| *Open in ...* | One for each open port, with the plugin it opens in. See [Opening ports](#opening-ports). |
| *Open with* | Any plugin with any open port, or with its usual port |
| *Look for open ports again (last ...)* | Looks afresh |
| *Name ports...* | Names of your own for its ports |
| *Copy IP* | Its IP address, on the clipboard |
| *Port Scan...* | Scans it in the Network Scanner's window |
| *Kind* | What it is |
| *Connect to...* | Then click the other device |
| *Edit connection to*, *Disconnect from* | For each device it is connected to |
| *Ask with SNMP* | Whether *Refresh* asks this device. Ticked if so. |
| *Edit...* | Its name, kind, address and MAC address |
| *Hide* or *Remove from the map* | Hides a host of the lookup list or a device that was reported. One that is only yours is removed. |

A line's menu has *Edit connection...* and *Disconnect*.

### The map's menu

Right-click an empty part of the map or the legend:

| Item | What it does |
|---|---|
| *Add device...* | Adds one there |
| *Show hidden devices (N)* | Shows them all again |
| *Ask all hosts with SNMP...* | Turns *Ask with SNMP* on for each host of the lookup list that isn't hidden, after a question, and refreshes |
| *Show clients that aren't in the host list* | On at first. Turned off, clients such as phones are left out from the next refresh on. |
| *Legend* | *Top left*, *Top right*, *Bottom left* or *Bottom right*, where it is at first |
| *Fit the map to the window* | As *Fit* |

*Pop Out or Put Back the Window in This Pane* in the command palette puts the map in a window of its own, and back.

## What a line says

A connection is drawn as five stripes, and the legend, always in one of the map's corners, has their colours:

- **The two on the outside** are its type: copper, fibre or wireless. Wireless has dashes too.
- **The two inside those** are its VLAN. The five on the map with the lowest numbers have a colour each, and the others share one. A connection that carries several VLANs, a trunk, is white on a dark background and black on a light one.
- **The one in the middle** is its speed: below 1 Gbps, 1 Gbps, 2.5 to 5, 10, or 25 Gbps and more.
- **Grey** is not known.

Lines go across and down only, with a gap between those beside each other. From a switch, each port has a line of its own; from any other device, connections of the same type, speed and VLAN are drawn as one line that branches.

A switch is drawn from the front, as wide as its ports need, with those in use in the colour of their speed. How many it has is read from its description ("24-Port ... with 4 SFP+"); if that doesn't say, it is the usual size that has the highest port in use, and 8 at least.

*Arrange* gives each device a strip of the map for all that hangs from it, so that no lines cross, unless connections make a ring. Lines of devices placed by hand can cross.

The port is shown at each end, if it is known. Its name is shortened there: `4` is port 4, and `Gi1/0/4` is GigabitEthernet1/0/4. Type, speed, VLAN and ports can each be [set by hand](#edit-connection), which goes before what is found.

## Limits

A map has at most 3000 devices and 12000 connections.

| What | Limit |
|---|---|
| Open ports and names of ports kept for a device | 1000 each |
| Ports drawn on a switch | 64 |
| Names | 100 characters |
| Speed of a connection | 1000000 Mbps |
| VLAN | 1 to 4094 |
| Asked at a time | 8 devices and controllers |
| Looking up hosts' names | 4 seconds when the map is opened and at a refresh, 2 for *Copy IP* |
| SNMP | 3 tries for each question, of 1.5, 2.5 and 4 seconds. 20000 values of each part that is read, and 1000 neighbours. |
| Controllers | 100 of them. Of each, 100 sites, 200 pages of a list, and 16 MB for one answer. |
| Checking a port | 0.7 seconds, as in the Network Scanner |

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

Device kinds that aren't set by hand are a guess from the name and description, such as *Printer* for "LaserJet", *Storage (NAS)* for "Synology", *Access point* for "EAP" and *Router* for "pfSense". What a controller says a device is goes before that guess.

A source that fails changes nothing: what it said before stays. Removing a controller, or turning *Ask with SNMP* off for a device, takes away what only it reported.

A reported device is taken to be one that is on the map if it has the same MAC address, or else the same IP address. Names in the lookup list are looked up for that. A switch's neighbour that gives only its name is taken to be the device with that name, if there is just one.

A controller may list a client on the port that leads to another switch. It is then shown on that other switch, or on the one further on where SNMP says it is, unless you connected the two by hand.

## Refreshing

Nothing is asked by itself: only *Refresh* asks, and only the controllers you added and the devices you chose. Up to 8 are asked at a time, reading only. *Stop* ends it and leaves the map as it was. If something couldn't be asked, a banner says what and why, the others are still read, and all of it is in the error log.

What each can say of a connection:

| From | Type | Speed | VLAN | Ports |
|---|---|---|---|---|
| SNMP | If the device says what its ports are | Yes | If the switch says which VLANs its ports are in | Its own, and often the neighbour's |
| UniFi | Wireless clients, and some devices | Some devices | No | Some devices: their own port, not the switch's |
| Omada | Wireless clients, and access points on older controllers | Between devices | Yes, if the key may read the site's settings | The switch's, and sometimes both |

### SNMP

Versions 2c and 3. Version 1 isn't supported. Version 3 has user names, with these:

| | Supported |
|---|---|
| Authentication | SHA-256, SHA-512, SHA-1, MD5, none |
| Privacy (encryption) | AES-128, DES, none |

One sign-in is used for all the devices asked, on one UDP port (161 unless changed). Version 2c sends its community unprotected.

What is read: the system group (name, description, services), the interfaces' names, types, speeds and MAC addresses, what their Ethernet runs over (from the MAU-MIB or LLDP's 802.3 part), the ARP table, the bridge and VLAN forwarding tables, the VLANs of each port, and the LLDP and CDP neighbours. Neighbours become connections with the port's name, and the neighbour's own port if it says so by name. Copper or fibre is known only where the device names the exact kind, such as 1000BASE-T or 10GBASE-SR. A MAC address that is the only one on a port of a switch becomes a connection too; ports with several lead to another switch, and are left out. A port's VLANs are read from the Q-BRIDGE-MIB: one that sends any VLAN on with its tag is a trunk, and another is in the VLAN of what it gets without a tag. TP-Link switches are asked for TP-Link's own VLAN tables (TPLINK-DOT1Q-VLAN-MIB) first, as they may not have the standard ones. If a switch gives neither, the VLAN stays not known. Only the VLANs in the standard tables are seen, so some Cisco switches list fewer computers than they have.

### UniFi

UniFi Network's Integration API, which needs UniFi Network 9 or later and an API key, sent in the `X-API-KEY` header. Make the key under *Settings > Control Plane > Integrations* there. It is asked on port 443 unless you type another, at `/proxy/network/integration`, where UniFi's own consoles have it. If yours has it elsewhere, type that path after the address.

It gives the devices, what each is connected to, and the clients. It doesn't say which port of a switch something is on, nor its VLAN. A device's own port and speed are taken from it when only one of its ports is in use, and an RJ45 port is copper. An SFP port takes both, so its type stays not known.

### Omada

The Omada Open API of TP-Link's controllers, from version 5.13, with an application's client ID and secret, or from 6.4 with an API key. Make the application under *Settings > Platform Integration > Open API* there, in *Client* mode with a viewer role. That page shows the Omada ID, the client ID and the client secret. It is asked on port 8043 unless you type another, or on 443 if the address starts with `https://`.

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

*Network Map: Certificate Not Trusted* shows the fingerprint and asks, for one controller at a time. Compare it with the one the controller has, and choose *Yes* only if they are the same. The map is then refreshed. If you gave the controller a new certificate, edit it in *Controllers...* and tick *Forget the certificate trusted for it*. Changing its address forgets it too.

Answers over 16 MB are refused, and lists are read up to a limit.

## Secrets

The community, SNMP passwords, API keys and client secrets are [saved passwords](../passwords-and-logs.md#secret-vault), in the Secret Vault, Credential Manager or a [password manager](vault.md): `settings.json` has only where they are, such as `vault:unifi`. Save each first, then choose it with *...*. They aren't written to the error log or shown in messages, and are wiped from memory after a refresh.

## Opening ports

A device's menu first looks for its open ports, with the [Network Scanner](scanner.md)'s checks and [its list of port services](scanner.md#what-each-port-is-for): those that are for a plugin, and those that you named. What is found is saved with the map, so the menu opens at once the next time; *Look for open ports again* says when that was, and looks afresh.

The hosts that your plugins already have at that address are in the menu too, with what the plugin calls each and whether they answered or not. Their ports are looked at with the others.

*Name ports...* gives a device's ports names of your own, such as *Grafana* for 3000. They are shown in the menu instead of what was found, for that device alone. To name a port for all devices, use the scanner's [*Port Services...*](scanner.md#port-services). A name stays when its port doesn't answer: it is then marked *Not found the last time*, and is looked for again with the others.

Choosing one saves the host for that plugin in the host lookup list, if it isn't there yet, and opens it: SSH, Telnet, Remote Desktop, VNC, RCON and Web Consoles in a tab, FTP in its window. User names and passwords are then set in the plugin's own window, such as *SSH Hosts*. If the plugin is turned off, the host is saved, and the map says so.

*Copy IP*, below the ports, puts the device's IP address on the clipboard. The name of a host known by name is looked up then, for at most 2 seconds. It is greyed out for a device without an address.

*Port Scan...*, below that, scans that one device in the [Network Scanner](scanner.md)'s window, for the ports set there. It is only there while that plugin is on.

## Windows and dialogs

### Controllers

*Network Map: Controllers* lists the controllers to read, with *Name*, *Kind* and *Address*, and has *Add...*, *Edit...* (or a double-click) and *Remove*. Nothing is saved until *OK*. *Add Controller* and *Edit Controller* have:

| Field | What it takes |
|---|---|
| *Kind* | *UniFi Network* or *TP-Link Omada* |
| *Name* | What the map calls it. Each needs its own. Left empty, it is *UniFi* or *Omada*. |
| *Address* | `192.168.1.1`, `omada.lan:8043` or `https://unifi.lan`. Not `http://`, as the key could be read on the way. |
| *Omada ID* | For Omada: the long text of letters and digits on its Open API page |
| *Client ID* | For Omada: the application's. Left empty, the saved password is an Omada API key. |
| *Key or secret from* | Where the API key or client secret is saved, such as `vault:unifi`. Not the key itself. |
| *Forget the certificate trusted for it* | See [Certificates](#certificates) |

### SNMP Sign-in

*Network Map: SNMP Sign-in* is for all the devices asked:

| Field | What it takes |
|---|---|
| *Version* | *2c* or *3*. Version 3 is the safe one. |
| *Port* | 1 to 65535, 161 at first |
| *Community from* | Version 2c: where the community is saved |
| *User name* | Version 3: as set in the devices, up to 32 characters |
| *Authentication*, *Password from* | Version 3: *None*, *MD5*, *SHA-1*, *SHA-256* or *SHA-512*, and where its password is saved |
| *Privacy*, *Password from* | Version 3: *None*, *DES* or *AES-128*, and where its password is saved. It needs an authentication. |

SNMP passwords have 8 characters or more.

### Add Device and Edit Device

| Field | What it takes |
|---|---|
| *Name* | Can be empty if there is an address |
| *Kind* | *Router*, *Switch*, *Access point*, *Server*, *Storage (NAS)*, *Computer*, *Phone or tablet*, *Printer*, *Camera*, *TV or media player* or *Other device*. *Not known* lets *Refresh* say what it is. |
| *Address* | A name or IPv4 address alone, or empty. Without one, its ports can't be opened. |
| *MAC address* | Six pairs, such as `00:11:22:33:44:55`, or empty. With it, a controller's device is known to be this one. |

The name and address of a host of the lookup list are changed in *All Hosts...*, in the command palette.

### Name Ports

The ports a device is known to have, with *Port*, *Name* and *Found*. Choose one, then type its name, up to 100 characters. An empty name shows what was found again.

### Edit Connection

| Field | What it takes |
|---|---|
| *Type* | *Copper*, *Fibre* or *Wireless* |
| *Speed* | 10 or 100 Mbps, or 1, 2.5, 5, 10, 25, 40 or 100 Gbps: what the two agreed on |
| *VLAN* | 1 to 4094, or `trunk` for a connection that carries several |
| *Port of ...*, for each end | One port, such as `4`, `gi1/0/4` or `eth0`. A number alone is shown as *port 4*. |

What you leave as *Not known* or *As found* is filled in by *Refresh*. To go back to what was found, choose the first entry again, or empty the field.

## Settings

`networkMap` in `settings.json` has the devices, connections, controllers and the SNMP sign-in. It is saved a moment after each change, with everything that *Refresh* and the port checks found, so a restart shows the same map without asking the network again.

```json
"networkMap": {
  "devices": [
    { "id": 1, "lookup": "nas", "host": "192.168.1.20", "kind": "storage", "x": 0, "y": 120, "placed": true },
    { "id": 2, "name": "Switch in the hall", "byHand": true, "kind": "switch", "kindByHand": true, "x": 0, "y": 0, "placed": true }
  ],
  "links": [ { "from": 2, "to": 1, "port": "port 4", "farPort": "eth0", "type": "copper", "speed": 1000, "vlan": 20 } ],
  "legend": "bottomRight",
  "controllers": [ { "type": "unifi", "name": "Home", "address": "192.168.1.1", "secretFrom": "vault:unifi" } ],
  "snmp": { "version": 3, "user": "reader", "auth": "sha256", "authFrom": "vault:snmp-auth", "privacy": "aes", "privacyFrom": "vault:snmp-privacy" }
}
```

| Field | Default | Meaning |
|---|---|---|
| `devices`, `links` | none | The devices and connections (below) |
| `cut` | none | Connections you took away, as `from` and `to` |
| `controllers`, `snmp` | none | What to ask (below) |
| `showClients` | `true` | Whether clients that aren't in the host list are put on the map |
| `legend` | `bottomRight` | Its corner: `topLeft`, `topRight`, `bottomLeft` or `bottomRight` |
| `refreshedAt` | none | When *Refresh* last got an answer, in seconds since 1970 |

Each of `devices`:

| Field | Meaning |
|---|---|
| `id` | Its number, a whole one from 1. Needed. |
| `lookup` | Its name in the host lookup list. A device that is only on the map has a `name` instead. |
| `host`, `aliases` | Its address, and a list of what else the lookup list calls that address |
| `mac` | Its MAC address |
| `kind` | `router`, `switch`, `accessPoint`, `server`, `storage`, `computer`, `phone`, `printer`, `camera`, `tv` or `other` |
| `byHand`, `nameByHand`, `kindByHand`, `macByHand` | `true` for what you added or set, so that *Refresh* leaves it |
| `x`, `y`, `placed` | Where it stands, and `true` if you put it there |
| `hidden`, `snmp` | `true` if it is taken off the map, and if it is asked with SNMP |
| `ports`, `portsAt` | The open ports found, such as `[22, { "port": 443, "web": "https" }]`, and when |
| `portNames` | What you call its ports: `[{ "port": 3000, "name": "Grafana" }]` |
| `details`, `seen` | What a source said of it, and which sources |

The kind, MAC address and names of ports that you set for a device with an address are saved in its record in the [host lookup list](scanner.md#the-host-lookup-list) (`type`, `mac` and `portNames`), so they are the same there. A device that has no record yet gets one.

Each of `links`:

| Field | Meaning |
|---|---|
| `from`, `to` | The `id` of each device |
| `port`, `farPort` | The port of `from` and that of `to`, as text |
| `type` | `copper`, `fibre` or `wireless` |
| `speed` | In Mbps |
| `vlan` | A number from 1 to 4094, or `"trunk"` for several |
| `by` | The source that reported it |

Each of `controllers`:

| Field | Meaning |
|---|---|
| `type` | `unifi` or `omada` |
| `name`, `address`, `omadacId`, `clientId`, `secretFrom` | As in [Controllers](#controllers) |
| `certificate` | The fingerprint you trusted |

And `snmp`:

| Field | Default | Meaning |
|---|---|---|
| `version` | `2` | `2` (which is 2c) or `3` |
| `port` | `161` | The UDP port |
| `communityFrom` | none | Version 2c: where the community is saved |
| `user` | none | Version 3 |
| `auth`, `authFrom` | `none` | `none`, `md5`, `sha1`, `sha256` or `sha512`, and where its password is saved |
| `privacy`, `privacyFrom` | `none` | `none`, `des` or `aes`, and where its password is saved |

What can't be used is skipped, with a message.

### Its page in Settings

**Settings > Network Map** shows *Devices on the map*, *SNMP sign-in* (*Not set up*, *Version 2c* or *Version 3, as ...*), *Devices asked with SNMP*, and a *Controller* row for each. Its buttons are *Open Map*, *Controllers...* and *SNMP Sign-in...*.

## Unloading

Untick *Network Map* in **Settings > Plugins** to unload it. The map is saved, a refresh is stopped, and its tabs are closed. While one of its boxes is open, it can't be unloaded: *Close the Network Map's box that is open, then try again.*

## Troubleshooting

The reasons for failures are also in `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

On the map:

| What you see | What it means, and what to do |
|---|---|
| *There is nothing to ask yet.* | Add a controller, or choose *Ask with SNMP* for a device. |
| A device is there twice | The two have no IP or MAC address in common. If one is known by its name, *Copy IP* says which address that has now. Otherwise edit yours, and give it the MAC address of the one that was found. |
| A device has no line | Nothing said what it is connected to. Drop it on the one that it is connected to. |
| A line is grey, or has no port | Nothing said it. Double-click the line and set it. |
| VLANs are missing | The error log says what couldn't be read. The API key may not be allowed to read the site's settings. TP-Link's Easy Managed switches have no SNMP. |
| A computer moved, and has two lines | One of them you made. Take it away with *Disconnect from*. |
| *No open ports found* | Only the ports for plugins and those you named are looked for. Add others in the scanner's [*Port Services...*](scanner.md#port-services), or use *Open with*. |
| *... is saved for ..., which is turned off.* | Turn the plugin on in **Settings > Plugins**, then try again. |
| *Close the box that is open first* | A window of Termi-nous is waiting for an answer. |
| *The network map couldn't be saved* | The reason follows. It is tried again with the next change. |

From a controller:

| Message | What to do |
|---|---|
| *it refused the API key.*, *it refused the API key or access token.* | Make a new one on the controller, and save it under the same name. For Omada, check the Omada ID too. |
| *this API key may not read that.* | Give it a role that can view the sites. |
| *it has no UniFi Network API there.* | It needs UniFi Network 9 or later, and the address of the console itself. |
| *it has no Omada Open API there.* | It needs Omada Controller 5.13 or later. |
| *it has been asked too much.* | Try again in a while. |
| *it sent the request on to another address, which isn't followed.* | Type the address it uses. |
| *its certificate isn't the one you trusted before.* | See [Certificates](#certificates). If you didn't change it, find out why first. |
| *it didn't say what N of its N devices are connected to* | Connect them by hand, or ask the switches with SNMP. |

From a device asked with SNMP:

| Message | What to do |
|---|---|
| *it didn't answer.* | SNMP may be off, the device may not let this PC ask, or the community is wrong: a device doesn't say so. |
| *nothing answers SNMP there.* | Turn SNMP on in its settings, and check the port. |
| *it doesn't know that SNMP user name.*, *it refused SNMP's authentication password*, *it couldn't decrypt the question.* | Check the user name, passwords and kinds against the device's. |
| *it doesn't support that kind of SNMP sign-in.* | Choose another authentication or privacy. |
| *it doesn't let this SNMP sign-in read it.* | Give the user or community the right to read in the device. |
| *it answered, but not about all of it* | The map uses what it said. |

## Limitations

- Only what you choose is asked, and only when you choose *Refresh*: the map doesn't show whether a device is up.
- IPv4 only for looking for ports.
- SNMP version 1, AES-192 and AES-256 aren't supported, and there is one SNMP sign-in for all devices.
- Controllers over HTTP aren't supported.
- **Not yet tested** (see [remaining_tests.MD](../../remaining_tests.MD)): a real UniFi controller, some versions of Omada's, SNMP version 3 on real devices, VLANs with other makers' equipment, thousands of devices, 150% scaling and a screen reader.

## Accessibility

Everything can be done from the keyboard. Termi-nous's own shortcuts with `Ctrl` or `Alt`, such as `Ctrl+Shift+P`, work in the map too, except those for the text size. With the map popped out, they bring the panel forward with the map's tab in use, and `Esc` in the command palette goes back to the map. Closing the popped-out map closes its tab too. The map's text for screen readers is the device selected: its name, kind, address and what it is connected to. That says its ports, and the type, speed, VLAN and ports of its connections in words too. Colours follow the light or dark theme, and those of the stripes were checked for the common kinds of colour blindness.

## For developers

The source files are listed under [Files](#files).

### Tests

- **Unit tests** in [../../tests/core_tests.cpp](../../tests/core_tests.cpp), all starting with `TestNetmap`: the map, devices at one address, VLANs, names, lines, arranging, ports, uplinks, SNMP (with the examples of RFC 3414, and an agent on loopback) and the controllers' answers, malformed ones too.
- **Fuzzing** ([../../tests/fuzz_targets.h](../../tests/fuzz_targets.h)): `snmp`, `controllers` and `network-map` give all three damaged input, in `robustness_tests` too. `addresses` covers a controller's address, MAC addresses and names of ports.
- **Live test:** [../../tests/live_netmap_test.py](../../tests/live_netmap_test.py) drives the running program against an SNMP agent, a UniFi and an Omada controller of its own on loopback. It needs Python's `cryptography`, posts mouse and keys to the map, and deletes the made-up Credential Manager entries it uses. Its parts are `by_hand`, `copy_ip`, `names`, `same_address`, `refreshing`, `windows` and `version_2c`; without one, all run.
- **Plugin contract tests** ([../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp)) load `netmap.dll` against a stand-in host.

Tried on real equipment: Omada controllers 5.15 and 6.3, and three TP-Link Omada switches and three access points with SNMP 2c. Some of those never answer for a part of the tree that they don't have (Cisco's CDP), so `AskSnmp` goes on without it, and asks for fewer values at a time (25, then 5, then 1) when nothing comes. `ApplyPorts` adds a switch's ports and speeds to connections that are known already.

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

## License

Copyright © 2026 Luke Boland. The Network Map plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/netmap/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [Network Scanner](scanner.md): finding hosts for the map
- [Remote hosts and files](../remote.md): the hosts the map starts with, all in one window
- [Web Consoles](webconsoles.md), [SSH](ssh.md), [Telnet](telnet.md), [Remote Desktop](rdp.md), [VNC](vnc.md), [FTP](ftp.md) and [RCON](rcon.md): where ports are opened
- [Plugins](../plugins.md): all of them, and turning them on and off
