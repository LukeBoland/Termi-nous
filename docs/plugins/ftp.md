# FTP

The FTP plugin lets you browse, download and upload files on FTP servers, in a window of their own. Connections are protected with TLS (FTPS) unless you set a site to plain FTP. You save each server as a *site*: its host and port, a user name, how the connection is protected, a folder to start in, and where its password is saved, if it is.

New to it? Its [help](../../plugins/ftp/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is `ftp.dll`, in the `plugins` folder, and shows as **FTP** in **Settings > Plugins**. It adds *FTP Sites...* to the command palette, *FTP sites...* to the SSH tab's menu, and an **FTP** tab to the Settings dialog. It has no tab of its own on the tab bar, and no sessions: everything happens in the *FTP* window.

## Requirements

- **Windows:** TLS is Windows' own (SChannel), so nothing else needs installing.
- **An FTP server that offers passive mode.** The plugin only connects out to the server (passive mode, `EPSV` first and then `PASV`), never the other way round.
- **For TLS:** a server that offers `AUTH TLS` (explicit FTPS) or TLS from the start (implicit FTPS, usually on port 990). It must also accept `PBSZ 0` and `PROT P`, so that the files are protected as well as the commands. A server that won't protect its data connections can only be used as plain FTP.

## Using it

1. Open the window: *FTP Sites...* in the command palette (`Ctrl+Shift+P`), *FTP sites...* in the SSH tab's menu, or *Open FTP Sites Window...* on the **FTP** page of Settings.
2. Click *New Site...*, fill in at least the host, and click *Save*. See [The site box](#the-site-box).
3. Choose the site in the list at the top, and click *Connect* (or press `Enter` in the list).
4. Termi-nous gets the password, if the site has a user name:
   - from the saved password the site names under *Password from*, if it names one;
   - otherwise it asks, in a box titled *Connect to &lt;site&gt;*.

   If the server refuses a saved password, the status line says *The password from &lt;entry&gt; was refused.* and Termi-nous asks for one instead. A site with no user name logs in as `anonymous`, without asking.
5. If the server's certificate isn't one Windows trusts, Termi-nous asks whether to trust it. See [Certificates](#certificates).
6. Once connected, the window lists the site's start folder, or the folder the login starts in when the site has none.

Opening a computer's FTP port in the [Network Map](netmap.md) opens this window too, chooses its site and connects.

### Browsing

- **Open a folder:** double-click it, or select it and press `Enter`. A link is opened the same way, as the folder it leads to.
- **Go up:** *Up*, or `Backspace` in the list.
- **Read the folder again:** *Refresh*, or `F5` in the list.
- **Go to a path:** type it in the box above the list and press `Enter`, or click *Go*.

The list shows each item's *Name*, *Size* and *Modified* time, folders first and then by name. *Size* reads *Folder* for a folder and *Link* for a link. Times come from the server: when it lists them in UTC (servers that offer `MLSD`), they are shown in your local time, or in the site's *Timezone* if it has one; otherwise they are shown as the server wrote them.

### Downloading

Select files and folders, and click *Download...* (or press `Enter` in the list, or double-click a single file). Windows' folder box asks where to put them. It starts in your *Downloads* folder, and then in the folder you chose last, until Termi-nous closes.

- **Folders** are copied with everything in them.
- **Replacing:** if any of the selected items is already in that folder, a box asks *N of them is already in &lt;folder&gt;. Replace it?* first. Files inside a folder being copied are replaced without asking.
- **Names:** a name Windows can't use is changed: characters such as `<>:"/\|?*` become `_`, a trailing dot or space becomes `_`, and a name such as `con` or `lpt1` gets a `_` in front.
- **Links** on the server aren't downloaded. Selecting only links says *Links aren't downloaded; open the folder or file they lead to instead.* Links inside a folder being copied are left out, and the result says how many.
- **Safely written:** each file is written as `<name>.part` and only takes its real name once it has all arrived. A failed or cancelled download leaves no file.

When it ends, the status line says how many files and folders were downloaded, and where to.

### Uploading

Click *Upload...* and choose one or more files in Windows' open box, or drop files and folders from Explorer onto the window. They are copied into the folder shown.

- **Replacing:** if an item with the same name is already listed in the folder shown, a box asks *N of them is already in &lt;folder&gt; on the server. Replace it?* first. Inside a folder being uploaded, a folder already on the server is used as it is, and files in it are replaced without asking.
- **Left out:** links (including junctions), anything that isn't a plain file or folder, and names with a line break. The result says how many were left out.
- **Dropping** works only while connected and while nothing else is under way. Otherwise the status line says *Connect to a site first, then drop files here to upload them.* or *Wait for what is under way to finish, then drop them again.*

When it ends, the folder is read again and the status line says how many files and folders were uploaded.

### Changing files on the server

- **New Folder...** asks for a name and makes the folder in the folder shown.
- **Rename** (or `F2` in the list) lets you edit the selected item's name in the list. Press `Enter` to rename it, or `Esc` to leave it.
- **Delete** (or `Delete` in the list) asks *Delete "&lt;name&gt;" from the server?* first, with *Cancel* as the default. Folders are deleted with everything in them. This can't be undone. A link is deleted as a link, not what it leads to.

A name can't hold a `/` or a line break. After each change the folder is read again; if the change failed, the status line shows the server's answer.

### Progress and cancelling

While something is under way, the buttons that would start something else are greyed out, and a *Cancel* button shows at the bottom right. The status line shows a transfer's progress a few times a second, such as *Downloading big.iso: 120 MB of 700 MB (17%)*.

*Cancel* stops a download or upload: a cancelled download leaves no file, and a cancelled upload is deleted from the server. The connection carries on afterwards. *Cancel* only stops transfers. Listing a folder, renaming or deleting carry on to the end.

### Staying connected

Termi-nous keeps the password in memory while connected, and only then. If the server drops an idle connection, the next thing you do connects again with it. *Disconnect*, closing the window, or connecting to another site logs out and wipes the password from memory.

### Production sites and time zones

A site can be marked as a production system. While it is the site chosen, a red banner across the top of the window reads *⚠ PRODUCTION SYSTEM — &lt;name&gt; (&lt;host&gt;)*, the window's title starts with *[PRODUCTION]*, and the site list shows it with *[PROD]* in front. A site with a *Timezone* shows the current time there in the window's title, and in the banner of a production site. See [Remote hosts and files](../remote.md) for how these marks work everywhere.

## Windows and dialogs

### The FTP window

A window of its own, titled *FTP*, with its own taskbar button. It can be resized (down to 560 × 320 pixels), minimised and maximised, and opens on the monitor Termi-nous is on. Choosing *FTP Sites...* again while it is open brings it to the front.

| Part | What it does |
|---|---|
| Site list | The saved sites, as *&lt;name&gt;  (&lt;user&gt;@&lt;host&gt;)*, with *, plain FTP* for a plain site and *[PROD]* in front of a production one. `Enter` here connects. |
| *Connect* | Connects to the site chosen. |
| *Disconnect* | Logs out. Only while connected. |
| *New Site...* | Opens the site box for a new site. |
| *Edit Site...* | Opens the site box for the site chosen. |
| *Remove Site* | Removes the site chosen, after asking *Remove the site "&lt;name&gt;"?*. If you are connected to it, it disconnects first. |
| Folder box | The folder shown. Type a path and press `Enter` to go there. |
| *Go* | Goes to the path typed in the folder box. |
| *Up* | Goes to the folder above. |
| *Refresh* | Reads the folder again. |
| The list | *Name*, *Size* and *Modified*. Select several with `Ctrl` and `Shift`. Its names can be edited in place to rename. Files and folders dropped on the window are uploaded. |
| *Download...* | Downloads the selected items. |
| *Upload...* | Uploads files chosen in Windows' open box. |
| *New Folder...* | Makes a folder. |
| *Rename* | Renames the one selected item. |
| *Delete* | Deletes the selected items, after asking. |
| *Cancel* | Shows only while something is under way, and stops a transfer. |
| *Help* | Opens the plugin's help at what to do when something goes wrong. |
| Status line | What is happening, how it ended, or why it failed. |

`Esc`, or closing the window, closes it and disconnects. The plugin keeps running, and the window opens again from the command palette.

### The site box

*New FTP Site* or *Edit FTP Site*.

| Field | What it does |
|---|---|
| *Name* | What the site is called in the list. Empty: the host's name. |
| *Host* | The server's name or address. It can't be empty or hold a space. |
| *Port* | 1 to 65535. Choosing a *Security* changes it to 990 for implicit TLS or 21 otherwise, unless you have typed another port. |
| *User name* | Empty to log in as `anonymous`. It can't hold a line break. |
| *Security* | *FTP over TLS, required (explicit)*, the default: TLS through `AUTH TLS`, with no going on without it. *FTP over TLS from the start (implicit)*: TLS from the first byte, usually on port 990. *Plain FTP: password and files unprotected*: nothing is protected. |
| *Start folder* | The folder to open after connecting. Empty for the login's own folder. |
| *Password from* | Where the password is saved: a Secret Vault entry (`vault:<name>`), a generic Windows Credential Manager entry (`cred:<name>`, as `cmdkey /generic` saves them), or a password manager's entry (`op:`, `bw:`, `dashlane:`, `keeper:` or `keepass:`). The list offers the Secret Vault and Credential Manager entries; *...* opens the chooser, which can also pick a password manager's entry. Empty: the password is asked for each time. |
| *Timezone* | The server's time zone, for its times and the clock in the title: an IANA name (such as `America/New_York` or `UTC`), a UTC offset (such as `UTC+09:30`), or empty for none. The list offers UTC and over 200 IANA names. |
| *Production system (show warning banner)* | Marks the site as production. |
| *Save* | Checks the fields and saves the site to `settings.json`. |
| *Cancel* | Closes the box without saving. |

When *Save* finds a problem, a box titled *FTP Site* says what it is:

- *Fill in the host's name or address.*
- *The port is a number from 1 to 65535.*
- *The user name can't hold a line break.*
- *The saved password must be vault:&lt;name&gt; (a Secret Vault entry), cred:&lt;name&gt; (a Windows Credential Manager entry), or a password manager's entry as Choose... gives it (op:, bw:, dashlane:, keeper: or keepass:).*
- *Enter an IANA timezone (such as America/New_York or UTC), a UTC offset (such as UTC+09:30), or leave empty for default.*

Changing a site's host or port forgets the certificate trusted for it.

### Other boxes

- **Password:** *Connect to &lt;site&gt;*, *The password of &lt;user&gt; on &lt;host&gt;:*. What you type is shown as dots.
- **New folder:** *New Folder*, *The new folder's name:*.
- **Certificate not trusted:** *FTP: Certificate Not Trusted*. See [Certificates](#certificates).
- **Replacing:** *FTP: Download* and *FTP: Upload*.
- **Deleting:** *FTP: Delete*.
- **Errors:** the boxes that say what is wrong have a *Help* button (`F1` too), which opens the plugin's help at the section about it.
- **Choosing files and folders:** Windows' own open box (*Upload*) and folder box (*Download to*).

## Commands and shortcuts

| Command | Where | Action name | Default shortcut |
|---|---|---|---|
| *FTP Sites...* | Command palette | `ftp.open` | None |
| *FTP sites...* | The SSH tab's menu | | |
| *Open FTP Sites Window...* | **Settings > FTP** | | |

You can give `ftp.open` a shortcut in `keybindings` in `settings.json`. You can also do it under **Settings > Shortcuts**.

Keys in the FTP window:

| Key | Where | Action |
|---|---|---|
| `Enter` | Site list | Connect |
| `Enter` | Folder box | Go to the path typed |
| `Enter` | File list | Open the selected folder or link, or download the selected files |
| `Backspace` | File list | Go up |
| `F5` | File list | Read the folder again |
| `F2` | File list | Rename the selected item |
| `Delete` | File list | Delete the selected items, after asking |
| `Esc` | Window | Close the window and disconnect |

The buttons' underlined letters work with `Alt` as well.

## Settings

### settings.json

Sites are kept in `%APPDATA%\Termi-nous\settings.json`, in the [host lookup list](#the-host-lookup-list), `hostLookup`. You can also write them by hand as a list under `ftpSites`, as here. Passwords are never kept there.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `name` | string | the host | What the site is called |
| `host` | string | (required) | The server's name or address. A site without one, or with a space, tab or line break in it, is left out |
| `port` | number | `21`, or `990` for `implicit` | 1 to 65535. Written only when it isn't the default for the site's security. A site with another number is left out |
| `user` | string | empty (anonymous) | The user name. A site whose user name holds a line break is left out |
| `security` | string | `"tls"` | `"tls"`: TLS through `AUTH TLS`, required. `"implicit"`: TLS from the start. `"none"`: plain FTP. Anything else is read as `"tls"` |
| `folder` | string | empty | The folder to start in. Empty: the login's own. Dropped if it holds a line break |
| `certificate` | string | empty | The SHA-256 fingerprint of a certificate you chose to trust for the site, as `AB:CD:...` in upper case. Written by the certificate box |
| `passwordFrom` | string | empty | `vault:<name>`, `cred:<name>`, or a password manager's entry (`op:`, `bw:`, `dashlane:`, `keeper:`, `keepass:`). Empty: asked for each time. Dropped if it can't name an entry |
| `production` | boolean | `false` | Shows the production banner |
| `timezone` | string | empty | The server's time zone (IANA name, Windows time zone name, `local`, or a UTC offset such as `UTC+9`). Dropped if it isn't one |

Termi-nous always writes `name`, `host` and `security`, and the rest only when they aren't empty or the default. A site that is left out when the list is read isn't shown, but stays in `settings.json` as it was when the plugin saves the list (after *Save*, *Remove Site* or trusting a certificate), so it can be fixed by hand.

```json
"ftpSites": [
    {
        "name": "Firmware",
        "host": "files.example.com",
        "user": "builds",
        "security": "tls",
        "folder": "/pub/firmware",
        "passwordFrom": "vault:ftp-builds",
        "timezone": "Europe/London"
    },
    {
        "name": "Old NAS",
        "host": "192.168.1.20",
        "port": 990,
        "security": "implicit",
        "certificate": "AB:CD:EF:01:23:45:67:89:AB:CD:EF:01:23:45:67:89:AB:CD:EF:01:23:45:67:89:AB:CD:EF:01:23:45:67:89",
        "production": true
    }
]
```

After editing the file by hand, use *Reload settings.json* in the command palette. The FTP window reads the sites again unless something is under way; then it reads them once that has ended.

FTP sites can be shared with others in a [connection book](../remote.md); `passwordFrom` and `certificate` go with them, but no password does.

### The host lookup list

Each computer is saved once, in `hostLookup`, with its FTP sites and what the other plugins have for it. The FTP part is under `ftp`: one site, or a list of them, with the fields above except the address.

```json
"hostLookup": [
    {
        "name": "Firmware",
        "host": "files.example.com",
        "timezone": "Europe/London",
        "plugins": {
            "ftp": { "user": "builds", "security": "tls", "folder": "/pub/firmware", "passwordFrom": "vault:ftp-builds" }
        }
    }
]
```

- **Shared:** the address, *Production* mark and timezone are the computer's, so changing them here changes them for every plugin that has it. A site can have a `name`, `production` or `timezone` of its own under `ftp`.
- **Yours alone:** the port, user name, security, folder, certificate and saved password belong to the FTP site.
- **Removing** a site here leaves the computer in the other plugins that use it.
- ***All Hosts...*** in the command palette shows every computer in one window, and can hide one from this plugin. Its site is kept, but isn't listed here.
- **Sites under `ftpSites`,** from version 0.1.23 or earlier or written by hand, are still read. They are moved to `hostLookup` when Termi-nous starts (after a copy of the settings is kept next to `settings.json`), or the next time hosts are saved. One without an address can't be moved and stays there.

The whole format is in the [Network Scanner's help](../../plugins/scanner/HELP.MD#the-host-lookup-list).

### The FTP page in Settings

**Settings > FTP**: *Saved FTP and FTPS sites with per-site TLS policy, Production warnings, and remote timezone timestamp conversion.*

| Row | Shows |
|---|---|
| *Saved FTP sites* | How many sites there are |
| *Connection* | *Connected to &lt;site&gt;*, or *Not connected* |
| *Site: &lt;name&gt;* | One row a site: `ftps://<host>:<port>` (or `ftp://` for plain FTP), with *[PROD]* and its time zone if it has them |

| Button | Does |
|---|---|
| *Open FTP Sites Window...* | Opens the FTP window |

## Files and programs

- **Reads and writes** its sites in `hostLookup` (and `ftpSites`) in `%APPDATA%\Termi-nous\settings.json`.
- **Writes** downloaded files into the folder you choose, each first as `<name>.part`, and makes the folders being downloaded.
- **Reads** the files and folders you upload.
- **Reads** saved passwords through Termi-nous: the Secret Vault, Windows Credential Manager, or a password manager through the Password Managers plugin. The password manager may ask for its master password first.
- **Runs** no programs. It talks to the server itself, over Windows' networking (Winsock) and TLS (SChannel).
- **Keeps** nothing else: no log, cache or history. The download folder chosen last is remembered only until Termi-nous closes.

## Security

- **TLS by default.** A new site requires TLS. With *FTP over TLS, required*, if the server answers `AUTH TLS` with anything but yes, the connection stops with *The server doesn't offer TLS (...)*: it never falls back to plain FTP by itself.
- **The files are protected too.** With TLS, every data connection (listings, downloads and uploads) is protected as well (`PROT P`), and its certificate must be the very one the server showed on the control connection, or the transfer stops with *The data connection's certificate isn't the server's*.
- **Strong cryptography only:** Windows' TLS is asked to use strong cryptography only, so weak ciphers aren't offered to the server.
- **Certificates** are checked on every connection. See [Certificates](#certificates) below.
- **Plain FTP** sends the user name, password and files across the network as they are. After connecting, the status line says *Connected, over plain FTP: not protected.* Choose it only for a server that offers nothing else, on a network you trust.
- **Passwords** aren't written to `settings.json` or anywhere else. One that is asked for or read from a saved entry is kept in memory only while connected, and is overwritten when you disconnect, close the window or unload the plugin.
- **Passive mode addresses.** The address a server gives in its `PASV` reply is ignored: data connections always go to the address the control connection reached. A server can't send your files to another computer that way, and one behind NAT that gives a private address still works.
- **Commands can't be smuggled in.** A name or path with a line break is never sent to the server, so it can't start another command. Renaming and *New Folder* also refuse a `/`.
- **Downloads stay in the folder chosen.** Names from the server are made into Windows names: `/`, `\` and `:` become `_`, and `.` and `..` from a listing are ignored, so a server can't write outside the folder you chose. Links on the server aren't followed.
- **Uploads don't follow links.** Links and junctions inside a folder being uploaded are left out, so nothing outside it is sent.
- **Limits on what a server sends:** a reply longer than 64 KB, or a listing larger than 64 MB, stops with an error rather than filling memory.
- **Timeouts:** each wait on the server, to send or to receive, gives up after 30 seconds.

### Certificates

A certificate Windows trusts for the host's name is accepted. For any other, such as a device's self-signed one, Termi-nous shows why it isn't trusted (*it isn't from an authority Windows trusts*, *it is for another name*, *it has expired, or isn't valid yet*, *it has been revoked*) and its SHA-256 fingerprint, and asks *Trust this certificate for &lt;site&gt; from now on?*, with *No* as the default. Say yes only if the server's owner can tell you the fingerprint is theirs: otherwise someone could be in the middle, reading the password.

Whether a certificate has been revoked is looked up, for up to 5 seconds. One that was revoked is asked about as above; not being able to find out, such as offline, is not.

- **Yes** saves the fingerprint with the site (`certificate`) and connects again. From then on the site accepts that certificate, as well as any certificate Windows trusts for the host.
- **No** leaves it unconnected: *Not connected: the certificate isn't trusted.*
- **A different untrusted certificate**, such as a renewed self-signed one, is asked about again. Saying yes replaces the saved fingerprint.
- **Changing the site's host or port** forgets the fingerprint.

After connecting, the status line says *Connected, over TLS.* for a certificate Windows trusts, and *Connected, over TLS (a certificate you trusted).* for one trusted by its fingerprint.

## Unloading

Untick **FTP** in **Settings > Plugins** to unload it. Unloading closes the FTP window, disconnects, stops its worker thread and wipes the password from memory. Its command, menu item and Settings page go.

While anything is under way (a transfer, a listing or a change), unloading is refused with *A transfer is under way. Cancel it or wait for it, then try again.*

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

Messages show in the window's status line unless said otherwise.

| Message | What it means, and what to do |
|---|---|
| *Add a site with New Site... to start.* | There are no sites yet. |
| *&lt;host&gt; couldn't be found* | The name doesn't resolve. Check the host, or use its address. |
| *Couldn't connect to &lt;host&gt; on port &lt;port&gt;: ...* | Nothing answered, or the connection was refused. Check the port and *Security* (implicit TLS is usually 990), and any firewall between you. |
| *The server doesn't offer TLS (it said ...)...* | The server refused `AUTH TLS`. If it offers TLS from the start, choose implicit TLS. Choose plain FTP only if you accept that everything is sent unprotected. |
| *The server's certificate isn't trusted: ...* and the *FTP: Certificate Not Trusted* box | See [Certificates](#certificates). Saying no leaves *Not connected: the certificate isn't trusted.* |
| *... the server sent no certificate*, *... its chain couldn't be checked* | Windows couldn't read or check the certificate. The site can't be trusted by fingerprint in that case. |
| *TLS isn't available*, *TLS couldn't start: ...*, *The TLS handshake failed: ...*, *The server closed the connection during the TLS handshake* | Windows and the server couldn't agree on TLS, often because the server offers only old protocols or weak ciphers. |
| *The server refused the user name or password (...)* | Check the user name and password. |
| *The password from &lt;entry&gt; was refused.* | The saved password is wrong. Type the right one in the box that follows, and update the saved entry. |
| *The FTP window is busy. Wait for it, or cancel what it is doing, then try again.* | Shown when a port is opened in FTP from the Network Map while something is under way. |
| *The FTP window doesn't have that site.* | The site asked for from the Network Map isn't in the list, such as one that was removed or can't be read. |
| A reason the saved password couldn't be read | The *Password from* entry is missing, or the password manager is locked or not set up. The box then asks for the password. |
| *The server said: &lt;code&gt; &lt;text&gt;* | The server refused what was asked, such as a folder that isn't there, or no permission. Its own words follow. |
| *The server won't open a data connection: ...* | The server refused both `EPSV` and `PASV`. Only passive mode is supported. |
| *The data connection's certificate isn't the server's* | The data connection reached something other than the server. Check for a proxy or gateway in between. |
| *On the data connection: ...*, followed by a TLS error | TLS on a data connection failed. Some servers require the TLS session to be reused on the data connection; see [Limitations](#limitations). |
| *The server closed the connection: ...*, *The connection to the server was lost* | The connection ended. The next thing you do connects again. |
| *The listing was cut off*, *The download was cut off*, *The upload was cut off* | The data connection ended early. Try again. |
| *The listing is too long*, *The server's reply was too long* | Over 64 MB of listing, or 64 KB in one reply. |
| *Couldn't write &lt;file&gt; (is the disk full?)*, *Couldn't replace &lt;file&gt;*, *Couldn't make &lt;folder&gt;* | The local file or folder couldn't be written. Check the space, and that the file isn't open in another program. |
| *Couldn't read &lt;file&gt;* | A file or folder to upload couldn't be read. |
| *That folder's name can't be sent*, *That name can't be sent*, *A name can't hold a / or a line break.*, *A folder's name can't hold a / or a line break.* | The name holds a line break (or a `/`, for a new name). |
| *Links aren't downloaded; open the folder or file they lead to instead.* | Only links were selected. |
| *Stopping...*, *Cancelled*, *Stopped* | A transfer was cancelled, or the connection was closed while it ran. |
| *The sites couldn't be saved: ...* | `settings.json` couldn't be written. |
| *A transfer is under way. Cancel it or wait for it, then try again.* | Shown by **Settings > Plugins** when unloading while something runs. |
| *Its window couldn't be made.* | Shown when the plugin can't load. |

## Limitations

- **Passive mode only**, and **binary transfers only** (`TYPE I`): text files are copied byte for byte, without changing their line ends.
- **Names with a slash** in a listing are left out, as they could lead out of the folder. Folders nested more than 200 deep, or holding over a million items, are refused.
- **One thing at a time:** the window does one transfer or change at a time, over one connection.
- **No resuming:** a transfer that stops starts again from the beginning.
- **Links** on the server are listed, but not downloaded or followed when copying folders.
- **Replacing** is asked about only for the items you chose, by their exact names, not for files inside folders being copied.
- **Times:** only servers that offer `MLSD` give times in UTC. With `LIST`, times are shown as the server wrote them, and a site's *Timezone* doesn't change them.
- **Cancel** stops transfers, not listings, renames or deletes.
- **Not yet tested** ([remaining_tests.MD](../../remaining_tests.MD)):
  - implicit TLS (port 990): the test server, pyftpdlib, has no implicit mode;
  - other servers: IIS (its `LIST` format, no `MLSD`), vsftpd and FileZilla Server, which may require the TLS session to be reused on the data connection, and a server behind NAT giving a private address in `PASV`;
  - the *...* chooser beside *Password from* in the site box (the box itself, choosing a saved entry, is tested live);
  - a password manager's entry as a site's saved password.
- The live tests don't cover uploading by dropping files onto the window (only a drop that fails), the window's *Cancel* button, the production banner or the *Timezone* (the client's cancelling is tested on its own).

## For developers

### Source files

| File | Job |
|---|---|
| [FtpPlugin.cpp](../../plugins/ftp/FtpPlugin.cpp) | The plugin: its table (`TnGetPlugin`), the command and SSH menu item, the FTP window and its layout, the site box, the password and name boxes, downloads, uploads and changes, the Settings page (`GetSettingsTab`, `RunSettingsAction`), and unloading. One worker thread runs a job at a time on the connection, and hands results back to the window's thread through a `plugin::Mailbox`. |
| [FtpClient.h](../../plugins/ftp/FtpClient.h), [FtpClient.cpp](../../plugins/ftp/FtpClient.cpp) | The FTP client over Winsock, with TLS through SChannel (`Client::Channel`): connecting and logging in, the certificate check and fingerprint, `EPSV`/`PASV` data connections, listing (`MLSD`, or `LIST -a` then `LIST`), downloads to `.part` files, uploads, whole folders, `ABOR` on cancelling, and `Abort` from another thread. Synchronous, for the worker thread. |
| [FtpCore.h](../../plugins/ftp/FtpCore.h), [FtpCore.cpp](../../plugins/ftp/FtpCore.cpp) | What doesn't need Windows: the reply reader, `PASV`/`EPSV`/`PWD`/`FEAT` replies, `MLSD` and `LIST` lines (Unix `ls -l` and IIS), `SafeArgument`, `Join` and `Parent`, the `Site` structure and its JSON, and fingerprints. Built as the `tn_ftp` library in CMake for the tests. |
| [ftp.vcxproj](../../plugins/ftp/ftp.vcxproj) | The Visual Studio project. CMake builds it as `plugin_ftp`. |

It uses the plugin API through [../PluginKit.h](../../plugins/PluginKit.h): `ReadSavedPassword` and `ChooseSavedPassword` (plugin API 7) for saved passwords, `GetSettingsTab`/`RunSettingsAction` (plugin API 9) for its Settings page, and `GetHosts`/`SaveHosts` (plugin API 13) for its sites.

Other plugins can ask it to open a site: [`InvokePluginAction`](../plugin-api.md#other-plugins-and-passwords) with the action `connect` and the site's name as the payload. It shows the window, chooses the site and connects. It is refused, with why, while the window is busy or if there is no such site. The Network Map uses it.

### Tests

- **Unit tests:** `TestFtpParsing` in [../../tests/core_tests.cpp](../../tests/core_tests.cpp): replies of one line and several, `PASV` and `EPSV`, `PWD`, `FEAT`, `MLSD` and `LIST` listings (Unix with and without a group, a year or a time, links; IIS), times, names that can be sent, paths, sites as saved (defaults, bad sites left out, `passwordFrom` kept or dropped), and fingerprints.
- **Against a real server:** [../../tests/ftp_client_test.cpp](../../tests/ftp_client_test.cpp) (the `ftp_client_test` executable), run by [../../tests/ftp_client_test.py](../../tests/ftp_client_test.py) against pyftpdlib ([../../tests/ftp_test_server.py](../../tests/ftp_test_server.py)), once with TLS required and once plain: an untrusted certificate, then trusted by its fingerprint, and another refused; a server that refuses TLS and hangs up; a wrong password; listing; large files up and down byte for byte; folders; renaming and deleting; cancelling a download and an upload part of the way; stopping from another thread and connecting again; anonymous. It needs `pyftpdlib`, `pyopenssl` and `cryptography` in `out\pydeps`.
- **Live, in the running program:** [../../tests/live_ftp_test.py](../../tests/live_ftp_test.py): a site from the settings, *Connect* asking for the password, the certificate trusted, browsing, *New Folder*, *Rename*, *Delete*, *Download* (and asking before replacing) and *Upload* through Windows' boxes, and *Disconnect*. [../../tests/live_saved_passwords_test.py](../../tests/live_saved_passwords_test.py) connects with a site's `cred:` entry, and with a wrong one that is refused and then asked for. [../../tests/live_ftp_unread_site_test.py](../../tests/live_ftp_unread_site_test.py) checks that a site the window can't read stays in `settings.json`, and [../../tests/live_editors_test.py](../../tests/live_editors_test.py) the site editor's *Password from*.
- **Live, when things go wrong:** `python tests\live_errors_test.py ftp` ([../../tests/live_errors_test.py](../../tests/live_errors_test.py)) tries a server and a folder that aren't there, a folder that can't be made, a file dropped on a folder that has gone and a download of a file that has gone, and looks for each in the error log. `python tests\live_lifetimes_test.py ftp` ([../../tests/live_lifetimes_test.py](../../tests/live_lifetimes_test.py)) takes the connected site out of `settings.json` and then reads its folder again; run it on the AddressSanitizer build, by setting `TN_LIVE_EXE` to that `Termi-nous.exe`. Both need pyftpdlib (see [../../tests/ftp_test_server.py](../../tests/ftp_test_server.py)).
- **Live, with other plugins:** [../../tests/live_scanner_test.py](../../tests/live_scanner_test.py) checks that a computer in the host lookup list is offered next to FTP's own site, and [../../tests/live_netmap_test.py](../../tests/live_netmap_test.py) opens a port in the FTP window. [../../tests/live_help_test.py](../../tests/live_help_test.py) presses the window's *Help* button.
- **Fuzzing:** the `ftp-replies` and `ftp-listing` targets in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h), run by `robustness_tests` and by libFuzzer ([../../tests/fuzz_main.cpp](../../tests/fuzz_main.cpp)).
- **Plugin contract:** [../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp) loads `ftp.dll` against a stand-in host, calls every function with null pointers and tiny buffers, and checks that loading and unloading leaves nothing behind.

## License

Copyright © 2026 Luke Boland. The FTP plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/ftp/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [SSH](ssh.md): files over SFTP, which is encrypted
- [TFTP Server](tftp.md): serving files to network devices
- [Network Scanner](scanner.md): finds computers on the network and adds them here
- [Password Managers](vault.md): signs in with a password from your password manager
- [Network Map](netmap.md): opens a computer's FTP port here
- [Remote hosts and files](../remote.md): what the *Production* mark and a timezone do, all your hosts in one window, and sharing them with a team
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
