# Network Scanner: help

How to use each part of the Network Scanner plugin, what to type in its window, and what it is good for. The [readme](README.MD) has the full details.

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
| Look for other ports | Change *Ports* before you choose *Scan*. |
| Only see who is there | Empty *Ports*: computers are only pinged. |
| Stop | *Stop*, or close the window. What was found stays in the list after *Stop*. |
| Save a computer for another plugin | Select it, choose what for in *Add to*, then *Add*. See [Adding a host](#adding-a-host). |

A computer is listed when it answers a ping, or when one of the ports answers, even to say that it is closed. *Name* is what the network calls it, if it has a name there.

## Settings: correct and incorrect values

The plugin has no settings to save: these are the boxes at the top of its window, which start afresh each time.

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
| `8000-8100` | `8100-8000` | The end comes after the start. |
| `1-65535` for one computer | `0`, `70000` | 1 to 65535. |
| nothing | | Only ping. |

A scan makes at most 1,000,000 checks: addresses times ports. Every port of one computer takes some minutes; every port of a whole network is refused.

The ports to begin with are the usual ones of the plugins that hosts can be added to: FTP 21 and 990, SSH 22 and 2222, Telnet 23, web pages 80, 443, 8006, 8080 and 8443, Remote Desktop 3389, VNC 5900 and 5901, and RCON 25575 and 27015. A port's service is a guess from its number.

## Adding a host

*Add to* starts with the plugins that suit the ports found open, the likeliest first. After them come the open ports that aren't known, for each plugin, then every plugin with its usual port, for a computer whose port wasn't looked for. Double-clicking a computer adds it to the one shown.

What is added is there at once in the plugin's tab and in its window of hosts, where you can add a user name, a saved password and the rest.

| What it says | What it means |
|---|---|
| *... is added to SSH.* | It is in the SSH tab. |
| *SSH has it already, as ...* | A host with that address and port is saved there. Nothing was changed. |
| *... is saved for Telnet, which is turned off.* | It will be in the Telnet tab once you tick *Telnet* in *Settings > Plugins*. |
| *Close the window that is open in Termi-nous first.* | A window such as *SSH Hosts* is open. Saving it would undo this. |

### The hosts directory

Computers added here are kept in one list, `hostDirectory` in `settings.json`, that the other plugins read next to their own lists. A computer added to several plugins is there once: its address, *Production* mark and timezone are shared, so changing them in one plugin's window changes them for all. The user name, port, saved password and everything else belong to each plugin. Removing it in one plugin's window leaves it in the others.

```json
"hostDirectory": [
  { "name": "nas", "host": "192.168.1.20", "timezone": "Europe/London",
    "plugins": { "ssh": { "port": 22, "user": "me" }, "webconsoles": { "url": "https://{host}:5001/" } } }
]
```

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `host` | `192.168.1.20`, `nas.lan` | `https://nas.lan` | The address alone, used by all of its plugins. |
| `plugins` | `"ssh": { "port": 22 }`, `"rdp": {}` | `"ssh": true`, `["ssh"]` | Under each plugin's id (`ssh`, `telnet`, `rdp`, `vnc`, `ftp`, `rcon`, `webconsoles`, `cloud`), what that plugin's own list would have, but for the address. |
| `url` of `webconsoles` | `https://{host}:5001/` | `{host}` | `{host}` stands for the address. |

Hosts you saved before stay in the plugins' own lists, and so do those you add in a plugin's window.

## If something goes wrong

| What you see | What to do |
|---|---|
| A computer that is on isn't listed | Its firewall may ignore pings and drop the ports looked for, as Windows does by default. Add a port that you know is open on it. |
| An open port isn't shown | It was slow to answer: each has 0.7 seconds, once. Scan that computer alone. |
| *There is no computer called ...* | Check the name, or use the address. A name in `~/.ssh/config` isn't known to the network. |
| *Addresses* is empty at the start | This PC isn't on a network with a way out. Type the range yourself. |
| It suggests the wrong network | With a VPN or a virtual switch there are several. Type the one you mean. |
| *... couldn't be added* | The status line says why. `settings.json` may have an error in it, or be open in another program. |
| Everything seems to be there, on every address | A router or VPN is answering for them. Look at the ports instead, or scan from inside that network. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
