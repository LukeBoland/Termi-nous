# Remote hosts

What every kind of remote host shares. Each kind has a page of its own: [SSH](plugins/ssh.md), [Telnet](plugins/telnet.md), [Serial](plugins/serial.md), [Remote Desktop](plugins/rdp.md), [VNC](plugins/vnc.md), [RCON](plugins/rcon.md), [Web Consoles](plugins/webconsoles.md), [FTP](plugins/ftp.md), [TFTP Server](plugins/tftp.md), [Cloud & VMs](plugins/cloud.md). The [Network Scanner](plugins/scanner.md) finds hosts, and the [Network Map](plugins/netmap.md) shows how they are connected.

- [Production warnings and remote timezones](#production-warnings-and-remote-timezones)
- [The host lookup list](#the-host-lookup-list)
- [All your hosts in one window](#all-your-hosts-in-one-window)
- [Shared connection books](#shared-connection-books)

## Production warnings and remote timezones

Any remote host or profile (SSH, FTP, RDP, VNC, Telnet, Cloud & VMs, RCON, Web Consoles, or custom profiles in `settings.json`) can be configured with two safety and operational markers:

- **Production warning (`"production": true`):** displays a persistent, high-contrast red **⚠ PRODUCTION** warning banner and header/border on the session (and a **PROD** pill in section submenus and the session launcher) so you never mistake a production system for dev or staging.
- **Per-server remote timezone (`"timezone": "America/New_York"`):** accepts IANA names (`UTC`, `America/New_York`, `Europe/London`, `Australia/Darwin`, `Asia/Tokyo`, etc.: the hosts' Timezone lists offer the main city of every Windows time zone and others often picked, over 200 in all), Windows timezone names, or fixed UTC offsets (`UTC+9`, `UTC-05:30`), and displays the live remote local time, in large text, at the top right of the session's terminal area. That clock hides while the mouse is within 100 pixels of it (at 100% display scaling), so the text under it can be read, and comes back when the mouse moves away.

Serial port presets intentionally omit production warnings and remote timezones.

## The host lookup list

This is a lookup directory, like a phone book: one list of computers in which the plugins look up their hosts. It is `hostLookup` in `settings.json`, not a folder. Everything about a computer is there in one record: its name, address, *Production* mark, timezone, kind, MAC address and names of ports, and what each plugin needs to know about it. SSH, Telnet, Remote Desktop, VNC, FTP, RCON, Web Consoles and Cloud & VMs all read their hosts from it. The [Network Scanner](plugins/scanner.md) adds to it, and so does the [Network Map](plugins/netmap.md), which shows them as a map; each plugin's own window edits and removes them, and a change of address, *Production* mark or timezone reaches every plugin that has the computer. Hosts added in a plugin's window go to the record of their address. Up to version 0.1.23 each plugin had a list of its own: those are moved here when Termi-nous starts, after a copy of the settings is kept next to `settings.json`. [The format](../plugins/scanner/HELP.MD#the-host-lookup-list) is in the Network Scanner's help.

## All your hosts in one window

*All Hosts...* in the command palette lists every computer with its address, *Production* mark, timezone, the plugins that see it and its ports. Type in *Find* to see only those with that text, also in what a plugin calls them. Double-click one to edit it.

| To | Do this |
|---|---|
| Change a name, address, timezone, kind or MAC address | *Edit...*. It changes for every plugin. SSH tunnels through the host go on finding it. |
| Mark a computer as production | *Edit...*, *Production (PROD)*. A filled box means that only some of its entries are marked: tick or clear it for all of them, or leave it. |
| Name its ports | *Edit...*, choose the port in the list or type another, type what it is called, then *Set*. An empty name takes the name away. |
| Choose which plugins see it | *Edit...*, tick or clear them under *Plugins that can see this host*. |
| Change a user name, port or saved password | *Plugin settings...*, then the plugin. |
| Add or remove a computer | *Add...*, *Remove...*. Removing it takes it out of every plugin, after a question. |

Clearing a plugin hides the computer there and keeps its settings, so ticking it again brings it back as it was. Ticking a plugin that has nothing for the computer adds it there with the usual port. Adding the computer again in a plugin that it is hidden from, or opening it there from the Network Map, shows it there again. The plugins only keep their own windows and menus to it: a host hidden from one isn't blocked on the network.

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* | `nas` | empty, or another computer's name | Up to 100 characters. |
| *Address* | `192.168.1.20`, `nas.lan`, `fd00::5` | `https://nas.lan`, `nas.lan:22` | The address alone. Each address is one computer. |
| *Timezone* | `Europe/London`, `UTC+9`, empty | `London time` | An IANA name or an offset. |
| *MAC address* | `00:11:22:33:44:55`, empty | `00:11:22` | Six pairs. |
| *Port* | `3000` | `0`, `70000` | 1 to 65535. |

SSH has to see a host that a tunnel goes through, so change or remove the tunnel first. Cloud hosts are added in the Cloud & VMs window, which asks where they run.

## Shared connection books

Share the host lookup list, SSH hosts, SSH tunnels, RDP/VNC/Telnet hosts, serial ports, FTP sites and quick commands across a team as version-controlled JSONC files (comments and trailing commas supported, secret-like fields stripped automatically):

- *Export Connection Book to File...* writes your current host inventories and quick commands to a `.json` / `.jsonc` file.
- *Import Connection Book from File...* merges entries from a file into `settings.json` without overwriting existing local entries of the same name, and reloads every plugin immediately.
- A command from a book is shown, and asked about, before it first runs, and again if the book changes it. Commands imported by earlier versions run without asking.
- Set `"connectionBooks"` in `settings.json` to an array of file paths (plain strings, or `{ "path": "...", "overwrite": true }` to update existing entries of the same name; environment variables such as `%USERPROFILE%` are expanded) to sync automatically on startup and on demand via *Sync Shared Connection Books*.

