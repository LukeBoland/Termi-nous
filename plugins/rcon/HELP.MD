# RCON: help

How to use each part of the RCON plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/rcon.md) has the full details.

**RCON isn't encrypted.** The password and commands can be read on the way, so reach servers on the internet through a VPN or an SSH tunnel.

## What it's good for

- Running a Minecraft, Palworld, Source, CS2, Ark or Factorio server without signing in to its computer.
- Quick jobs: `list`, `say Restarting in 5 minutes`, `save-all`, `kick`, `changelevel`.
- Keeping several servers a click apart, with a warning on the live ones.

## How to use each function

| To do this | Do this |
|---|---|
| Get the server ready | Turn RCON on in the game's own settings. For Minecraft, in `server.properties`: `enable-rcon=true`, `rcon.port` and `rcon.password`. Then restart the server. |
| Save a server | *RCON Servers...* in the command palette, *Add...* (or *Add an RCON server...* in the tab's menu), choose the *Game*, fill in *Host*, *OK*, then *OK* in the list. |
| Connect to a saved server | Open the *RCON* tab's menu and choose it. |
| Connect once, without saving | *RCON Connection > Another game server...* in the tab's menu. |
| Run a command | Type it and press `Enter`. Minecraft's commands go without the `/`. |
| Use an earlier command | `Up` and `Down`. |
| Change or remove a server | *RCON Servers...*, choose it, *Edit...* or *Remove*. *Remove* doesn't ask first; *Cancel* undoes it. |

## Settings: correct and incorrect values

### Each server (*RCON Servers...*, or `rconServers` in `settings.json`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* / `name` | `Survival SMP` | a name already used; over 100 characters | Left empty, the host is used. |
| *Game* / `game` | `"minecraft"`, `"source"`, `"factorio"`, `"other"` | | It only sets the usual port. Any other word is kept, with port 25575 (27015 for `cs2` and `ark`). |
| *Host* / `host` | `mc.example.com`, `[fd00::12]` | `mc.example.com:25575`, `fd00::12` | The port goes in *Port*. IPv6 goes in brackets. |
| *Port* / `port` | `25575`, `27015` | `25565` for Minecraft, `0` | The **RCON** port, 1 to 65535. Minecraft's 25565 is where players join. |
| *Password from* / `passwordFrom` | `vault:mc_rcon`, `cred:cs2-rcon`, empty | the password itself | Where the password is saved. Empty: you are asked each time. |
| *Translate game colour codes* / `colorCodes` | `true`, `false` | `"no"` | Turn it off to see the `§` codes as sent. |
| *Timezone* / `timezone` | `Australia/Sydney`, `UTC+10`, empty | `Nowhere/Atall` | An IANA name Windows knows, a Windows timezone name, or a UTC offset. The editor refuses others. One written by hand in `settings.json` may load, but shows no right time. |
| *Production server* / `production` | `true`, `false` | `"live"` | Shows a red warning. |

```json
"rconServers": [
  { "name": "Survival SMP", "host": "mc.example.com", "port": 25575, "passwordFrom": "vault:mc_rcon", "production": true },
  { "name": "CS2 practice", "host": "192.168.1.40", "port": 27015, "game": "source" }
]
```

**Shared with the other plugins:** each computer is saved once, in the host lookup list, with its servers here and what the other plugins have for it. Its address, *Production* mark and timezone are the same for all of them. *All Hosts...* in the command palette shows every computer in one window, and can hide one from this plugin. The *Network Scanner*'s help says [how they are kept](../scanner/HELP.MD#the-host-lookup-list).

## If something goes wrong

| What you see | What to do |
|---|---|
| It can't connect | Check that RCON is turned on, that the port is the RCON one, and that the server's firewall lets it in. |
| The password is refused | It is the RCON password from the game's settings, not your account's. Some games block an address after several wrong tries. |
| The server doesn't answer the sign-in | Something else is listening on that port, often the game itself. |
| The prompt shows in the middle of a long answer | The server sent the answer in parts. Nothing is missing. |
| *RCON server X was skipped: ...* | That entry in `settings.json` breaks a rule above. The message says which. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
