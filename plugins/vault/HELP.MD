# Password Managers: help

How to use each part of the Password Managers plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/vault.md) has the full details.

## What it's good for

- Typing a password from your password manager at a `sudo`, `ssh` or `runas` prompt, without the clipboard.
- Letting saved SSH, RDP, VNC, RCON and FTP hosts use an entry, so no password is kept in Termi-nous.
- Saving a new server's password while you are setting it up.

## Before you start

Windows Credential Manager needs nothing. Each of the others needs its command-line tool:

| Password manager | Install | Then |
|---|---|---|
| 1Password | `op` | Turn on *Integrate with 1Password CLI* in the 1Password app. |
| Bitwarden | `bw` | Run `bw login` once. |
| KeePassXC | KeePassXC itself (`keepassxc-cli` comes with it) | *Add a KeePass Database to the Password Managers...* in the command palette. |
| Dashlane | `dcli` | Run `dcli sync` once. |
| Keeper | Keeper Commander | Run `keeper shell`, then `this-device persistent_login on`. |

## How to use each function

| To do this | Do this |
|---|---|
| Type a password | At the prompt, press `Ctrl+Shift+U`, find the entry, *Type password*. *Password and Enter* presses `Enter` too. |
| Type the user name | The same window, *Type user name*. |
| Unlock Bitwarden or a KeePass database | *Unlock...* in the window, once for each one locked. |
| Lock them again | *Lock the Password Managers Again* in the command palette. |
| Save a new password | *Credentials and Secret Vault...* in the command palette, *Add...*, choose where, fill it in, *Save*. Dashlane can't be saved to. |
| Edit or delete one | In the same window for those in Windows Credential Manager. Entries of a password manager are changed in the password manager. |
| Use an entry for a saved host | In the host's editor, *...* beside *Password from*, then *Look in password managers*. |

Check that the prompt really is a password prompt before typing: at a shell prompt, the password would show on the screen.

## Settings: correct and incorrect values

### `passwordManagers` in `settings.json`

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `keepassDatabases` | `["C:\\Users\\me\\Passwords.kdbx"]` | `"C:\\Users\\me\\Passwords.kdbx"` | A list, even for one database. Write each `\` twice. |
| `database` | `"D:\\Work\\Team.kdbx"` | left out | For a database that needs more than a path. |
| `keyFile` | `"D:\\Work\\Team.keyx"` | the `.kdbx` file | The key file made with the database. |
| `yubikey` | `"1"`, `"2"`, `"2:12345678"` | `"3"`, `2` without quotes, `"slot 2"` | The slot, then the key's serial number if you have several. Anything else is ignored. |
| `noPassword` | `true` for a database opened by a key file or YubiKey alone | `true` for one with a password | It would never open. |
| `keeperConfig` | `"C:\\Users\\me\\.keeper\\config.json"` | the folder | The file. Leave it out to use Keeper's own. |

There is no setting for a master password: Termi-nous asks for it and keeps it only in memory.

### *Password from* in a saved host (`passwordFrom`)

| Correct | Incorrect | Why |
|---|---|---|
| `vault:web` | `web` | It starts with where to look: here, Termi-nous's Secret Vault. |
| `cred:lab-vnc` | `LegacyGeneric:target=lab-vnc` | A generic Credential Manager entry, by its name. |
| `op:<id>`, `bw:<id>`, `dashlane:<id>`, `keeper:<uid>` | `op:Router` | The entry's id, not its title. Choose it with *...* and the id is filled in. |
| `keepass:C:\Me.kdbx\|Work/Router` | `keepass:Work/Router` | The database, a `\|`, then the entry's path. |

```json
"passwordManagers": {
  "keepassDatabases": [
    "C:\\Users\\me\\Passwords.kdbx",
    { "database": "D:\\Work\\Team.kdbx", "keyFile": "D:\\Work\\Team.keyx" }
  ]
}
```

## If something goes wrong

| What you see | What to do |
|---|---|
| A password manager isn't there | Its tool isn't on the `PATH` Termi-nous started with. Restart Termi-nous after installing it. |
| It didn't answer | Run its tool in a terminal, such as `op item list`, and see what it says. Often it needs signing in again. |
| *... didn't open. Is the password right?* | Try again. If the database has a key file, name it in `keyFile`. |
| *Typing goes to all the panes of this tab. ...* | Press `Ctrl+Shift+B` first, so the password goes to one pane only. |
| An entry is missing | Only logins are listed, not notes, cards or Windows domain credentials. |

*Open Error Log* in the command palette shows which tool failed and its exit code, with the time. What the password managers print is never written there.
