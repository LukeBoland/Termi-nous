# Passwords and logs

Typing passwords from 1Password, Bitwarden, KeePass and others is in [Password Managers](plugins/vault.md), and how SSH tunnels and the files sidebar ask for theirs in [SSH](plugins/ssh.md#passwords-for-tunnels-the-files-sidebar-and-pr-uploads).

- [Secret Vault](#secret-vault)
- [Session recording and audit logging](#session-recording-and-audit-logging)
- [Help on errors](#help-on-errors)
- [Error log](#error-log)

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
