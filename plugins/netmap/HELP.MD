# Network Map: help

How to use each part of the Network Map plugin, what to type in its windows, and what it is good for. The [reference](../../docs/plugins/netmap.md) has the full details.

**Ask only devices and controllers that are yours, or that you have been told you may ask.** Nothing is asked until you choose *Refresh*, or open the menu of a device, which looks for its open ports.

## What it's good for

- Seeing what is connected to what, instead of remembering it.
- Opening the web page, SSH or Remote Desktop of a device by right-clicking it.
- Finding which port of a switch a computer is on.
- Keeping a picture of the network that you arranged yourself, with what SNMP and your controllers say filled in around it.

## How to use each function

| To do this | Do this |
|---|---|
| Open it | *Network Map* in the command palette, or its tab. |
| Get your hosts on it | They are there: those in the [host lookup list](../scanner/HELP.MD#the-host-lookup-list). *Network Scanner* finds and adds more. |
| Move a device | Drag it, or select it and press `Ctrl` and an arrow key. |
| Say what a device is | Right-click it, *Kind*. |
| Connect two devices | Drop one on the other: it goes back to its place, with a line between them. Or right-click one, *Connect to...*, then click the other. |
| Take a connection away | Right-click the line, *Disconnect*. Or right-click one of the two, *Disconnect from*. |
| Set a connection's type, speed, VLAN or ports | Double-click the line. Or right-click a device, *Edit connection to*. See [Connections](#connections). |
| Put the legend in another corner | Right-click it, or an empty part of the map, *Legend*. |
| Open a port of a device | Right-click it. Its open ports are looked for, then listed with the tab each opens in, together with those that your plugins already have a host for. *Open with* has the others. |
| Copy a device's IP address | Right-click it, *Copy IP*. For a host known by name, the address that name has now is copied. |
| Add a device that isn't a host | *Add Device...*, such as for a switch without an address. |
| Change a device | Double-click it, or press `F2`. |
| Take a device off | Right-click it, *Hide* or *Remove from the map*, or press `Delete`. |
| See hidden devices again | Right-click an empty part of the map, *Show hidden devices*. |
| Read a UniFi or Omada controller | *Controllers...*, then *Refresh*. See [Controllers](#controllers). |
| Ask a device with SNMP | *SNMP...* once, then right-click the device, *Ask with SNMP*, then *Refresh*. See [SNMP](#snmp). |
| Leave out phones and other clients | Right-click an empty part of the map, turn off *Show clients that aren't in the host list*, then *Refresh*. |
| Stop a refresh | *Stop*, which is where *Refresh* was. The map stays as it was. |
| Give a device's ports names | Right-click it, *Name ports...*. See [Names of ports](#names-of-ports). |
| Look for a device's ports again | Right-click it, *Look for open ports again*. What was found is kept, also after a restart, and the menu says when that was. |
| Scan all the usual ports of a device | Right-click it, *Port Scan...*. The [Network Scanner](../scanner/HELP.MD) opens and scans that one device. The item is only there while that plugin is on. |
| Move around | Drag an empty part of the map. The mouse wheel, `+` and `-` zoom. *Fit* or `0` shows all of it. |
| Have it in a window of its own | *Pop Out or Put Back the Window in This Pane* in the command palette. The same command puts it back; closing the window closes the tab too. |
| Tidy up | *Arrange* places every device anew so that lines don't cross, after asking if you placed some yourself. Lines that make a ring can still cross. |

With the keyboard alone: the arrow keys go from device to device, `Home` to the first, `Enter` or the menu key opens a device's menu, `F5` refreshes, `Esc` cancels, and `Tab` goes to the buttons. Termi-nous's shortcuts, such as `Ctrl+Shift+P`, work here too, also while the map is popped out: `Esc` in the command palette then goes back to it.

A switch is drawn with its ports, and those in use have the colour of their speed. If nothing says how many it has, the number is a guess.

**One IP address is one device.** Hosts that you saved more than once for the same address, such as for several web pages on different ports, are one device with all those ports. Its name is that of the first of them in the host lookup list. Below its address are its ports, or how many there are if there are more than four. They are all in its menu.

A line has five stripes. The two on the outside say what the connection is: copper, fibre or wireless, which has dashes too. The two inside those say which VLAN it is in, and the one in the middle how fast it is. Grey is not known. The legend in the corner has the colours. The small text at each end of a line is the port of the device there, shortened: `4` is port 4, `Gi1/0/4` is GigabitEthernet1/0/4. Its full name is read out by screen readers and is in *Edit Connection*.

**What you set stays.** *Refresh* never moves a device that you placed, and never changes a kind, a name or a connection that you set, nor the type, speed, VLAN and ports you gave one. It fills in the rest. A connection you took away isn't put back, and a device you hid stays hidden.

## Settings: correct and incorrect values

The map is saved by itself, in `networkMap` in `settings.json`, a moment after each change: also what *Refresh* found and the open ports. After a restart it is there as it was, and nothing is asked until you choose *Refresh*. The line at the bottom says when that last was.

### Devices

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* | `Switch in the hall` | empty, with no address either | One of the two is needed. |
| *Address* | `192.168.1.5`, `nas.lan`, empty | `http://nas.lan`, `nas.lan:22` | The name or IPv4 address alone. Without one, its ports can't be opened. |
| *MAC address* | `00:11:22:33:44:55`, `00-11-22-33-44-55`, empty | `00:11:22` | Six pairs. With it, a controller's device is known to be this one. |
| *Kind* | *Router*, *Switch*, ... | | *Not known* lets *Refresh* say what it is. |

The name and address of a host of the lookup list are changed in *All Hosts...*, in the command palette. What you set here for a device with an address, its kind, MAC address and names of ports, is saved in its host's record, so it is the same there. A device that has none yet gets one. To take a host off the map and keep it in the other plugins, clear *Network Map* there.

### Names of ports

*Name ports...* in a device's menu has the ports it is known to have. Choose one in the list, then type what it is, such as `Grafana` for 3000. The name is shown in the device's menu, and in the line at the bottom when the device is selected.

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* | `Grafana`, empty | | Up to 100 characters. Empty shows what was found again. |

A name is for that device alone, as the same port can be something else on another. To name a port for all of them, use the scanner's [*Port Services...*](../scanner/HELP.MD#what-each-port-is-for). A name stays when its port doesn't answer. The port is then marked *Not found the last time* in the window, and is looked for again with the others.

### Connections

*Edit Connection* has what you set for one connection. What you leave as *Not known* or *As found* is filled in by *Refresh*, and what you set goes before that. To go back to what was found, choose the first entry again, or empty the port.

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Type* | *Copper*, *Fibre*, *Wireless* | | The colour of the outside stripes. |
| *Speed* | *1 Gbps* | | What the two agreed on, not the most that the cable can do. The colour of the middle stripe. |
| *VLAN* | `20`, `trunk`, empty | `0`, `4095`, `20, 30` | A number from 1 to 4094, or `trunk` for a connection that carries several. The colour of the stripes between the outside and the middle. |
| *Port of ...* | `4`, `gi1/0/4`, `eth0` | `4 and 5` | One port, as it is printed on the device or named in it. A number alone is shown as *port 4*. |

What *Refresh* can find out:

| From | Type | Speed | VLAN | Ports |
|---|---|---|---|---|
| SNMP | if the device says what its ports are | yes | if the switch says which VLANs its ports are in | its own, and often the neighbour's |
| UniFi | wireless clients, and some devices | some devices | no | some devices: their own port, not the switch's |
| Omada | wireless clients, and access points on older controllers | between devices | yes, if the API key may read the site's networks, switch ports and Wi-Fi | the switch's, and sometimes both |

### Controllers

*Controllers...* has the UniFi and Omada controllers to read. Each needs a key that you make on the controller. Let it only view, if the controller offers that: nothing is ever changed there.

**UniFi Network** 9 or later: make an API key under *Settings > Control Plane > Integrations*.

**TP-Link Omada** controller 5.13 or later: make an application under *Settings > Platform Integration > Open API*, in *Client* mode with a viewer role. It shows the Omada ID, the client ID and the client secret.

Save the key or the client secret first, in the [Secret Vault](../vault/HELP.MD) or Windows Credential Manager, then choose it with the *...* button.

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Address* | `192.168.1.1`, `omada.lan:8043`, `https://unifi.lan` | `http://192.168.1.1` | Only HTTPS, so that the key can't be read on the way. |
| *Omada ID* | `abc123def456` | the controller's name | The long text of letters and digits on the Open API page. |
| *Client ID* | the client ID, or empty | the client secret | Empty: the saved password is an Omada API key (6.4 or later). |
| *Key or secret from* | `vault:unifi` | the key itself | Where it is saved. The key itself is never in `settings.json`. |

Without a port, UniFi is asked on 443 and Omada on 8043. For Omada with `https://` in front, it is 443.

What an Omada controller says of its own devices depends on its version. All versions from 5.13 say which switch an access point is connected to, if that switch is adopted by the controller too. What switches are connected to is known from 6.0. If some devices are left without a connection because the controller couldn't answer, *Refresh* says so, and why. Connect those by hand, or ask the switches with SNMP.

### Certificates

Most controllers make their own certificate, which Windows doesn't trust. At the first *Refresh* you are shown its SHA-256 fingerprint and asked whether to trust it. **Nothing has been sent to the controller at that point, not even the key.** Compare it with the one the controller has, such as in a browser on the controller itself, and choose *Yes* only if they are the same.

From then on, only that certificate is accepted for that controller. If another one turns up, the refresh stops before the key is sent and says so. If you gave the controller a new certificate, edit it in *Controllers...* and tick *Forget the certificate trusted for it*. If you didn't, find out why first.

### SNMP

*SNMP...* has one sign-in for all the devices you choose. Turn SNMP on in each device first, for reading only.

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| Version | 3, or 2c | 1 | Version 1 isn't supported. Version 3 is the safe one. |
| *Community from* (2c) | `vault:snmp` | `public` | Where the community is saved, not the community itself. |
| *User name* (3) | `reader` | empty | As it is set in the devices. |
| *Authentication* | SHA-256, SHA-512, SHA-1, MD5, none | | As in the devices. Prefer SHA-256 or SHA-512. |
| *Privacy* | AES-128, DES, none | AES-256 | As in the devices. Prefer AES-128. It needs an authentication. |
| Passwords | 8 characters or more | `secret` | SNMP asks for that. |
| *Port* | `161` | `0`, `70000` | 1 to 65535. |

**Version 2c sends the community as plain text to every device you ask.** Anyone on the way can read it. Choose devices one at a time with *Ask with SNMP*. *Ask all hosts with SNMP...*, in the menu of an empty part of the map, does it for all, after a question.

A device says its name, what it is, and which neighbours it hears of (LLDP and CDP). A switch also says which computer is on which port, when it is the only one there.

For devices that are connected on the map already, by hand or as a controller says, a switch adds the port and its speed, and copper or fibre if it knows. This works for connections between switches too. Not all switches say what the cable is: set it by hand by double-clicking the line.

If a device answers only in part, the map uses what it said, and the error log says what is missing.

### The settings file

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

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `id`, `from`, `to` | `1` | `"1"`, `0` | Whole numbers from 1, each device's its own. |
| `lookup` | `nas` | | Its name in the [host lookup list](../scanner/HELP.MD#the-host-lookup-list). Left out for a device that is only on the map, which has a `name`. |
| `aliases` | `["nas.lan"]` | `"nas.lan"` | What else the host lookup list calls the same address. Written by the map. |
| `kind` | `router`, `switch`, `accessPoint`, `server`, `storage`, `computer`, `phone`, `printer`, `camera`, `tv`, `other` | `toaster` | One of these. Left out, it isn't known. |
| `mac` | `00:11:22:33:44:55` | `00:11:22` | Six pairs. |
| `byHand`, `nameByHand`, `kindByHand`, `macByHand` | `true` | `"yes"` | You added the device, or set its name, kind or MAC address, so *Refresh* leaves it. For a host of the lookup list, its record there has the kind and MAC address you set. |
| `x`, `y`, `placed` | `0`, `120`, `true` | `"left"` | Where it stands. `placed` means that you put it there. |
| `ports`, `portsAt` | `[22, { "port": 443, "web": "https" }]`, `1798000000` | `["ssh"]` | The open ports found, and when, in seconds since 1970. Written by the map. |
| `portNames` | `[{ "port": 3000, "name": "Grafana" }]` | `{ "3000": "Grafana" }` | What you call its ports, for a device without an address. For others they are in the [host lookup list](../scanner/HELP.MD#the-host-lookup-list). |
| `refreshedAt` | `1798000000` | `"today"` | When *Refresh* last got an answer. Written by the map. |
| `hidden`, `snmp` | `true` | `"yes"` | Taken off the map, and asked with SNMP. |
| `port`, `farPort` | `port 4` | `4` | Text. `port` is the one of `from`, `farPort` the one of `to`. |
| `type` | `copper`, `fibre`, `wireless` | `cat6` | One of these. Left out, it isn't known. |
| `speed` | `1000` | `"1 Gbps"` | In Mbps, up to 1000000. |
| `vlan` | `20`, `"trunk"` | `"20"`, `4095` | A number from 1 to 4094, or `"trunk"` for several. Left out, it isn't known. |
| `legend` | `topLeft`, `topRight`, `bottomLeft`, `bottomRight` | `off` | The corner. It is always shown. |
| `showClients` | `true` (the default), `false` | `"no"` | Whether clients that aren't in the host list are put on the map. |
| `type` of a controller | `unifi`, `omada` | `UniFi Network` | One of these. |
| `omadacId`, `clientId` | as in *Controllers...* | | For Omada only. |
| `secretFrom` | `vault:unifi`, `cred:unifi` | the key | A saved password's place. |
| `version`, `port` of `snmp` | `2` or `3`, `161` | `"2c"` | `2` is version 2c, and is used if this is left out. |
| `communityFrom` | `vault:snmp` | `public` | Version 2c: where the community is saved. |
| `auth` | `none`, `md5`, `sha1`, `sha256`, `sha512` | `sha-256` | Version 3. `authFrom` is where its password is saved. |
| `privacy` | `none`, `des`, `aes` | `aes256` | Version 3. `privacyFrom` is where its password is saved. |

Termi-nous writes some more itself: `details` and `seen` (what a source said of a device, and which source), `by` (which source reported a connection), `cut` (connections you took away) and `certificate` (the fingerprint you trusted for a controller). Leave those as they are.

What can't be used is skipped, with a message.

## If something goes wrong

| What you see | What to do |
|---|---|
| *There is nothing to ask yet* | Add a controller, or choose *Ask with SNMP* for a device. |
| *... didn't answer* with SNMP | SNMP may be off in the device, its firewall may keep it from this computer, or the community is wrong: a device doesn't say so. |
| The API key or client secret is refused | Make a new one on the controller, and save it under the same name. For Omada, check the Omada ID too. |
| *... certificate ...* | See [Certificates](#certificates). |
| A device is there twice | The two have no IP address or MAC address in common. If one is known by its name, that name wasn't found, or is at another address: *Copy IP* in its menu says which. Otherwise edit yours, and give it the MAC address of the one that was found. |
| A device has no line | Nothing said what it is connected to. Drop it on the one that it is connected to. |
| A line is grey, or has no port | Nothing said it. Double-click the line and set it. |
| VLANs from Omada or a switch are missing | *Open Error Log* in the command palette says what couldn't be read. The API key may not be allowed to read the site's settings. Easy Managed switches have no SNMP. |
| A computer moved, and has two lines | One of them you made. Take it away with *Disconnect from*. |
| *No open ports found* | Only the ports for plugins are looked for. Add others in the scanner's [*Port Services...*](../scanner/HELP.MD#what-each-port-is-for), or use *Open with*. |
| It is saved for a plugin that is turned off | Tick the plugin in *Settings > Plugins*, then try again. |
| Phones and other clients crowd the map | Right-click an empty part of the map, turn off *Show clients that aren't in the host list*, then *Refresh*. |

If only one device or controller fails, the others are still read, and what the failed one said before stays on the map. *Open Error Log* in the command palette shows the reasons for recent failures, with their times.
