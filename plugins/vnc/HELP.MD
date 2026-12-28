# VNC: help

How to use each part of the VNC plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/vnc.md) has the full details.

**A VNC session isn't encrypted.** Outside a network you trust, go through an SSH tunnel to the VNC port and connect to `localhost`.

## What it's good for

- The desktop of a Linux computer, virtual machine or kiosk, in a pane beside your shells.
- Watching a screen without being able to change anything (*View only*).
- Helping with a computer that is already showing something: VNC shows the same screen the person there sees.

For Windows computers, Remote Desktop is usually faster and is encrypted.

## How to use each function

| To do this | Do this |
|---|---|
| Save a host | *VNC Hosts...* in the command palette, *Add...* (or *Add a host...* in the tab's menu), fill in *Computer*, *OK*, then *OK* in the list. |
| Connect to a saved host | Open the *VNC* tab's menu and choose it. |
| Connect once, without saving | *VNC Connection > Another computer...* in the tab's menu. |
| Change or remove a host | *VNC Hosts...*, choose it, *Edit...* or *Remove*. *Cancel* undoes everything done in the window. |
| Send Ctrl+Alt+Del | *VNC: Send Ctrl+Alt+Del* in the command palette. View-only hosts don't get it. |
| Make the session a window of its own | *Pop Out or Put Back the Window in This Pane*. Choose it again to put it back. |
| Copy text across | Copy on one side, paste on the other. Text only, in Western European characters. |

## Settings: correct and incorrect values

### An address typed in *Another computer...*

| Correct | Incorrect | Why |
|---|---|---|
| `lab`, `10.0.0.30` | `vnc://lab` | Just the computer. The port is 5900. |
| `lab:1` | `lab:100` | One colon is a display, 0 to 99: `:1` is port 5901. |
| `lab::5905` | `lab::99999` | Two colons are a port. |
| `[fd00::20]:1` | `fd00::20` | IPv6 goes in brackets. Without them, this is computer `fd00`, port 20. |

### Each host (*VNC Hosts...*, or `vncHosts` in `settings.json`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* / `name` | `Lab Linux` | a name already used; over 100 characters | Left empty, the computer is used. |
| *Computer* / `host` | `kiosk.example.com`, `[fd00::20]` | `kiosk:1`, `http://kiosk`, `my kiosk` | No port, display, scheme or spaces. |
| *Port* / `port` | `5900`, `5901` | `1` for display 1, `70000` | The port, not the display number: display 1 is 5901. |
| *View only* / `viewOnly` | `true`, `false` | `"yes"` | Sends no keys, mouse or clipboard. |
| *Password from* / `passwordFrom` | `vault:lab`, `cred:lab-vnc`, `keepass:C:\Me.kdbx\|Lab/VNC` | `hunter2`, `lab-vnc` | Where the password is saved, never the password itself. Pick it with *...* to avoid mistakes. |
| *Timezone* / `timezone` | `America/New_York`, `UTC-05:30`, empty | `Nowhere/Atall` | An IANA name Windows knows, a Windows timezone name, or a UTC offset. The editor refuses others. One written by hand in `settings.json` may load, but shows no right time. |
| *Production system* / `production` | `true`, `false` | `1` | Shows a red warning. |

```json
"vncHosts": [
  { "name": "Lab Linux", "host": "10.0.0.30", "port": 5901, "passwordFrom": "cred:lab-vnc" },
  { "name": "Kiosk", "host": "kiosk.example.com", "viewOnly": true }
]
```

**Shared with the other plugins:** each computer is saved once, in the host lookup list, with its hosts here and what the other plugins have for it. Its address, *Production* mark and timezone are the same for all of them. *All Hosts...* in the command palette shows every computer in one window, and can hide one from this plugin. The *Network Scanner*'s help says [how they are kept](../scanner/HELP.MD#the-host-lookup-list).

## If something goes wrong

| What you see | What to do |
|---|---|
| It can't connect | Check the port (5900 plus the display number) and that the server is running and not listening on `localhost` only. |
| The server wants a sign-in Termi-nous doesn't know | Set the server to use a VNC password. For TigerVNC: `-SecurityTypes VncAuth`. |
| The password is refused | VNC uses only its first 8 characters. Some servers refuse everyone for a while after several wrong tries. |
| *VNC host X was skipped: ...* | That entry in `settings.json` breaks a rule above. The message says which. |
| *The active pane isn't a VNC session.* | Click the VNC pane first. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
