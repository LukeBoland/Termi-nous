# Network Scanner: help

How to use each part of the Network Scanner plugin, what to type in its window, and what it is good for. The [reference](../../docs/plugins/scanner.md) has the full details.

**Scan only networks that are yours, or that you have been told you may scan.** Trying many ports looks like an attack to whoever watches the network, and many workplaces and providers forbid it. Nothing is scanned until you choose *Scan*.

## What it's good for

- Finding the address a new router, NAS, camera or Raspberry Pi was given.
- Seeing which of your computers have SSH, Remote Desktop or VNC turned on, and saving them as hosts without typing addresses.
- Checking that a port you meant to close is closed, or that a service you started can be reached from this PC.
- Making a list of the web pages of the devices on a network, for the *Web Consoles* tab.

## How to use each function

| To do this | Do this |
|---|---|
| Open it | *Network Scanner...* in the command palette, or its page in Settings. |
| Scan your network | *Addresses* has this computer's network already. Choose *Scan*. |
| Look for other ports | Change *Ports and ranges* before you choose *Scan*: single ports, ranges or both, such as `22, 80, 8000-8100`. |
| Only see who is there | Empty *Ports and ranges*: computers are only pinged. |
| Stop | *Stop*, or close the window. What was found stays in the list after *Stop*. |
| See what a port is probably for | The last column says, from [a list you can edit](#what-each-port-is-for). |
| List a computer that doesn't answer | Type its name or address in *Not found?*, then *Add by Hand*. See [Adding a computer by hand](#adding-a-computer-by-hand). |
| Look at one computer's ports | Select it, then *Scan Selected*. The rest of the list stays. |
| Scan a device on the Network Map | Right-click it there, *Port Scan...*. It is scanned at once, for the ports in *Ports and ranges*. |
| Connect to ports that were just found | Answer *Yes* when the scan ends, then choose the plugin that opens each. See [New open ports](#new-open-ports). |
| Save a computer for another plugin | Select it, choose what for in *Add to*, then *Add*. See [Adding a host](#adding-a-host). |

A computer is listed when it answers a ping, or when one of the ports answers, even to say that it is closed. One on your own network that ignores both is listed at the end of the scan, if Windows found it there. *Name* is what the network calls it, if it has a name there.

## Settings: correct and incorrect values

The list of what each port is for is saved, and which ports you were asked about. The boxes at the top of the window start afresh each time.

### Addresses to scan

Several can be given, with commas or spaces between them, up to 4096 addresses in all.

| Correct | Incorrect | Why |
|---|---|---|
| `192.168.1.0/24` | `192.168.1.*`, `192.168.1.0/33` | A network and the length of its prefix, 0 to 32. Its first and last addresses are left out: they aren't computers. |
| `192.168.1.1-50`, `192.168.1.200-192.168.2.20` | `192.168.1.50-1` | The end comes after the start. |
| `192.168.1.5` | `192.168.1.300`, `192.168.1` | Four numbers, each 0 to 255. |
| `nas.lan`, `nas` | `http://nas.lan`, `nas.lan:22` | The name alone. |
| `10.0.0.0/20` | `10.0.0.0/8` | Too many addresses for one scan. |
| | `fd00::12`, `fe80::1` | Only IPv4 addresses can be scanned. |

### Ports to look for

| Correct | Incorrect | Why |
|---|---|---|
| `22`, `22, 80, 443` | `ssh` | Numbers, not names. |
| `8000-8100`, `22, 80, 8000-8100` | `8100-8000` | The end comes after the start. |
| `1-65535` for one computer | `0`, `70000` | 1 to 65535. |
| nothing | | Only ping. |

A scan makes at most 1,000,000 checks: addresses times ports. Every port of one computer takes some minutes, twice as long if its firewall drops them; every port of a whole network is refused.

The ports to begin with are those in the list below that are for a plugin: FTP 21 and 990, SSH 22 and 2222, Telnet 23, web pages 80, 443, 8006, 8080 and 8443, Remote Desktop 3389, VNC 5900 and 5901, RCON 25575 and 27015, and any you add there for a plugin.

### What each port is for

*Port Services...* has the list of what is usually on each port, such as 22 for SSH and 3306 for MySQL. It is a guess from the number: any program can use any port. Add, change and remove entries there, then choose *OK*. *Built-in List* goes back to the one Termi-nous comes with (*Cancel* undoes that too).

An entry's *Add hosts to* decides which plugin *Add to* offers first for that port. If your SSH server is on port 7022, add 7022 as *SSH*, for *SSH*.

Your changes are kept in `portServices` in `settings.json`, as the whole list:

```json
"portServices": [
  { "port": 22, "name": "SSH", "plugin": "ssh" },
  { "port": 3306, "name": "MySQL" },
  { "port": 7022, "name": "SSH", "plugin": "ssh" },
  { "port": 9443, "name": "Router", "plugin": "webconsoles", "https": true }
]
```

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Port* / `port` | `22`, `7022` | `0`, `70000`, `"22"`, a port that is there already | A number from 1 to 65535, each once. |
| *Service* / `name` | `SSH`, `Router page` | empty | Up to 60 characters. |
| *Add hosts to* / `plugin` | `ssh`, `rdp`, `vnc`, `webconsoles`, `ftp`, `telnet`, `rcon`, or left out | `SSH server` | The plugin's id. Left out, the port is only named. |
| `https` | `true` | `"yes"` | For `webconsoles`: the page's address starts with `https://`. |

An entry that can't be used is skipped, with a message, and is gone once you save the list from the window. Take `portServices` out of the file for the built-in list.

**Open ports that aren't in the list** are asked for a web page: an ordinary request for `/`, then the same over HTTPS if that gets none. If one answers, the port is shown as a *web page* and *Add to* offers *Web Consoles* with the right address. Any certificate will do for this check, and none is saved as trusted: Web Consoles asks about it when you open the page. Redirects aren't followed and no passwords or cookies are sent. Each request has 2 seconds, and at most 100 ports of one computer are asked.

**Keep printers and industrial devices in the list.** Some printers print whatever is sent to port 9100, and old machine controllers can be upset by a request they don't know. Their usual ports (9100 to 9102, 102, 502, 20000, 44818) are in the built-in list, so they aren't asked. If you remove them, they are.

## Adding a computer by hand

Many computers don't answer pings, Windows' own firewall among the reasons. A scan still finds those on your own network, but not those beyond a router or a VPN. Type the name or address of one in *Not found?* and choose *Add by Hand* (or press Enter). Nothing is sent to it. It is then in the list like the others, and stays there through later scans until you close the window:

- *Scan Selected* looks at its ports, those in *Ports and ranges*, whether it answers a ping or not.
- *Add* saves it for a plugin, with an open port or the plugin's usual one.

| Correct | Incorrect | Why |
|---|---|---|
| `nas.lan`, `nas`, `192.168.1.5` | `192.168.1.0/24`, `nas, router` | One computer at a time. |
| | `http://nas.lan`, `nas.lan:22` | The name or address alone. |
| | `fd00::12` | Only IPv4 addresses. |

If it is in the list already, it is selected there instead.

## New open ports

When a scan ends, or you stop it, and there are new open ports in the list, Termi-nous asks once about all of them: *Make them available for direct connection?*

- **Yes** opens *Open Ports With*, where you choose which plugin opens each port. The likeliest is chosen already, going by [the list](#what-each-port-is-for) and by which ports served a web page; the others say *(don't add)*. Select one port or several (`Ctrl` or `Shift` and click), choose in *Open with*, then *OK*. The ports are then in those plugins' tabs, as if you had [added them](#adding-a-host).
- **No** adds nothing.

A port is new if no plugin has a host with that address and port, and you haven't answered about it before. Ports you said *No* to, or left at *(don't add)*, aren't asked about again; *Add to* still adds them. *Cancel* in *Open Ports With* isn't an answer: the next scan asks again. While you are working in another window of Termi-nous, the question waits until you come back to the scanner.

The ports you answered about are kept in `scannedPorts` in `settings.json`, under the address or name they were scanned by. To be asked again about a computer, take its line out; to be asked about everything again, take `scannedPorts` out.

```json
"scannedPorts": { "192.168.1.20": [22, 80, 3306] }
```

This goes by address: a computer that gets another one is asked about again, and one that gets the address of another isn't asked about the same ports. Scan by name where addresses change.

## Adding a host

*Add to* starts with the plugins that suit the ports found open, going by [the list](#what-each-port-is-for) and by which ports served a web page. After them come the other open ports, for each plugin, then every plugin with its usual port, for a computer whose port wasn't looked for. Double-clicking a computer adds it to the one shown.

What is added is there at once in the plugin's tab and in its window of hosts, where you can add a user name, a saved password and the rest.

| What it says | What it means |
|---|---|
| *... is added to SSH.* | It is in the SSH tab. |
| *SSH has it already, as ...* | A host with that address and port is saved there. Nothing was changed. |
| *... is saved for Telnet, which is turned off.* | It will be in the Telnet tab once you tick *Telnet* in *Settings > Plugins*. |
| *Close the window that is open in Termi-nous first.* | A window such as *SSH Hosts* is open. Saving it would undo this. |

### The host lookup list

The host lookup list is one list of computers, like a phone book, in which the other plugins look up their hosts. It is a part of `settings.json` called `hostLookup`, not a folder. Computers added here go into it. A computer added to several plugins is there once: its address, *Production* mark and timezone are shared, so changing them in one plugin's window changes them for all. The user name, port, saved password and everything else belong to each plugin. Removing it in one plugin's window leaves it in the others. *All Hosts...* in the command palette shows and edits the whole list in one window.

```json
"hostLookup": [
  { "name": "nas", "host": "192.168.1.20", "timezone": "Europe/London", "type": "storage",
    "portNames": [ { "port": 3000, "name": "Grafana" } ], "hiddenFrom": [ "vnc" ],
    "plugins": { "ssh": { "port": 22, "user": "me" },
                 "webconsoles": [ { "url": "https://{host}:5001/" }, { "name": "Grafana", "url": "http://{host}:3000/" } ] } }
]
```

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `host` | `192.168.1.20`, `nas.lan` | `https://nas.lan` | The address alone, used by all of its plugins. |
| `plugins` | `"ssh": { "port": 22 }`, `"rdp": {}` | `"ssh": true`, `["ssh"]` | Under each plugin's id (`ssh`, `telnet`, `rdp`, `vnc`, `ftp`, `rcon`, `webconsoles`, `cloud`), what that plugin's own list would have, but for the address. |
| More than one entry | `"ssh": [ {}, { "name": "nas 2", "port": 2222 } ]` | two computers with the same `host` | Such as for two ports. Each needs a `name` of its own in that plugin; without one it has the computer's. |
| `production`, `timezone` | `true`, `UTC` | `"yes"` | The computer's. An entry of a plugin can have its own, which then goes before it. |
| `type` | `storage`, `server`, `switch` | `nas` | One of the [kinds of the Network Map](../netmap/HELP.MD#devices). |
| `portNames` | `[ { "port": 3000, "name": "Grafana" } ]` | `{ "3000": "Grafana" }` | What you call its ports. |
| `hiddenFrom` | `[ "vnc", "netmap" ]` | `"vnc"` | The plugins that don't see it. What they have for it is kept. `netmap` is the Network Map. |
| `url` of `webconsoles` | `https://{host}:5001/` | `{host}` | `{host}` stands for the address. |

Up to version 0.1.23 each plugin had a list of its own (`hosts`, `telnetHosts`, `rdpHosts` and so on). When a later version starts, it moves those hosts here, after keeping a copy of the settings as `settings.before-one-host-list-` with the date and time, next to `settings.json`. Computers that were in several lists with the same address become one. Version 0.1.23 and earlier can't read a list of entries, so don't add hosts there afterwards.

## If something goes wrong

| What you see | What to do |
|---|---|
| A computer that is on isn't listed | It may be asleep. Beyond a router or a VPN, its firewall may ignore pings and drop the ports looked for, as Windows does by default. [Add it by hand](#adding-a-computer-by-hand), or look for a port that you know is open on it. |
| A port is named wrongly | The name is a guess from the number. Change it in *Port Services...*. |
| A web page's port has no name | It took more than 2 seconds to answer, or wants something other than a request for `/`. Use *Scan Selected* to ask again. |
| It doesn't ask about an open port | You answered about it before, or a plugin has it already. Select the computer and use *Add to*. See [New open ports](#new-open-ports). |
| An open port isn't shown | It was slow to answer: each has 0.7 seconds, and those of a computer that was found are tried twice. Use *Scan Selected* to try again. |
| *There is no computer called ...* | Check the name, or use the address. A name in `~/.ssh/config` isn't known to the network. |
| *Addresses* is empty at the start | This PC isn't on a network with a way out. Type the range yourself. |
| It suggests the wrong network | With a VPN or a virtual switch there are several. Type the one you mean. |
| *... couldn't be added* | The status line says why. `settings.json` may have an error in it, or be open in another program. |
| Everything seems to be there, on every address | A router or VPN is answering for them. Look at the ports instead, or scan from inside that network. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
