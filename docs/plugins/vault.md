# Password Managers

The Password Managers plugin types a password or user name from your password manager into the session you are in, such as at a login or `sudo` prompt. Press `Ctrl+Shift+U`, find the entry, and choose to type it. The entries come from Windows Credential Manager, 1Password, Bitwarden, KeePassXC databases, Dashlane and Keeper. It also saves new credentials into Termi-nous's Secret Vault, Windows Credential Manager, 1Password, Bitwarden, KeePassXC or Keeper, and it reads a password manager's entry when a saved host (SSH, RDP, VNC, RCON, FTP) names one as its password.

New to it? Its [help](../../plugins/vault/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is the plugin `vault.dll`, listed as *Password Managers* in **Settings > Plugins**. It adds three commands to the command palette, the shortcut `Ctrl+Shift+U`, a page of its own in Settings, and the `passwordManagers` key in `settings.json`. It has no tab and no sessions. Choosing an entry is the approval for that one use: what it gets is typed into that session alone and then wiped, never shown, logged, saved or put on the clipboard.

## Requirements

- Termi-nous with `vault.dll` in its `plugins` folder, loaded (ticked in **Settings > Plugins**).
- **Windows Credential Manager** needs nothing else: it is always there.
- Each other password manager needs its command-line tool, installed and signed in:

| Password manager | Tool | Signed in how |
|---|---|---|
| 1Password | `op` (1Password CLI) | *Integrate with 1Password CLI* turned on in the 1Password app, so that the app unlocks it (with Windows Hello, for example). |
| Bitwarden | `bw` (Bitwarden CLI) | `bw login` once in a terminal. Termi-nous unlocks it with your master password when needed. |
| KeePassXC | `keepassxc-cli` (comes with KeePassXC) | Each database added to `settings.json`. Termi-nous asks for its master password. |
| Dashlane | `dcli` (Dashlane CLI) | Logged in once in a terminal (`dcli sync`), keeping the master password as it offers to. |
| Keeper | `keeper` (Keeper Commander) | Persistent login turned on: `keeper shell`, then `this-device persistent_login on`. |

A manager whose tool isn't found is simply left out.

Hosts that name a password manager's entry work on another computer too, once that manager's tool is installed and signed in there.

## Using it

### Typing a password

1. Put the cursor where the password goes, such as at `Password:` in an SSH, `sudo` or `runas` prompt.
2. Press `Ctrl+Shift+U` (or choose *Type a Password from a Password Manager...* in the command palette, or *Open Password Managers...* on the Settings page).
3. The *Type a Password* window opens and lists Credential Manager's entries at once, then the password managers' as their tools answer. Type part of a name or user name in *Find*: each word must appear in the name or user name, in any case.
4. Choose the entry, then:
   - ***Type password*** (or `Enter`, or double-click the entry) types the password;
   - ***Password and Enter*** types it and presses `Enter`;
   - ***Type user name*** types the entry's user name.

It is typed into the session in use as keystrokes, not pasted, so a prompt that reads keys one at a time gets it. Termi-nous comes to the front and the window closes. If it can't be typed, the window stays and says why.

It refuses while typing goes to all the panes of the tab (broadcast input), saying *Typing goes to all the panes of this tab. Turn that off first (Ctrl+Shift+B).* A password typed this way doesn't go into the profile's command history. A program that shows what you type, such as a serial session with local echo, shows it as it would show your typing.

### Where the entries come from

- **Windows Credential Manager:** its generic credentials that hold something, as other programs and `cmdkey /generic` save them. A name starting with `LegacyGeneric:target=` is shown without that part. They are shown as from *Windows*. Only names and user names are listed; a password is read only when you choose to type it.
- **1Password:** logins (`op item list --categories Login`), each shown with its vault's name in brackets, such as *Router (Work)*.
- **Bitwarden:** its login items. If the vault is locked, the window says *Bitwarden is locked.* and offers *Unlock...*.
- **KeePassXC:** the entries of each database named in `settings.json`, each by its path in the database (*Work/Router*), shown as from the database's file name. Entries in the recycle bin are left out. Each database is locked until you unlock it.
- **Dashlane:** its passwords (`dcli password --output json`), by title (or address) and login (or email).
- **Keeper:** its records of credential types: `login`, `general`, `serverCredentials`, `databaseCredentials`, `sshKeys`, `pamUser`, `pamMachine`, `pamDatabase` and `pamDirectory`, and records with no type. Other record types are left out. Both v2 and v3 records are read.

The *From* column says which manager each entry came from. The tools run one after another: KeePass databases first, then Dashlane, Keeper, 1Password and Bitwarden.

### Unlocking

*Unlock...* appears in the window while Bitwarden or a KeePass database is locked.

- **Bitwarden** first, if it is locked: a box asks for *Bitwarden's master password*. It is passed to `bw unlock` in its environment, never on a command line. Termi-nous keeps the session key it gets, in memory only, until it exits, you lock again, or the plugin is unloaded. Then it lists again.
- **KeePass databases,** one at a time, in the order they are listed in `settings.json`: a box asks for *The master password of <file>*. Termi-nous keeps it in memory only, and gives it to `keepassxc-cli` on its standard input each time it is needed. It lists again; if the password didn't open the database, it says *<file> didn't open. Is the password right?* and forgets the password, so the database is locked again. A database with `"noPassword": true` (a key file or YubiKey alone) is opened by *Unlock...* without asking.
- **YubiKey:** with a database that uses a YubiKey's challenge-response slot, the status says *Touch your YubiKey if it flashes.* when it is needed (if the key is set to need a touch): once to list the entries, and once for each password typed.

1Password, Dashlane and Keeper unlock through their own apps or saved logins; Termi-nous never asks for their master passwords.

### Locking again

*Lock the Password Managers Again* in the command palette wipes Bitwarden's session key and every KeePass master password Termi-nous holds, and shows *Termi-nous has let go of Bitwarden's key and the KeePass passwords; it asks for them next time.* Nothing else is kept between uses.

### Adding a KeePass database

*Add a KeePass Database to the Password Managers...* in the command palette (or *Add KeePass DB...* on the Settings page) opens a file box, *Add a KeePass Database*, showing *KeePass databases (\*.kdbx)* or *All files*. The database you choose is added to `passwordManagers.keepassDatabases` in `settings.json`, and a banner says *<file> added: Ctrl+Shift+U asks for its password.* (or that `keepassxc-cli` is needed, if it isn't installed). A database already listed isn't added again. For a key file, a YubiKey or no password, edit its entry in `settings.json` afterwards (see [Settings](#settings)).

### Saving a credential

*Credentials and Secret Vault...* in the command palette, which is [Termi-nous's one window for credentials](../passwords-and-logs.md#secret-vault), saves new ones with *Add...*. You choose where it goes:

| Target | Saved as | Reference |
|---|---|---|
| *Termi-nous Secret Vault (Windows Credential Manager)* | Credential Manager entry `Termi-nous Secret: <name>`. No user name. | `vault:<name>` |
| *Windows Credential Manager (Generic)* | A generic credential named as you typed, with the user name, marked *Saved by Termi-nous*. | `cred:<name>` |
| *1Password* (if `op` is found) | A new Login item, by `op item create`. | `op:<id>` |
| *Bitwarden* (if `bw` is found) | A new login item, by `bw create item`, unlocking Bitwarden first if needed. | `bw:<id>` |
| *Keeper Commander* (if `keeper` is found) | A new `login` record, by `keeper record-add`. | `keeper:<uid>` |
| *KeePassXC (<file>)*, one per database (if `keepassxc-cli` is found) | A new entry at the path you typed as its title (such as `Servers/Prod Web`), by `keepassxc-cli add`, unlocking the database first if needed. | `keepass:<database>\|<entry>` |

Dashlane isn't offered as a target. When it is saved, the window says *Saved <reference>*. Use that reference in a host's *Password from*.

That window can choose and add password managers' entries, but doesn't edit or delete them: do that in the password manager itself.

### Passwords for saved hosts

A saved SSH, RDP, VNC or RCON host, or an FTP site, can name a password manager's entry as its *Password from*: `op:<id>`, `bw:<id>`, `dashlane:<id>`, `keeper:<uid>` or `keepass:<database>|<entry path>`. Termi-nous asks this plugin for it when the host connects. (Secret Vault `vault:` and Credential Manager `cred:` entries are read by Termi-nous itself, without the plugin.)

- In a host editor's *...* chooser, *Look in password managers* lists every entry this plugin can name, as *<title> (<user>)   - <manager>*. Before listing, it asks to unlock each locked KeePass database and Bitwarden (*..., to list its entries*); cancelling a box leaves that one out. Credential Manager entries aren't in this list, as the chooser lists them itself.
- When a host connects, a locked database or Bitwarden is unlocked first, asking for its master password in a box over the window that asked, with what it is for.
- For SSH tunnels and the files sidebar, the password box (askpass) offers *Fill from <reference>* when `ssh` asks for a password, not for a key's passphrase. Nothing is filled until you choose it. The Termi-nous that started `ssh` reads the entry: it answers only a box given that entry, with a token made for it, and may ask there for a master password first.

Each read is one use: the password is handed over and wiped.

## Windows and dialogs

### Type a Password

A window of its own (not modal), placed on the monitor Termi-nous is on, in the middle and a third of the way down. Pressing `Ctrl+Shift+U` while it is open brings it to the front.

- ***Find:*** (`Alt+F`): filters the list as you type. `Up`, `Down`, `Page Up` and `Page Down` in it move the list's selection, so you needn't leave the box.
- **List** (*Name*, *User*, *From*): the entries. The first one is chosen.
- **Status line:** what it is doing (*Looking in your password managers...*, *Getting it from <manager>...*, *Unlocking Bitwarden...*), then *N of M entries.* (or *Nothing found.*), followed by what is locked and any manager that didn't answer.
- ***Unlock...*** (`Alt+U`): shown only while Bitwarden or a KeePass database is locked.
- *Typed into the session in use, and nowhere else.*
- ***Type password*** (`Alt+P`, the default button), ***Password and Enter*** (`Alt+E`), ***Type user name*** (`Alt+N`): disabled until an entry is chosen, and while a tool is running.
- ***Help***: opens the [help](../../plugins/vault/HELP.MD) at what to do when something goes wrong, for the errors in the status line.
- ***Close*** (or `Esc`).

### Master password box

Titled *Unlock Bitwarden* or *Unlock <file>*, with one line saying whose password it is (and what for, when a host or chooser asked), a box that shows only dots, ***Unlock*** and ***Cancel***. The box is emptied as soon as you press either.

### Add a KeePass Database

Windows' file box, described under [Adding a KeePass database](#adding-a-keepass-database).

## Commands and shortcuts

You can change or remove the shortcut, and give the other commands one, under **Settings > Shortcuts**, or in `keybindings` in `settings.json` by action id.

| Command palette | Action id | Default shortcut | Settings page button |
|---|---|---|---|
| *Type a Password from a Password Manager...* | `vault.type` | `Ctrl+Shift+U` | *Open Password Managers...* |
| *Lock the Password Managers Again* | `vault.lock` | | |
| *Add a KeePass Database to the Password Managers...* | `vault.addKeePass` | | *Add KeePass DB...* |
| | | | *Rescan CLI Tools* |

In the *Type a Password* window: `Enter` types the password, `Esc` closes, and the underlined letters above choose each button.

## Settings

### `passwordManagers` in settings.json

The plugin only writes this key when you add a KeePass database. It reads it each time the window opens, a host asks for an entry, you save a credential, or you press *Rescan CLI Tools*; editing `settings.json` alone doesn't update the Settings page until one of those.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `keepassDatabases` | array | `[]` | The KeePass databases to read. Each item is a path (string), or an object (below). Items with no path are ignored. |
| `keeperConfig` | string | `""` (Keeper's own default) | Path to Keeper Commander's `config.json`, passed as `--config <path>` to every `keeper` command. |

Each object in `keepassDatabases`:

| Field | Type | Default | Meaning |
|---|---|---|---|
| `database` | string | required | The `.kdbx` file. |
| `keyFile` | string | none | A key file, passed as `-k`. |
| `yubikey` | string | none | A YubiKey challenge-response slot, passed as `-y`: `"1"` or `"2"`, or `"2:12345678"` for the key with that serial number. Anything else is ignored. |
| `noPassword` | boolean | `false` | The database has no master password (a key file or YubiKey alone): *Unlock...* doesn't ask for one, and `--no-password` is passed. |

Changing a database's path or options in `settings.json` forgets the master password given for it.

Example (made-up paths):

```json
"passwordManagers": {
  "keepassDatabases": [
    "C:\\Users\\me\\Passwords.kdbx",
    { "database": "D:\\Work\\Team.kdbx", "keyFile": "D:\\Work\\Team.keyx" },
    { "database": "D:\\Lab\\Lab.kdbx", "yubikey": "2", "noPassword": true }
  ],
  "keeperConfig": "C:\\Users\\me\\.keeper\\config.json"
}
```

Hosts name entries in their own keys (`"passwordFrom"`), not here.

### Its page in Settings

**Settings > Password Managers** shows:

| Row | What it shows |
|---|---|
| *1Password CLI (op)* | Where `op` was found, or *Not found*. |
| *Bitwarden CLI (bw)* | Where `bw` was found, or *Not found*. |
| *KeePassXC CLI* | Where `keepassxc-cli` was found, or *Not found*. |
| *Dashlane CLI (dcli)* | Where `dcli` was found, or *Not found*. |
| *Keeper Commander* | Where `keeper` was found, or *Not found*. |
| *KeePass databases* | *N configured*. |
| *Keeper config* | The `keeperConfig` path, or *(default)*. |

Buttons: *Open Password Managers...* (the *Type a Password* window), *Add KeePass DB...* and *Rescan CLI Tools* (looks for the tools again and reads `passwordManagers` again).

## Files and programs

**Where the tools are looked for.** First on the `PATH` (as `<name>.exe`, then `<name>.cmd`), then:

| Tool | Other places |
|---|---|
| `op` | `%LOCALAPPDATA%\Microsoft\WinGet\Links\op.exe`, `%ProgramFiles%\1Password CLI\op.exe` |
| `bw` | `%APPDATA%\npm\bw.cmd`, `%LOCALAPPDATA%\Microsoft\WinGet\Links\bw.exe` |
| `keepassxc-cli` | `%ProgramFiles%\KeePassXC\keepassxc-cli.exe`, `%LOCALAPPDATA%\Programs\KeePassXC\keepassxc-cli.exe` |
| `dcli` | `%APPDATA%\npm\dcli.cmd`, `%LOCALAPPDATA%\Microsoft\WinGet\Links\dcli.exe` |
| `keeper` | `%ProgramFiles%\Keeper Commander\keeper.exe`, `%ProgramFiles(x86)%\Keeper Commander\keeper.exe`, `%LOCALAPPDATA%\Programs\Keeper Commander\keeper.exe` |

They are looked for when the plugin loads, each time the window opens, and before each read or save.

**Programs run.** Each runs without a window, its error output discarded, with up to 60 seconds to answer (20 or 30 seconds when saving). A `.cmd` (as npm installs `bw` and `dcli`) runs through `cmd.exe /d /s /c`. All run in a job object, so they are ended if the plugin is unloaded.

| Manager | To list | To get a password | To save |
|---|---|---|---|
| 1Password | `op item list --categories Login --format json` | `op item get <id> --fields label=password --reveal` | `op item create --format json -` (the item as JSON on standard input) |
| Bitwarden | `bw status`, then `bw list items` | `bw get password <id>` | `bw encode`, then `bw create item` (the item on standard input) |
| Bitwarden, unlocking | | `bw unlock --raw --passwordenv TN_BW_PASSWORD` (the master password in that environment variable) | |
| KeePassXC | `keepassxc-cli export -f csv -q [-k <key file>] [-y <slot>] [--no-password] <database>` | `keepassxc-cli show -s -a Password -q [...] <database> <entry>` | `keepassxc-cli add -p [-u <user>] -q [...] <database> <entry>` |
| Dashlane | `dcli password --output json` | `dcli password id=<id> --output password` | |
| Keeper | `keeper [--config <path>] list -l --format json` | `keeper [--config <path>] get --format json -- <uid>` | `keeper [--config <path>] --batch-mode`, given `record-add --record-type=login --title='<title>' ['login=<user>'] 'password=<password>'` on its standard input |

Bitwarden's session key, once unlocked, is given to each `bw` command in the `BW_SESSION` environment variable. KeePass master passwords go to `keepassxc-cli` on its standard input (for `add`, the master password then the new password, each on its own line).

**Windows Credential Manager** is read with `CredEnumerate` (names only) and `CredRead` (the one chosen), and written with `CredWrite` through Termi-nous's Secret Vault code.

**Files.** It reads `settings.json`'s `passwordManagers` key, and writes it only when you add a KeePass database. It writes no other file. The KeePass databases are opened only by `keepassxc-cli`.

## Security

- **Each use is approved.** A password is fetched only when you choose an entry (or a host you connect names one) and is used once.
- **Typed, not stored.** The password goes into the session in use as keystrokes. It isn't put on the clipboard, into other panes (it refuses while broadcast input is on), into the command history, onto the screen by Termi-nous, into `settings.json`, the audit log or any log of the plugin's own.
- **Not in the error log.** What the password managers' tools print is never written to `errors.log`.
- **Not for AI agents.** An agent that [controls Termi-nous](../ai-agents.md) can't run this plugin's commands or use the password managers.
- **Wiped.** Every buffer that held a password is overwritten before it is freed: what the tools print, the environment block given to a tool, the line written to its standard input, Credential Manager's blobs (zeroed even when only names are listed), the master password box's text, and the save window's password box. Listings from `bw`, `dcli`, `keeper` and `keepassxc-cli export` contain passwords too: only titles and user names are taken from them, and the rest is wiped.
- **Held in memory only, until locked:** Bitwarden's session key and KeePass master passwords. *Lock the Password Managers Again*, unloading the plugin or exiting Termi-nous wipes them. A KeePass password that fails to open its database is wiped at once.
- **Master passwords are never put on a command line** (where other programs could read them): Bitwarden's goes in an environment variable of `bw` alone, KeePass's on `keepassxc-cli`'s standard input. New passwords saved to 1Password, Bitwarden, KeePassXC and Keeper go on standard input too (Keeper Commander in batch mode, reading the `record-add` command there).
- **References are checked.** A reference, or an entry from a tool's own list, that would read as a tool's option (an id starting with `-`), has control characters, or (for Keeper) isn't 1 to 64 of `A–Z a–z 0–9 _ -` is refused. KeePass entry paths to save are refused if they hold `|`, `..`, control characters or start with `-`. Arguments are quoted as Windows programs read them back. A YubiKey slot that isn't `1`, `2` or `1:`/`2:` and digits is left off the command line.
- **Titles, user names and passwords to save** can't contain control characters or line breaks.
- **Secret Vault and Credential Manager names** follow Termi-nous's rules: Secret Vault names use letters, digits, `_`, `-`, `.`, `/` and `:` (up to 120); generic names may not start with `Termi-nous ` (reserved for Termi-nous's own entries) or contain `*`.

## Unloading

Untick *Password Managers* in **Settings > Plugins** to unload it. It unloads at any time: the *Type a Password* window closes, a tool still running is ended, and Bitwarden's session key, the KeePass master passwords and any password waiting to be typed are wiped. Its commands, shortcut and Settings page go. A host naming a password manager's entry can no longer read it: Termi-nous says *The password <reference> is a password manager's: the Password Managers plugin, which reads it, isn't loaded.* Secret Vault (`vault:`) and Credential Manager (`cred:`) references still work, as Termi-nous reads those itself.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| Message | What it means | What to do |
|---|---|---|
| *Nothing found.* | No entries in any manager it could read. | Check the tools are installed (see the Settings page) and signed in. |
| *Bitwarden is locked.* | `bw` is logged in but locked. | Press *Unlock...* and give the master password. |
| *Bitwarden isn't logged in: run bw login once.* | | Run `bw login` in a terminal. |
| *Bitwarden didn't answer.* | `bw list items` failed. | Run `bw list items` in a terminal to see why. |
| *Bitwarden didn't unlock. Is the master password right?* | | Try again. |
| *<file> is locked.* | A KeePass database hasn't been given its master password. | Press *Unlock...*. |
| *<file> didn't open. Is the password right?* (*...and the YubiKey in?* with a YubiKey) | `keepassxc-cli` couldn't open it with what was given. The password is forgotten. | Check the password, key file and YubiKey, then *Unlock...* again. |
| *KeePassXC's keepassxc-cli wasn't found.* | Databases are listed in settings, but the tool isn't installed. | Install KeePassXC, then press *Rescan CLI Tools* or reopen the window. |
| *1Password didn't answer; is it unlocked, with the app's CLI integration on?* | `op item list` failed. | Unlock the 1Password app and turn on *Integrate with 1Password CLI* in its settings. |
| *Dashlane didn't answer: run dcli sync once in a terminal, so that it is logged in.* | | Run `dcli sync`. |
| *Keeper didn't answer: run keeper shell and turn on persistent login (this-device persistent_login on).* | | Do that, and set `keeperConfig` if your config file is elsewhere. |
| *Windows couldn't read that credential.* | The Credential Manager entry has gone or can't be read. | Check it in Credential Manager. |
| *<file> is locked again; unlock it first.* | The database was locked after the list was made. | Press *Unlock...*. |
| *It couldn't be got from <manager>.* | The tool didn't give a password for that entry (an entry with no password, or the manager locked meanwhile). | Check the entry has a password, and the manager is unlocked. |
| *There is no session to type it into.* | No session is open. | Open one first. |
| *Typing goes to all the panes of this tab. Turn that off first (Ctrl+Shift+B).* | Broadcast input is on. | Press `Ctrl+Shift+B`, then try again. |
| *The Password Managers window is busy; try again in a moment.* | A host or the save window asked while the *Type a Password* window was waiting for a tool. | Wait for the window's status to settle. |
| *<Manager>'s command-line tool isn't installed, so <reference> can't be read.* | A host names an entry of a manager whose tool isn't found. | Install the tool, or change the host's *Password from*. |
| *<file> isn't among the Password Managers' KeePass databases (add it with Add a KeePass Database).* | A host names a database not in `keepassDatabases`. | Add the database. |
| *<file> didn't give <entry>. Is the master password right, and the entry there?* / *<Manager> didn't give the password of <reference>. Is it unlocked, and the entry there?* | Reading a host's entry failed. | Check the entry exists and the manager is unlocked. |
| *<file> is already among the password managers.* | That database is already listed. | |
| *It couldn't be saved: <error>* | `settings.json` couldn't be written when adding a database. | Check the file isn't read-only. |
| *Enter a title for the credential.* / *Enter a password or secret value.* | A box is empty in *Add Credential*. | |
| *Title, username, and secret cannot contain control characters or line breaks.* | | |
| *Enter a valid KeePass entry title (no '\|', '..', leading '-', or control characters).* | | Choose another title. |
| *KeePassXC couldn't add "<entry>" (an entry with that name may already exist).* | | Choose another title, or check the database is unlocked. |
| *1Password couldn't save the entry. Is 1Password signed in and unlocked?* / *Bitwarden couldn't save the entry. Is Bitwarden unlocked?* / *Keeper couldn't save the entry. Is Keeper Commander signed in?* | The tool failed or gave no id back. | Check the tool works in a terminal. |
| *That KeePass database isn't configured in Password Managers.* | | Add it with *Add a KeePass Database*. |
| *Names starting with "Termi-nous " are reserved...*, *Use letters, digits, '_', '-', '.', '/' or ':' in a secret name.*, *The secret value is too large for Windows Credential Manager...* | Termi-nous's rules for Secret Vault and Credential Manager entries. | Choose another name, or a shorter value. |

## Limitations

- Tools are found on the `PATH` Termi-nous started with (not the registry's current `PATH`) and in the folders listed above. A tool installed elsewhere isn't found.
- Only generic Credential Manager entries are listed, not Windows (domain) credentials or certificates.
- Only 1Password logins, Bitwarden logins, Keeper's credential record types, and Dashlane passwords are listed. Only the password field is typed (1Password's field labelled `password`; Keeper's `password` or `secret` field).
- Dashlane can't be saved to.
- Saving to Keeper hasn't been tried against Keeper Commander itself (it isn't installed here), nor against a stand-in.
- *Unlock...* opens one locked manager at a time (Bitwarden first, then each database in turn): press it again for the next.
- What the tools write to their error output is discarded, so the messages above are Termi-nous's guesses at why something failed.
- Each listing runs every tool again; a big vault or a slow tool takes a while each time the window opens.
- Editing `passwordManagers` in `settings.json` takes effect the next time the window opens, a host asks for an entry, or *Rescan CLI Tools* is pressed.

**Not yet tested** (from [remaining_tests.MD](../../remaining_tests.MD)):

- **1Password:** listing through `op`, the app's unlock prompt, and typing a password (the CLI isn't installed on the test machine).
- **Bitwarden:** a locked vault, *Unlock...*, listing, typing, and *Lock the Password Managers Again*.
- **A KeePassXC database with a YubiKey** (`"yubikey": "2"`, with and without a master password): *Unlock...*, the touch messages, listing and typing.
- **Dashlane:** listing, typing, and the message when `dcli` isn't logged in.
- **Keeper** against a real Keeper Commander installation and account (tested live only with a stand-in `keeper.cmd`).
- **Entries as hosts' saved passwords:** a locked KeePass database or Bitwarden asking for its master password as a session starts (and its box over the askpass box, for SSH); 1Password, Bitwarden, Dashlane and Keeper entries; RDP and FTP with a manager's entry. KeePass entries for VNC and SSH are tested.
- On the AddressSanitizer build, *Type user name* was missed in 2 of 4 runs of the Credential Manager test (7 of 7 on the release build); not yet explained.

## For developers

### Source files

| File | Its job |
|---|---|
| [VaultPlugin.cpp](../../plugins/vault/VaultPlugin.cpp) | The plugin: `TnGetPlugin`; finding the tools and reading settings (`FindTools`); running a tool with extra environment or standard input and collecting its output (`RunTool`); Credential Manager (`CredentialEntries`, `CredentialSecret`); listing (`ListManagers`, on a worker thread for the window, handed back through a `plugin::Mailbox`); fetching (`FetchSecret`); unlocking (`Unlock`, `UnlockKeePassNow`, `UnlockBitwardenNow`, `AskMasterPassword`); the *Type a Password* window (`Show`, `DialogProc`); the API 7 entry points `ListSecrets` and `ReadSecret`; the API 9 `ListSaveTargets`, `SaveSecret`, `SaveCredentialDialog`, `GetSettingsTab` and `RunSettingsAction`; locking and unloading. |
| [VaultParse.h](../../plugins/vault/VaultParse.h), [VaultParse.cpp](../../plugins/vault/VaultParse.cpp) | The parts that don't need Windows and never hold a password for long: parsing what `op`, `bw`, `keepassxc-cli export -f csv` (RFC 4180, with each field wiped), `dcli` and `keeper` print; `ParseKeeperPassword`; `IsKeeperUid`, `KeeperArguments`; `KeePassOptions`, `IsYubiKeySlot`, `KeePassArguments`; `QuoteArgument`; `FilterEntries`; references (`SecretRef`, `EntryFromRef`); `TrimLineEnd`, `Wipe`; and the save helpers (`BuildOnePasswordCreateJson`, `BuildBitwardenCreateJson`, `ParseCreatedItemId`, `ParseKeeperCreatedUid`, `SanitizeKeePassEntryPath`). |
| [../../src/SecretVault.h](../../src/SecretVault.h), [../../src/SecretVault.cpp](../../src/SecretVault.cpp) | Termi-nous's Secret Vault and Credential Manager code, compiled into the plugin too: `SetVaultSecret` and `SetGenericCredential` for *Save Credential*, and the reference rules (`ParseCredentialRef`). |
| [vault.vcxproj](../../plugins/vault/vault.vcxproj) | The Visual Studio project (also built by CMake). Links `comctl32`, `advapi32` and `comdlg32`. |

Plugin facts: id `vault`. It has no `CanUnload` (it can always unload) and no `SettingsChanged` (settings are read in `FindTools`). The window's tool runs are one at a time (`g_busy`); `ListSecrets`, `ReadSecret` and `SaveSecret` run on the window's thread with a wait cursor and refuse while the window's worker is busy. Typing goes through the host's `TypeSecretIntoActiveSession`, which writes keystrokes into the active pane without copying the secret, refuses with broadcast input on, and keeps it out of the command history.

### Tests

Unit tests in [../../tests/core_tests.cpp](../../tests/core_tests.cpp):

- `TestVaultParsing`: parsing each tool's output (1Password, Bitwarden and its status, KeePass CSV with quoted fields, the root group dropped and the recycle bin left out, Dashlane, Keeper v2/v3 and filtered record types), `ParseKeeperPassword`, `IsYubiKeySlot`, `KeePassArguments` (key file, slot, `--no-password`, a bad slot left out), `SecretRef`/`EntryFromRef` round trips and refused references, and `FilterEntries`.
- `TestProductionAndRemoteTimezones` (its last block): `BuildOnePasswordCreateJson`, `BuildBitwardenCreateJson`, `ParseKeeperCreatedUid`, `SanitizeKeePassEntryPath`, and a generic Credential Manager save round trip.
- `TestSecretVault`: Secret Vault names and references.
- `TestSecretInput`: a secret sent to a shell doesn't enter the command history.

Contract and robustness tests:

- [../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp): loads and unloads the plugin with junk input like every plugin; on the host side, the save targets (Secret Vault and Credential Manager first), a Secret Vault save read back by its reference, and references that can't be read.
- [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h): the `password-managers` target (every parser above, `EntryFromRef`/`SecretRef`, `ParseCredentialRef`, `ValidateCredentialRef`, `ParseVaultRef`), run by `robustness_tests` and libFuzzer.

Live tests, run against the program (see [../../tests/live_harness.py](../../tests/live_harness.py)), all with made-up credentials:

- [../../tests/live_vault_test.py](../../tests/live_vault_test.py): Credential Manager (via `cmdkey`): *Password and Enter* answering `set /p`, *Type user name*, the refusal with broadcast input, and the password kept out of the command history.
- [../../tests/live_keepass_test.py](../../tests/live_keepass_test.py): KeePassXC databases made by `keepassxc-cli`: locked at first, a wrong then right password, a key file, `noPassword`, the recycle bin left out, a password with spaces and quotes, and locking again.
- [../../tests/live_keeper_test.py](../../tests/live_keeper_test.py): a stand-in `keeper.cmd` with `keeperConfig`: records listed and filtered, user name and v3 password typed, `--config` passed.
- [../../tests/live_manager_passwords_test.py](../../tests/live_manager_passwords_test.py): a VNC host whose *Password from* is a KeePass entry (`ReadSecret`).
- [../../tests/live_password_chooser_test.py](../../tests/live_password_chooser_test.py): the *...* chooser's *Look in password managers* (`ListSecrets`).
- [../../tests/live_ssh_manager_password_test.py](../../tests/live_ssh_manager_password_test.py) and [../../tests/live_ssh_password_test.py](../../tests/live_ssh_password_test.py): SSH's askpass box filling from a KeePass entry, and a made-up token refused.
- [../../tests/live_plugins_reload_test.py](../../tests/live_plugins_reload_test.py): the plugin unloaded and loaded again.
- Related, in Termi-nous rather than the plugin: [../../tests/live_secret_vault_test.py](../../tests/live_secret_vault_test.py), [../../tests/live_askpass_saved_test.py](../../tests/live_askpass_saved_test.py), [../../tests/live_saved_passwords_test.py](../../tests/live_saved_passwords_test.py) and [../../tests/live_rdp_saved_password_test.py](../../tests/live_rdp_saved_password_test.py) (Secret Vault and Credential Manager references).

After changing the code, run `graphify update .` to keep the knowledge graph current.

## License

Copyright © 2026 Luke Boland. The Password Managers plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/vault/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [SSH](ssh.md): and [Remote Desktop](rdp.md), [VNC](vnc.md), [FTP](ftp.md) and [RCON](rcon.md), whose hosts can sign in with a saved password
- [Secret Vault](../passwords-and-logs.md#secret-vault): Termi-nous' own store
- [Passwords for tunnels and files](ssh.md#passwords-for-tunnels-the-files-sidebar-and-pr-uploads): how SSH asks for them
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
