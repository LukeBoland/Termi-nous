# Passwords and logs

- [Password managers](#password-managers)
- [Passwords for tunnels and files](#passwords-for-tunnels-and-files)
- [Secret Vault](#secret-vault)
- [Session recording and audit logging](#session-recording-and-audit-logging)
- [Help on errors](#help-on-errors)
- [Error log](#error-log)

## Password managers

*An overview. The full reference: [Password Managers](plugins/vault.md).*

Press `Ctrl+Shift+U` at a password prompt, find the entry, and choose *Type password* (or *Password and Enter*, or *Type user name*). It is typed into the session you are in, as keystrokes. The entries come from:

- **Windows Credential Manager:** its generic credentials, as other programs and `cmdkey` save them. Always there.
- **1Password,** through its CLI, `op`, with *Integrate with 1Password CLI* turned on in the app, so that the app unlocks it, with Windows Hello for example.
- **Bitwarden,** through its CLI, `bw`, logged in once with `bw login`. When the vault is locked, *Unlock...* asks for the master password and passes it to `bw unlock` in its environment. Termi-nous keeps the key it gets in memory only, until it exits or you choose *Lock the Password Managers Again*.
- **KeePass databases,** through `keepassxc-cli`, which comes with KeePassXC. Add each database with *Add a KeePass Database to the Password Managers...* in the command palette, which lists it under `passwordManagers` in `settings.json` as `"keepassDatabases": ["C:\\Users\\me\\Passwords.kdbx"]`; for one with a key file or a YubiKey, write an object instead: `{"database": "...", "keyFile": "...", "yubikey": "2"}`, where `yubikey` is the challenge-response slot (`1` or `2`, or `2:12345678` to choose a key by its serial number), and add `"noPassword": true` for a database with no master password. With a YubiKey, Termi-nous says when to touch it, if it is set to need a touch: once to list the entries and once for each password typed. A database is locked until *Unlock...* is given its master password (or, with no password, until *Unlock...* is chosen), which goes to `keepassxc-cli` on its standard input, never on a command line. Termi-nous keeps it in memory only, until it exits or you choose *Lock the Password Managers Again*. The recycle bin's entries are left out.
- **Dashlane,** through its CLI, `dcli`, logged in once in a terminal (`dcli sync`), with the master password kept by it as it offers to.
- **Keeper,** through Keeper Commander's CLI (`keeper`), with persistent login turned on (`keeper shell`, then `this-device persistent_login on`). Set `"passwordManagers": { "keeperConfig": "C:\\path\\to\\config.json" }` if your Keeper config file isn't in the default location. Supports v2 records and v3 typed records: login, general, server, database, SSH key and PAM records, and records with no type.

A saved SSH, RDP, VNC or RCON host or FTP site can also sign in with a password manager's entry (*Password from*, `keepass:...`, `bw:...` and so on; see [Remote Desktop](remote.md#remote-desktop)); for SSH, its tunnels' and files sidebar's password box offers to fill from it. You can also save new credentials directly into Windows Credential Manager (`cred:`), the built-in Secret Vault (`vault:`), or configured external password managers (1Password, Bitwarden, KeePassXC, Keeper) with **Add...** in [the window for credentials](#secret-vault).

Choosing an entry is the approval for that one use. The password is typed into that session alone: not into other panes (it refuses while typing goes to all of them), not into the command history, not onto the clipboard, and never shown or saved. Buffers that held it are wiped. A program that shows what you type, such as a serial session with local echo, shows it as it would show your typing.

## Passwords for tunnels and files

Tunnels and the files sidebar run `ssh` without a terminal to type in. When `ssh` needs to ask something, it runs Termi-nous again as its *askpass* program, which shows a small box titled after what is asking, such as *Termi-nous: Tunnel Database* or *Termi-nous: Files on Web*:

- **A password or a key's passphrase:** type it and press Enter. It goes straight to `ssh` and isn't kept or written anywhere.
- **A saved password:** for a password (not a passphrase), *Fill from vault:...* uses the one the host names under *Password from* (in *Add Host* / *Edit Host*: a Secret Vault entry, `vault:<name>`, a generic Windows Credential Manager entry, `cred:<name>`, as `cmdkey /generic` saves them, or a password manager's entry, chosen with *...*). A password manager's entry is read by the Termi-nous that started ssh, which the box asks: it answers only a box given that entry, with a token made for it, and may ask there for a master password first. *Choose saved...* opens [the window for credentials](#secret-vault) to pick one. Nothing is filled until you choose, and `settings.json` holds only the name (`"passwordFrom"`).
- **A new host key:** the box shows its fingerprint and asks whether to trust it. *Yes* adds it to `~/.ssh/known_hosts`, as `ssh` would in a terminal.
- **Cancel** refuses the login, and the tunnel stops rather than asking again.

Each new connection asks again: a tunnel that reconnects, or the sidebar for another host. A key loaded into the SSH agent avoids being asked at all.

## Secret Vault

*Credentials and Secret Vault...* in the command palette has all saved credentials in one window: which there are, where each is kept, its user name, and which hosts, profiles and settings use it. The *...* button beside *Password from*, wherever a host or sign-in asks for one, and *Choose saved...* in the password box open the same window, with *Use*.

| Kept in | What it is | Used as |
|---|---|---|
| *Secret Vault* | Termi-nous's own named secrets, encrypted in Windows Credential Manager as `Termi-nous Secret: <name>` | `vault:<name>` |
| *Credential Manager* | Windows' generic credentials, also those that other programs saved | `cred:<name>` |
| *Termi-nous* | A password remembered for a VNC address, or an AI provider's key. Not in the list when choosing. | where it was saved |
| A password manager | Its entries, after *Look in password managers*, which may ask you to unlock it | `op:...`, `bw:...` and so on |

- **Find** shows only those with that text, also in what uses them.
- **Add...** saves a new one in the Secret Vault, Credential Manager or a password manager (all but Dashlane). A name that is taken in the first two is refused, so that nothing is replaced by mistake.
- **Edit...** (`F2`, or a double-click) changes the password, user name or name. The password isn't shown; leave it empty to keep it. A new name is put into `settings.json` wherever the old one was. You can't rename what another program saved, as it looks for that name, nor rename while choosing a password for a host.
- **Delete...** (or the `Delete` key) removes it after asking, and says what uses it.
- **Copy Reference** copies what to write in `settings.json`, such as `vault:<name>`.

Entries of password managers can be chosen and added here, but are edited and deleted in the password manager itself.

`settings.json` only ever has the reference. In a profile's `"environment"`, `"vault:<name>"` as a value (such as `"environment": { "API_KEY": "vault:openai_key" }`) is replaced by the secret in the child shell's environment when the session starts, and the temporary buffers are wiped afterwards. Missing references are omitted (never passed as literal `"vault:..."`) with a yellow notice in the terminal.

## Session recording and audit logging

- **Asciicast v2 recordings:** *Toggle Session Recording (Asciicast)* in the command palette starts or stops recording the active session to a `.cast` file in `logDirectory` (recording output frames and resize events, flushed as they arrive). Setting `"logging": true` on a profile records its sessions automatically from the start. *Open Session Logs Folder* opens `logDirectory` in Explorer.
- **Audit logging:** set `"auditLogging": true` at the top level of `settings.json` (for all sessions) or on specific profiles (inherited via `"inherits"`, and also enabled whenever a profile sets `"logging": true`) to append timestamped UTC JSON Lines to `audit.jsonl` in `logDirectory`: `session_start`, `session_end` (with exit code), `recording_start`, `recording_stop`, and `command` events. Secrets in logged commands are masked with `[REDACTED]` before reaching disk, and secrets typed via the Password Managers plugin are never recorded in `audit.jsonl`.

## Help on errors

Errors have a *Help* button that opens the help at the section about them: on banners, on message boxes (`F1` too), and in the windows that say what went wrong in a line of their own (FTP, TFTP Server, Find Files, Type a Password, SSH Keys, the pull request upload and Web Consoles). An error in a plugin opens that plugin's help, and one in Termi-nous itself opens [Termi-nous' own](../HELP.MD). `Esc` closes the help window.

*Help on the Last Error*, in the command palette, opens the help for the last banner after it has gone (the action `lastErrorHelp`, which has no shortcut until you give it one).

The help files are in the `help` folder next to `Termi-nous.exe`. A link in one to a file that isn't installed, such as a plugin's reference, opens on GitHub.

## Error log

When something goes wrong, Termi-nous says so where you are, in a banner, a box or the pane, and writes the same with its reason to `%APPDATA%\Termi-nous\errors.log`. *Open Error Log* in the command palette opens it (the action `openErrorLog`, which has no shortcut until you give it one). Each line has the time (UTC), the part of Termi-nous it came from, the process, what was being done, and why it failed:

```
2026-12-25T12:33:50Z [containers] pid 50712: Running C:\...\docker.exe: it ended with code 1: failed to connect to the docker API ...
```

- **What is written:** settings that can't be read or saved, entries that were skipped, plugins that can't load or that fail, connections and programs that fail or don't answer, and Termi-nous ending unexpectedly.
- **What isn't:** what you type and what sessions show. Anything that looks like a secret is masked, and what password managers print is never written.
- **Size:** at 1 MB it becomes `errors.old.log`, replacing the one before. The same failure is written once in ten minutes.
- **If `settings.json` can't be read,** Termi-nous starts with its defaults and doesn't save over the file, so you can correct it.
- **If a plugin fails** in one of its functions, Termi-nous says so and carries on.
