# FTP: help

How to use each part of the FTP plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/ftp.md) has the full details.

## What it's good for

- Web hosting that gives you an FTP account.
- Scanners, cameras, NAS boxes and other equipment that keeps its files behind FTP.
- Public download servers (`anonymous`).

If the server offers SSH, the SSH plugin's files sidebar does the same over SFTP.

## How to use each function

| To do this | Do this |
|---|---|
| Open the window | *FTP Sites...* in the command palette, or *FTP sites...* in the SSH tab's menu. |
| Save a site | *New Site...*, fill in *Host* and *User name*, choose the *Security*, *Save*. |
| Connect and disconnect | Choose the site and *Connect*. *Disconnect*, or closing the window, logs out. |
| Move around | Double-click a folder, or type a path in the folder box and press `Enter`. `Backspace` or *Up* goes up; `F5` reads the folder again. |
| Download | Select files and folders, then *Download...*, and choose where. |
| Upload | *Upload...*, or drop files and folders on the window. |
| Make, rename or delete | *New Folder...*, *Rename* (`F2`), *Delete* (`Delete`, asks first). |
| Stop a transfer | *Cancel*. The transfer starts from the beginning next time. |
| Change or remove a site | *Edit Site...* or *Remove Site*. |

## Settings: correct and incorrect values

### Each site (*New Site...*, or `ftpSites` in `settings.json`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* / `name` | `Firmware` | | Left empty, the host is used. |
| *Host* / `host` | `files.example.com`, `192.168.1.20` | `files example`, empty; `ftp://files.example.com` | Only the server's name: no `ftp://`, folder or spaces. |
| *Port* / `port` | `21`, or `990` with TLS from the start | `22`, `0` | 1 to 65535. Port 22 is SFTP, which this plugin doesn't speak. |
| *User name* / `user` | `builds`, empty for `anonymous` | `builds:password` | The password goes nowhere in the settings. |
| *Security* / `security` | `"tls"`, `"implicit"`, `"none"` | `"ssl"`, `"ftps"` (both read as `"tls"`) | Use `"none"` only on a network you trust: the password and files can be read on the way. |
| *Start folder* / `folder` | `/pub/firmware`, empty | `C:\firmware` | A folder on the server, not on this PC. |
| *Password from* / `passwordFrom` | `vault:ftp-builds`, `cred:ftp`, empty | the password itself | Where the password is saved. Empty: you are asked each time. |
| *Timezone* / `timezone` | `Europe/London`, `UTC+09:30`, empty | `Nowhere/Atall` | An IANA name Windows knows, a Windows timezone name, or a UTC offset. The editor refuses others. One written by hand in `settings.json` may load, but shows no right time. |
| *Production system* / `production` | `true`, `false` | `"yes"` | Shows a red warning. |
| `certificate` | written by the certificate box | typed by hand | It is the fingerprint of the certificate you chose to trust. Remove it to be asked again. |

```json
"ftpSites": [
  { "name": "Firmware", "host": "files.example.com", "user": "builds", "security": "tls", "folder": "/pub/firmware",
    "passwordFrom": "vault:ftp-builds" }
]
```

**Shared with the other plugins:** each computer is saved once, in the host lookup list, with its sites here and what the other plugins have for it. Its address, *Production* mark and timezone are the same for all of them. *All Hosts...* in the command palette shows every computer in one window, and can hide one from this plugin. The *Network Scanner*'s help says [how they are kept](../scanner/HELP.MD#the-host-lookup-list).

## If something goes wrong

| What you see | What to do |
|---|---|
| The server doesn't offer TLS | Ask its owner. Only if you accept that the password can be read, change *Security* to *Plain FTP*. |
| *FTP: Certificate Not Trusted* | Compare the fingerprint with the server's owner before trusting it. If it changed without a reason you know, don't. |
| It connects but the folder never lists | The server's passive ports are blocked by a firewall on its side. |
| A saved site isn't in the list | Its entry in `settings.json` breaks a rule above. It stays in the file so you can correct it. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
