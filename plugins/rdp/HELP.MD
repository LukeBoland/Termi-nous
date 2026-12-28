# Remote Desktop: help

How to use each part of the Remote Desktop plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/rdp.md) has the full details.

## What it's good for

- Windows servers and PCs you look after, in panes beside your shells.
- A Linux desktop served by xrdp.
- A server whose ordinary sessions are all taken (*Administrative session*).

The computer you connect to must accept Remote Desktop. Windows Home can connect to others, but can't be connected to.

## How to use each function

| To do this | Do this |
|---|---|
| Save a host | *Remote Desktop Hosts...* in the command palette, *Add...* (or *Add a host...* in the tab's menu), fill in *Computer*, *OK*, then *OK* in the list. |
| Connect to a saved host | Open the *RDP* tab's menu and choose it. |
| Connect once, without saving | *Remote Desktop Connection > Another computer...* in the tab's menu. |
| Connect to a computer you used in Windows' own Remote Desktop | *Remote Desktop Connection > Connect to ...* in the tab's menu. |
| Change or remove a host | *Remote Desktop Hosts...*, choose it, *Edit...* or *Remove*. *Cancel* undoes everything done in the window. |
| Make the session a window of its own | *Pop Out or Put Back the Window in This Pane*. Choose it again to put it back. |
| Let others connect to this PC | *Remote Desktop on this PC...* opens Windows' settings for it. |

## Settings: correct and incorrect values

### An address typed in *Another computer...*

| Correct | Incorrect | Why |
|---|---|---|
| `build01`, `10.0.0.20` | `rdp://build01`, `\\build01` | Just the computer. The port is 3389. |
| `10.0.0.20:3390` | `10.0.0.20:99999` | A port is 1 to 65535. |
| `[fd00::20]:3390` | `fd00::20` | IPv6 goes in brackets. |

### Each host (*Remote Desktop Hosts...*, or `rdpHosts` in `settings.json`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* / `name` | `Build server` | a name already used; over 100 characters | Left empty, the computer is used. |
| *Computer* / `host` | `build01.example.com`, `[fd00::20]` | `build01:3390`, `my server` | No port here, and no spaces. |
| *Port* / `port` | `3389`, `3390` | `0`, `70000` | 1 to 65535. |
| *User name* / `user` | `EXAMPLE\builder`, `me@example.com` | `"builder"` with the quotes | No quotes. In `settings.json`, write the backslash twice: `EXAMPLE\\builder`. |
| *Password from* / `passwordFrom` | `vault:lab-admin`, `cred:build` | `hunter2`, `lab-admin` | Where the password is saved, never the password itself. Pick it with *...* to avoid mistakes. |
| *Administrative session* / `admin` | `true` for a server you manage | `true` for a user who isn't an administrator there | The server refuses other users. |
| *Sign in through Windows first (NLA)* / `nla` | `true` for Windows, `false` for xrdp | `false` for a Windows server that requires it | xrdp shows a sign-in screen of its own; Windows servers usually insist on NLA. |
| *Timezone* / `timezone` | `America/New_York`, `UTC+9`, empty | `Nowhere/Atall` | An IANA name Windows knows, a Windows timezone name, or a UTC offset. The editor refuses others. One written by hand in `settings.json` may load, but shows no right time. |
| *Production system* / `production` | `true`, `false` | `"yes"` | Shows a red warning. |

```json
"rdpHosts": [
  { "name": "Build server", "host": "build01.example.com", "user": "EXAMPLE\\builder" },
  { "name": "Linux desktop", "host": "192.0.2.30", "user": "me", "nla": false }
]
```

**Shared with the other plugins:** each computer is saved once, in the host lookup list, with its hosts here and what the other plugins have for it. Its address, *Production* mark and timezone are the same for all of them. *All Hosts...* in the command palette shows every computer in one window, and can hide one from this plugin. The *Network Scanner*'s help says [how they are kept](../scanner/HELP.MD#the-host-lookup-list).

## If something goes wrong

| What you see | What to do |
|---|---|
| It can't reach the computer | Check that it is on, that Remote Desktop is turned on there, and that its firewall lets port 3389 in. |
| The sign-in is refused at once on a Linux computer | Untick *Sign in through Windows first (NLA)*. |
| A certificate warning | Windows can't check who the computer is, which is usual with a computer on your own network. Go on only if you are sure of the address. |
| The desktop keeps its size | That computer can't change size during a session. |
| *Remote Desktop host X was skipped: ...* | That entry in `settings.json` breaks a rule above. The message says which. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
