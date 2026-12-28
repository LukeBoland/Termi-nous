# SSH: help

How to use each part of the SSH plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/ssh.md) has the full details.

## What it's good for

- Servers you sign in to often, with their user names, keys and jump hosts remembered.
- Reaching a database, web page or desktop that only a server can see, through a tunnel.
- Moving files to and from a server without leaving its session.
- Trying a pull request on a test server by uploading only the files it changes.
- Making SSH keys, and clearing an old host key after a server is rebuilt.

## How to use each function

### Hosts and sessions

| To do this | Do this |
|---|---|
| Save a host | *SSH Hosts and Tunnels...* in the command palette, *Add...* beside *SSH hosts*, fill in *Host* and *User*, *OK*, then *OK* in the window. |
| Connect | Open the *SSH* tab's menu and choose the host. Hosts in `~/.ssh/config` are listed too. |
| Go through another server | Put it in *Jump via*: `me@bastion.example.com`. |
| Change or remove a host | Choose it in *SSH Hosts and Tunnels...*, then *Edit...* or *Remove*. *Cancel* undoes everything done in the window. |

### Tunnels

| To do this | Choose | Example |
|---|---|---|
| Reach something the server can see | *Local* | Listen here on port `15432`, connect to `db` port `5432`. Your database program then uses `localhost:15432`. |
| Let the server reach something here | *Remote* | Listen on the server on port `8080`, connect to `localhost` port `3000`. |
| Send a browser's traffic through the server | *Dynamic (SOCKS)* | Listen here on port `1080`, and set the browser's SOCKS proxy to `localhost:1080`. |

Add one with *Add...* beside *SSH tunnels*. It goes through a saved host, so save the host first. Start and stop tunnels in the *SSH* tab's menu. *Stop All SSH Tunnels* in the command palette stops every one, and *Start when Termi-nous starts* starts one for you.

### Files

| To do this | Do this |
|---|---|
| Show or hide the files sidebar | `Ctrl+Shift+L` in an SSH session. |
| Upload | Drop files on the sidebar, or use its upload buttons. |
| Download, rename, delete, make a folder | Right-click in the sidebar. Only empty folders can be deleted. |

### Keys and known hosts

*SSH Keys and Known Hosts...* in the command palette:

| To do this | Do this |
|---|---|
| Make a key | *Generate...*, keep *Ed25519*, give a passphrase, *Generate*. |
| Put the key on a server | *Copy Public Key*, then add that line to `~/.ssh/authorized_keys` on the server. |
| Use a key you already have | *Import...*. |
| Delete a key | *Delete*. It can't be undone. |
| Forget a server's old host key | Choose it under *Known Hosts*, *Remove Entry*. Do this only when you know why the key changed. |

### Uploading a pull request's files

1. *SSH: Diff PR with Host & Upload Changed Files...* in the command palette.
2. Choose the *SSH Host*, the *Remote dir* and the *Local repo*.
3. Under *PR Source*, give a pull request's number or address, a branch to compare with, or a file that lists the files.
4. *Compare PR with SSH*, then look through the list.
5. *Select Changed Only*, then *Upload Selected Changed*. Files the pull request deletes are never deleted on the server.

## Settings: correct and incorrect values

### Each host (`hosts` in `settings.json`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* / `name` | `Web` | a name already used; over 100 characters | Left empty, the host is used. |
| *Host* / `host` | `web.example.com`, `fd00::12` | `deploy@web.example.com`, `ssh://web`, `web:2222` | Only the name or address. The user and port have boxes of their own. |
| *Port* / `port` | `22`, `2222` | `0`, `70000` | 1 to 65535. |
| *User* / `user` | `deploy`, `EXAMPLE\me` | `-deploy`, `my user` | No spaces, and it can't start with `-`. |
| *Key file* / `identityFile` | `C:\Users\me\.ssh\id_ed25519` | `id_ed25519.pub`, a path in quotes | The private key, not the `.pub` file. In `settings.json`, write each `\` twice. |
| *Jump via* / `jumpHost` | `me@bastion.example.com:22`, `a.lan,b.lan` | `a.lan, b.lan` | Commas without spaces. |
| *SSH options* / `options` | `ServerAliveInterval=30` | `ServerAliveInterval 30`, `ProxyCommand=...` | `Key=Value`. Options that run a program here are refused: put those in `~/.ssh/config`. |
| *Forward my SSH agent* / `forwardAgent` | `true` for a server only you administer | `true` everywhere | An administrator of that server could use your keys while you are connected. |
| *Password from* / `passwordFrom` | `vault:web`, `cred:web` | the password itself | Where the password is saved. It is used by tunnels, the sidebar and uploads; the session itself still asks. |
| *Timezone* / `timezone` | `Europe/London`, `UTC-05:30`, empty | `Nowhere/Atall` | An IANA name Windows knows, a Windows timezone name, or a UTC offset. The editor refuses others. One written by hand in `settings.json` may load, but shows no right time. |
| *Production system* / `production` | `true`, `false` | `"yes"` | Shows a red warning. |

### Each tunnel (`tunnels` in `settings.json`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* / `name` | `Database` | empty; a name already used | Required and unique. |
| *Through host* / `host` | the *Name* of a saved host | `web.example.com`, a host only in `~/.ssh/config` | It names an entry in `hosts`. |
| *Type* / `type` | `"local"`, `"remote"`, `"dynamic"` | `"L"`, `"socks"` | Only these three words. |
| *Listen here on* / `bindAddress` | empty, `*` | `*` on a network you don't trust | Empty: only this PC can use it. `*`: any computer that can reach this one. |
| its *Port* / `listenPort` | `15432` | `0`, a port in use | 1 to 65535, and free. |
| *Connect to* / `targetHost` | `db`, `localhost` | `http://db` | As the server sees it: `localhost` is the server itself. |
| its *Port* / `targetPort` | `5432` | left out | Needed except for *Dynamic*. |
| *Start when Termi-nous starts* / `autoStart` | `true`, `false` | `"yes"` | A host that needs a password asks for it then. |

### Keys folder

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `sshDirectory` | `"D:\\keys\\.ssh"`, left out | `"D:\\keys\\id_ed25519"` | A folder, not a key. It changes the keys window only, not where `ssh` looks. |

```json
"hosts": [
  { "name": "Web", "host": "web.example.com", "user": "deploy", "identityFile": "C:\\Users\\me\\.ssh\\id_ed25519",
    "options": ["ServerAliveInterval=30"], "production": true }
],
"tunnels": [
  { "name": "Database", "host": "Web", "type": "local", "listenPort": 15432, "targetHost": "db", "targetPort": 5432 }
]
```

**Shared with the other plugins:** each computer is saved once, in the host lookup list, with its hosts here and what the other plugins have for it. Its address, *Production* mark and timezone are the same for all of them. *All Hosts...* in the command palette shows every computer in one window, and can hide one from this plugin. The *Network Scanner*'s help says [how they are kept](../scanner/HELP.MD#the-host-lookup-list).

## If something goes wrong

| What you see | What to do |
|---|---|
| *Host X was skipped* or *Tunnel X was skipped* | That entry in `settings.json` breaks a rule above. The message says which. |
| *Tunnels go through a saved SSH host. Add one first.* | Save the host under *SSH hosts*, then add the tunnel. |
| A tunnel fails because the port is in use | Another program, or another tunnel, has it. Choose another *Listen* port. |
| `REMOTE HOST IDENTIFICATION HAS CHANGED` | The server was rebuilt, or something is pretending to be it. Find out which before removing the entry under *Known Hosts*. |
| `Permission denied (publickey)` | The public key isn't on the server, or the user name or key file is wrong. |
| The sidebar won't open | The server must offer SFTP. The session must be a plain SSH session. |
| `ssh.exe` can't be found | Install it with *OpenSSH Client in Optional Features...* in the *SSH* tab's menu. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
