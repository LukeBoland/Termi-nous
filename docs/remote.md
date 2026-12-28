# Remote hosts and files

- [Production warnings and remote timezones](#production-warnings-and-remote-timezones)
- [The host lookup list](#the-host-lookup-list)
- [All your hosts in one window](#all-your-hosts-in-one-window)
- [Shared connection books](#shared-connection-books)
- [Remote files (SFTP)](#remote-files-sftp)
- [SSH tunnels](#ssh-tunnels)
- [Remote Desktop](#remote-desktop)
- [VNC](#vnc)
- [RCON (Game Servers)](#rcon-game-servers)
- [Web Consoles](#web-consoles)
- [FTP](#ftp)
- [TFTP server](#tftp-server)
- [File transfers over serial and telnet](#file-transfers-over-serial-and-telnet)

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

## Remote files (SFTP)

*An overview. The full reference: [SSH](plugins/ssh.md).*

Press `Ctrl+Shift+L` in an SSH session, or choose *Toggle Remote Files Sidebar (SFTP)* in the command palette, to show the files on its host beside the terminal. The sidebar follows the shell: when you `cd`, it goes there too. It knows where the shell is from OSC 7, or from the `user@host: ~/folder` title that most Linux prompts set. You can browse elsewhere in the meantime; the next `cd` brings it back.

- **Double-click** a folder to open it, or a file to download it to your Downloads folder. A name that is already there gets a number, such as *report (2).pdf*.
- **Drop files or folders** from Explorer onto the sidebar, or use its upload button, to upload them to the folder shown. Before uploading a folder it says how many files and how much that is, and asks; it also asks before replacing anything already there. A folder that is already there is merged with the one uploaded: files with the same names are replaced, and others are kept.
- **Drag** a file or folder out of the sidebar into Explorer, or onto the desktop, to copy it there. Explorer is told the names and sizes straight away, and each file is downloaded when it is dropped, so nothing is fetched while you are still dragging. Termi-nous waits while the files come down.
- **Right-click** to download a file or a whole folder, here or somewhere else, upload a folder, rename, delete, make a folder, or copy a remote path.
- The buttons along the top go up a folder, refresh, upload and close. A transfer shows its progress at the bottom, with a button to cancel it.

The sidebar opens its own SSH connection, with the same host, user, port and key as the session. If it needs a password or a key's passphrase, a small box asks for it; see [Passwords for tunnels and files](passwords-and-logs.md#passwords-for-tunnels-and-files). Sessions that run a command of their own, such as `ssh host -t tmux`, can't show their files. Links inside folders are skipped rather than followed, and remote names that Windows doesn't allow, such as `what?.txt`, are saved with `_` in place of the characters it refuses.

### PR diff and selective SFTP upload

Choose *Diff PR & Upload Changed Files...* in the SSH submenu (*SSH: Diff PR with Host & Upload Changed Files...* in the command palette) to compare a pull request's changed files against a remote directory over SSH and upload only what changed:

- **Source of file list:** fetch a GitHub PR's changed files via `gh pr view <number> --json files` (or PR URL), diff your local git branch against a base ref (`git diff --name-status`), or read a file list on disk (`gh` or GitHub JSON, `git diff` output, or one path a line).
- **Remote comparison:** compares each PR file with the same file in the remote directory, by SHA-256 through `sha256sum` over ssh (*Compare exact SHA-256 on remote*, on by default), or else by size and time. Each file is *New*, *Changed*, *Unchanged*, *Deleted in PR* or *Missing locally*, and only new and changed files are pre-selected. See the [SSH reference](plugins/ssh.md).
- **Selective upload:** uploads the checked files over SFTP directly into their matching relative paths on the SSH host, creating remote parent directories as needed.

## SSH tunnels

*An overview. The full reference: [SSH](plugins/ssh.md).*

A tunnel forwards a port through one of your saved SSH hosts, without a terminal:

- **Local:** a port on this computer leads to an address the server can reach, such as a database behind it.
- **Remote:** a port on the server leads back to an address this computer can reach.
- **Dynamic:** a SOCKS proxy on this computer, with connections made from the server.

Add them in the *SSH Hosts and Tunnels* window, or with *Add a tunnel...* in the SSH menu. The SSH menu lists each tunnel with its state: *Off*, *Connecting*, *Open*, *Retrying* or *Failed*. Choose one to start or stop it. *Stop All SSH Tunnels* in the command palette stops them all. A tunnel that drops is tried again after 2 seconds, then 4, 8 and so on up to once a minute. A banner says when one opens, drops or fails, and why.

A tunnel that needs a password, a key's passphrase or a decision about a new host key asks in a small box; see [Passwords for tunnels and files](passwords-and-logs.md#passwords-for-tunnels-and-files). A refused or cancelled login, or a host key that isn't accepted, stops the tunnel; other problems, such as a port in use or the server being unreachable, are retried.

```jsonc
"tunnels": [
  { "name": "Database", "host": "Web", "type": "local", "listenPort": 15432, "targetHost": "db", "targetPort": 5432, "autoStart": true },
  { "name": "Proxy", "host": "Web", "type": "dynamic", "listenPort": 1080 },
  { "name": "Preview", "host": "Web", "type": "remote", "listenPort": 8080, "targetHost": "localhost", "targetPort": 3000 }
]
```

`bindAddress` sets the address to listen on, such as `*` for all of them. Without it, only this computer (or, for a remote tunnel, the server itself) can connect.

## Remote Desktop

*An overview. The full reference: [Remote Desktop](plugins/rdp.md).*

The *RDP* tab (its `Ctrl+Alt+F` key, by its place on the bar) opens Remote Desktop sessions in panes. *Remote Desktop Connection* offers the computers Remote Desktop Connection has connected to lately, and *Another computer...* asks for one (`name`, `name:port` or `[IPv6]:port`). *Add a host...* in the tab's menu and *Remote Desktop Hosts...* in the command palette keep hosts with a name, the port, a user name to suggest, a saved password to sign in with, the administrative session (`/admin`) and whether to sign in through Windows first.

It is Windows' own Remote Desktop control (`mstscax.dll`, what Remote Desktop Connection itself is built on) at work, in the pane:

- The remote desktop fills the pane, and follows it when the pane or the window changes size (dynamic resolution, where the computer supports it, as Windows and xrdp do). *Pop Out or Put Back the Window in This Pane* in the command palette makes it a window of its own, which can be resized, maximized or moved to another monitor, and puts it back.
- The keyboard goes to the remote computer while its pane is the active one. The clipboard is shared both ways.
- The certificate warning, for a computer whose certificate can't be checked, comes up over the pane, as in Remote Desktop Connection.
- **Sign in through Windows first** (Network Level Authentication, the usual for Windows computers, and what *Another computer...* uses) has Windows ask for the password before connecting, and save it if you let it (in Windows Credential Manager). Turn it off for computers that show their own sign-in screen, such as Linux with xrdp: you then sign in on the remote screen, in the pane. Either way the password is never seen by Termi-nous, unless the host names one. A host's user name is filled in for you.
- **Password from** names a saved password for a host to sign in with, so that Windows needn't ask: a Secret Vault entry, `vault:<name>`, a generic Windows Credential Manager entry, `cred:<name>`, as `cmdkey /generic` saves them (the box lists those there are), or a password manager's entry, read through the Password Managers plugin: `op:<id>` (1Password), `bw:<id>` (Bitwarden), `dashlane:<id>`, `keeper:<uid>` or `keepass:<database>|<entry path>`, the database being one of the plugin's. The *...* button beside the box chooses one: the Secret Vault's and Credential Manager's are listed at once, and *Look in password managers* adds theirs (asking to unlock a locked KeePass database or Bitwarden first). A locked database or Bitwarden asks for its master password as the session starts. Termi-nous reads it as the session starts, hands it to Remote Desktop and wipes its own copy. `settings.json` holds only the name (`"passwordFrom"`). If the entry isn't there, the pane says so and Windows asks as usual.
- Closing the tab disconnects, as closing Remote Desktop Connection does: the remote session goes on, to be connected to again. When the session ends there (you sign out, or the computer ends it) or the connection fails, the pane says why.

```jsonc
"rdpHosts": [
  { "name": "Build server", "host": "build01.example.com", "user": "EXAMPLE\\builder" },
  { "name": "Lab", "host": "10.0.0.20", "port": 3390, "admin": true, "passwordFrom": "vault:lab-admin" },
  { "name": "Linux desktop", "host": "192.0.2.30", "user": "me", "nla": false }
]
```

## VNC

*An overview. The full reference: [VNC](plugins/vnc.md).*

The *VNC* tab (its `Ctrl+Alt+F` key, by its place on the bar) opens VNC sessions in panes, with a VNC client of Termi-nous's own. *VNC Connection > Another computer...* asks for a computer, written as VNC writes it: `name` (display 0, port 5900), `name:1` (display 1, port 5901), `name::5999` (a port), and IPv6 in brackets (`[fe80::1]:1`). *Add a host...* in the tab's menu and *VNC Hosts...* in the command palette keep hosts with a name, the port, a saved password, and whether to only view the screen.

- The remote screen is scaled to fit the pane, keeping its shape, with black bands around it where the shapes differ. *Pop Out or Put Back the Window in This Pane* makes it a window of its own, which can be resized or maximized.
- The keyboard and mouse go to the remote computer while its pane is the active one: Ctrl and Alt shortcuts as they are, AltGr characters, characters made with dead keys (such as ´ then e for é, composed by Windows), and the mouse wheel. *VNC: Send Ctrl+Alt+Del* in the command palette sends that. A host marked *view only* gets neither.
- The clipboard is shared both ways. VNC's clipboard carries Latin-1 only, so characters outside it (such as `€`) arrive as `?`.
- When the server wants a password, a box asks for it, and *Remember it* keeps it in Windows Credential Manager (as `Termi-nous VNC host:port`) so it isn't asked for again. A password that is refused is asked for again, up to three times, and a remembered one that is refused is forgotten. VNC passwords are 8 characters at most.
- A host's **Password from** names the server's password saved elsewhere, tried before any other: a Secret Vault entry, `vault:<name>`, a generic Windows Credential Manager entry, `cred:<name>`, as `cmdkey /generic` saves them, or a password manager's entry, as for [Remote Desktop hosts](#remote-desktop); the *...* button chooses one. If the server refuses it, the pane says so and the box asks; the entry itself is left alone.
- Sign-in is VNC's password or none. Servers that insist on another kind (VeNCrypt or TLS, as TigerVNC does by default, or Apple's) say so when connecting; set them to allow a VNC password (TigerVNC: `-SecurityTypes VncAuth`). VNC's password sign-in doesn't encrypt the session, so outside your own network use it through an SSH tunnel (see [SSH](#ssh-tunnels)).
- The screen comes compressed with ZRLE where the server offers it (as TigerVNC, x11vnc, RealVNC and most others do), with a zlib decompressor of Termi-nous's own, and otherwise as Hextile, RRE, CopyRect or Raw. Tight isn't supported.
- Closing the tab disconnects. When the server ends the session or the connection fails, the pane says why.

```jsonc
"vncHosts": [
  { "name": "Lab Linux", "host": "10.0.0.30", "port": 5901, "passwordFrom": "cred:lab-vnc" },
  { "name": "Kiosk", "host": "kiosk.example.com", "viewOnly": true }
]
```

## RCON (Game Servers)

*An overview. The full reference: [RCON](plugins/rcon.md).*

The *RCON* tab connects to Source RCON game servers (Minecraft, Counter-Strike 2, Factorio, Ark: Survival Evolved, TF2, Palworld and other Source RCON-compatible servers) directly inside a terminal pane with a native RCON TCP client (`rcon.dll`):

- Save servers under *RCON Servers...* (or *Add an RCON server...* in the RCON submenu) with host, port (default `25575` / `27015`), optional saved password reference (`vault:`, `cred:`, or password manager entry), production warning, and per-server remote timezone.
- Prints each answer packet as it arrives (a long answer split into several packets isn't joined), command history, and masked password prompts if no credential reference is configured.

## Web Consoles

*An overview. The full reference: [Web Consoles](plugins/webconsoles.md).*

The *Web Consoles* tab keeps the web pages you manage things with (a router, a NAS, Proxmox or ESXi, iLO or iDRAC, a printer, Home Assistant) one click away. Each opens in a Termi-nous pane with Windows' Edge WebView2 Runtime (`webconsoles.dll`), under a toolbar with *Back*, *Reload*, *Home* and *Open in Browser*. Sign-ins are remembered between sessions.

- Save pages in *Web Consoles...* (or *Add a web console...* in the tab's menu) with a name and the page's address (`http://` or `https://`, with any path). Each can be marked as a production system and given a timezone, like other hosts. *Web Page* in the menu opens an address once, without saving it.
- **Self-signed certificates:** management pages often have a certificate Windows doesn't trust, which WebView2 refuses. A server on the local network has its certificate accepted without a word: an address that is loopback, private (`10.x`, `172.16`–`172.31.x`, `192.168.x`), link-local (`169.254.x`, `fe80::`) or unique local IPv6 (`fc00::/7`), or a name that only a local network has (one label such as `nas`, `localhost`, or ending in `.local`, `.lan`, `.home.arpa`, `.internal` or `.localdomain`). It is judged by the name or address in the address bar; nothing is looked up. To turn this off, untick *Accept untrusted certificates from servers on the local network without a warning* in *Web Consoles...* (`"webConsolesAcceptLocalNetworkCertificates": false` in `settings.json`). For a server elsewhere (a name in a public domain, or over a VPN), tick *Accept this server's certificate even if Windows doesn't trust it* on that page: only the page's own host and port are excused, and the toolbar shows **⚠ Untrusted certificate accepted** for as long as the pane is open. While Termi-nous runs, WebView2 remembers an accepted certificate for that host and port, so another page on the same server opened in the meantime gets it too.
- **Favicons:** when a saved page loads, its icon is saved in `%LOCALAPPDATA%\Termi-nous\WebConsoles\Favicons` and shown beside the page in the Web Consoles menu, both for starting it and for its open sessions. A page that hasn't been opened yet has no icon; a changed icon replaces the saved one the next time the page loads.
- Pages are saved under `webConsoles` in `settings.json`:

  ```json
  "webConsoles": [
    { "name": "Proxmox", "url": "https://pve.lan:8006/", "acceptUntrustedCertificate": true, "production": true },
    { "name": "Router", "url": "http://192.168.1.1/" }
  ]
  ```

## FTP

*An overview. The full reference: [FTP](plugins/ftp.md).*

Choose *FTP Sites...* in the command palette, or *FTP sites...* in the SSH tab's menu, to browse the files on an FTP server in a window of their own. *New Site...* saves a site: its host and port, a user name (empty to log in as anonymous), how it is protected, a folder to start in, and where its password is saved, if it is. Sites are kept under `ftpSites` in `settings.json`. Passwords aren't saved there: *Connect* asks for one, or reads the one the site's *Password from* names (a Secret Vault entry, `vault:<name>`, a generic Windows Credential Manager entry, `cred:<name>`, as `cmdkey /generic` saves them, or a password manager's entry, as for [Remote Desktop hosts](#remote-desktop); the *...* button chooses one; `"passwordFrom"`), asking instead if the server refuses it. Termi-nous keeps the password in memory only while connected, to connect again when the server drops an idle connection.

- **Protection:** *FTP over TLS, required* (explicit FTPS, `AUTH TLS`, the default) won't go on if the server doesn't offer TLS. *FTP over TLS from the start* is implicit FTPS, usually on port 990. *Plain FTP* sends the password and files unprotected, so choose it only for a server that offers nothing else, on a network you trust. TLS is Windows' own, and covers the files as well as the commands.
- **Certificates:** a certificate Windows trusts for the host is accepted. For any other, such as a device's self-signed one, Termi-nous shows why it isn't trusted and its SHA-256 fingerprint, and asks whether to trust it for that site. Saying yes saves the fingerprint with the site (`certificate`), and from then on that certificate, or any certificate Windows trusts for the host, is accepted.
- **Files:** double-click a folder to open it (`Backspace` goes up, `F5` reads it again), or type a path and press `Enter`. *Download...* asks for a folder and copies the selected files and folders there; *Upload...*, or dropping files and folders from Explorer onto the window, copies them into the folder shown. It asks before replacing what is already there. *Rename* (or `F2`), *Delete* (folders with everything in them, after asking) and *New Folder...* do what they say. *Cancel* stops a transfer: a cancelled download leaves no file, and a cancelled upload is deleted from the server.
- Passive mode only, binary transfers. Links on the server are listed but not followed when copying folders.

## TFTP server

*An overview. The full reference: [TFTP Server](plugins/tftp.md).*

Choose *TFTP Server...* in the command palette to serve a folder over TFTP, for switches, routers, phones and other devices that load firmware and configurations that way, or save them back.

- **Folder:** what devices can download, and where their uploads go. It starts as `%USERPROFILE%\TFTP`. Devices can't reach anything outside it.
- **Listen on:** all networks, this computer only, or one network. The port is TFTP's own, 69, unless you change it.
- **Uploads** can be turned off, and by default they can't replace a file that is already there. An upload only takes the place of the old file once it has all arrived.
- **Start** and **Stop**. While it runs, a green **TFTP** mark sits at the end of the tab bar; click it to open the window. Closing the window leaves the server running; *Stop TFTP Server* in the command palette stops it.
- The window lists each transfer as it happens: when, which device, which file, which way, how far, and how it ended. With the window closed, a banner says when a transfer ends.
- Devices on other computers can only reach the server if Windows Firewall lets them. *Allow through Windows Firewall...* adds a rule for Termi-nous, on private and work networks only, after asking for administrator approval.

Larger blocks, transfer size, timeout and window size are agreed with devices that ask for them, which makes big images much quicker. Binary (octet) and text (netascii) modes are both supported. If another TFTP server already has the port, Termi-nous says so.

## File transfers over serial and telnet

*An overview. The full reference: [Serial](plugins/serial.md) and [Telnet](plugins/telnet.md).*

In a serial or telnet session, the command palette has *Send Files with ZMODEM...*, *Send Files with YMODEM...*, *Send a File with XMODEM...*, *Receive Files with ZMODEM*, *Receive Files with YMODEM* and *Receive a File with XMODEM...*, each starting with *Serial:* or *Telnet:*.

- **ZMODEM** streams, with CRC-32 (or CRC-16 if the other side wants it), and when a block arrives damaged it carries on from where the damage was, rather than starting again. When the other side starts sending with ZMODEM (such as `sz file` on a Linux device), receiving starts by itself.
- **YMODEM** sends a batch of files with their names and sizes, in 1K blocks.
- **XMODEM** sends one file, in 1K blocks (XMODEM-1K); receiving takes 128-byte and 1K blocks, with a CRC or a checksum. XMODEM sends no name or size, so a file received is named when you start, and the padding at its end is taken off.

Received files go to your Downloads folder, under the names the other side gives (only the name, never a folder, and never over a file that is already there: *name (2).ext* instead). While a file goes, the session shows its progress on a line of its own, and typing is held back: `Ctrl+C` or `Esc` cancels. A ZMODEM command (the protocol's way for a sender to run something on the receiver) is refused.

*Show Received Bytes in Hex, or as Text* shows what arrives as a hex dump, sixteen bytes a line with their characters beside them, until it is chosen again. What Termi-nous shows itself, such as telnet's notices and telnet's local echo, stays as text; in Serial, local echo is shown in hex too.

```jsonc
"fileTransfers": {
  "folder": "D:\\Received",   // where received files go (Downloads if not set)
  "autoZmodem": false         // don't start receiving when the other side starts a ZMODEM send
}
```

Over telnet, the bytes are sent as telnet needs them (0xFF doubled, each CR followed by NUL), and ZMODEM escapes them anyway. The serial delays after each character and line apply to transfers too, so leave them at 0 for speed.
