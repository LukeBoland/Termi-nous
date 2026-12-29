# SSH

The SSH plugin adds the *SSH* tab to Termi-nous. It lists your saved SSH hosts and the hosts named in `~/.ssh/config`, and opens each in a terminal session running Windows' `ssh.exe`. It also keeps tunnels (port forwards) open in the background, shows a sidebar with the files on the host of the SSH session in use (over SFTP), manages your SSH keys and `known_hosts`, and compares a pull request's files with a folder on a host and uploads only the ones that changed.

New to it? Its [help](../../plugins/ssh/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is `ssh.dll` in the `plugins` folder next to `Termi-nous.exe` (plugin id `ssh`, version 1.0). Its tab and sessions are coloured red (`#C0392B`); hosts from `~/.ssh/config` carry a 🔐 icon. When there are no hosts, the tab's menu says *No SSH hosts*.

## Requirements

- **The OpenSSH client** (`ssh.exe` and `ssh-keygen.exe`), found on `PATH`. It is one of Windows' optional features; *OpenSSH Client in Optional Features...* in the SSH menu opens that page of Windows Settings.
- **For tunnels and the files sidebar without a key:** an `ssh.exe` that honours `SSH_ASKPASS_REQUIRE` (OpenSSH 8.4 or later), so that it can ask for a password through Termi-nous. A key without a passphrase, or one loaded into the SSH agent, needs nothing more.
- **For the files sidebar:** the server must offer the SFTP subsystem, as OpenSSH's `sshd` normally does.
- **For *Diff PR & Upload Changed Files*:** `git` for a branch diff, or GitHub's `gh` (signed in) for a pull request, on `PATH`; `sha256sum` on the server for the exact comparison (optional).
- **For saved passwords from a password manager** (`keepass:`, `bw:`, `op:` and so on): the Password Managers plugin, loaded. Secret Vault (`vault:`) and Credential Manager (`cred:`) entries need nothing else.

## Using it

### The SSH tab and its menu

Open the *SSH* tab (click it, or `Ctrl+Alt+F1` to `F12` for its position) to see its menu:

- **Each saved host**, as *SSH: name*, then each host in `~/.ssh/config` that has no saved host of the same name. Choose one to open a session. A host marked as a production system shows a **PROD** pill.
- **Each tunnel**, as *Tunnel name: where it goes* (such as *Tunnel Database: localhost:15432 → db:5432*), with its state on the right: *Off*, *Connecting*, *Open*, *Retrying* or *Failed*. Choose one to start it, or to stop it if it is running.
- ***Add a host...*** opens the *SSH Hosts and Tunnels* window with the *Add Host* box on top.
- ***Add a tunnel...*** opens the same window with the *Add Tunnel* box on top.
- ***SSH Keys & Known Hosts...*** opens the keys window.
- ***Diff PR & Upload Changed Files...*** opens the pull request window.
- ***OpenSSH Client in Optional Features...*** (marked *Windows*) opens Windows Settings at *Optional features*, where the OpenSSH client is added or removed.

The FTP plugin, when loaded, adds *FTP sites...* to this menu too; see its own documentation.

### Opening a session

Choosing a host opens a new session that runs `ssh.exe` in the terminal, so `ssh` asks there for passwords, passphrases and new host keys as usual. The session is named after the host (*Web*, or *Web (1)* and *Web (2)* when several are open).

- **A saved host** runs `ssh.exe` with its port, user, key file, jump hosts, agent forwarding and SSH options (see [Files and programs](#files-and-programs)).
- **A host from `~/.ssh/config`** runs `ssh.exe <alias>`, so everything about it comes from your config file. The file is read again every few seconds, so a host you add or remove there shows up in the tab without a restart. Files it names with `Include` are read too: `~` is your home folder, a relative path is in `~/.ssh`, and the last part may be a pattern such as `config.d/*`.
- **A production host** gets Termi-nous's red **⚠ PRODUCTION** banner and border.
- **A host with a timezone** shows the host's local time at the top right of the session. The session also gets a `TZ` variable, which `ssh` is told to send (`-o SendEnv=TZ`); the server uses it only if its `sshd_config` accepts `TZ` (`AcceptEnv TZ`).

Passwords in the session are asked for by the OpenSSH client, not by Termi-nous, also when the host names a saved one. Closing the session ends its `ssh`. Saved hosts can also be opened from the Jump List and PowerToys Run, like other profiles.

### Adding and changing hosts

1. Choose *Add a host...* in the SSH menu, or *SSH Hosts and Tunnels...* in the command palette and then *Add...*.
2. Fill in the *Add Host* box (see [The Add Host and Edit Host box](#the-add-host-and-edit-host-box)). Only *Host* is needed; *Name* defaults to the host.
3. Press *OK* in the box, then *OK* in the *SSH Hosts and Tunnels* window. The hosts and tunnels are saved to `settings.json` only when that window's *OK* is pressed; *Cancel* there throws away everything changed in it.

To change a host, select it and press *Edit...*, or double-click it. To remove one, select it and press *Remove* or the `Delete` key. Renaming a host moves its tunnels to the new name; removing a host that tunnels go through lists them and asks whether to remove them too.

**Shared with the other plugins.** Each computer is saved once, in the host lookup list that the plugins share. Its address, *Production* mark and timezone are the computer's: change them here and they change for the other plugins that have it. The user, port, key and the rest below are SSH's alone. Removing a host here leaves it in the other plugins that use it.

**In *All Hosts...*** (command palette), which edits that list for all plugins:

- Renaming a computer keeps its tunnels: they go on finding it.
- A computer that a tunnel goes through can't be removed there, nor hidden from SSH: *An SSH tunnel goes through X. Change or remove the tunnel first, in SSH Hosts and Tunnels.*
- *Plugins that can see this host* hides a host from the SSH tab and this window, and keeps its settings. Ticked for a computer SSH has nothing for, SSH gets it with port 22.

### Tunnels

A tunnel forwards a port through one of your saved SSH hosts, with no terminal:

- **Local:** a port on this computer leads to an address the server can reach, such as a database behind it (`ssh -L`).
- **Remote:** a port on the server leads back to an address this computer can reach (`ssh -R`).
- **Dynamic (SOCKS):** a SOCKS proxy on this computer, with connections made from the server (`ssh -D`).

Add one with *Add a tunnel...* in the SSH menu, or *Add...* under *SSH tunnels* in the *SSH Hosts and Tunnels* window. A tunnel needs a saved host; hosts that are only in `~/.ssh/config` can't carry tunnels.

**Starting and stopping.** Choose a tunnel in the SSH menu to start or stop it. *Stop All SSH Tunnels* in the command palette stops them all. A tunnel with *Start when Termi-nous starts* ticked starts when the plugin loads, and when it is added or changed with that box ticked. A tunnel you stopped, or one that failed, isn't started again automatically until you start it.

**States.** *Off* (not running), *Connecting* (`ssh` is logging in), *Open* (the forward is listening, or `ssh` has been logged in for 4 seconds), *Retrying* (it dropped or couldn't open, and will be tried again) and *Failed* (stopped for good; start it again from the menu).

**Reconnecting.** A tunnel that drops, or can't open, is tried again after 2 seconds, then 4, 8, 16 and 32, then once a minute, until it opens or you stop it. Problems that trying again won't fix stop it instead: the server refusing the login (a wrong password or key, or *Cancel* in the password box), or a host key that isn't accepted or has changed.

**Banners.** A banner says when a tunnel opens (*Tunnel Database is open: localhost:15432 → db:5432*), drops or can't open (only the first failure in a row is told, not every retry), or stops, and why. When several things happen at once, the first is shown with how many more there were.

Tunnels keep running whether or not a session of their host is open, and stop when Termi-nous exits or the plugin is unloaded.

### Passwords for tunnels, the files sidebar and PR uploads

Tunnels, the files sidebar and the PR window run `ssh` with no terminal to type in. When `ssh` needs to ask something, it runs Termi-nous again as its *askpass* program, which shows a small box titled after what is asking: *Termi-nous: Tunnel Database*, *Termi-nous: Files on Web*, *Termi-nous: PR Sync on Web* or *Termi-nous: PR Upload to Web*.

- **A password or a key's passphrase:** type it and press `Enter`. It goes straight to `ssh` and isn't kept or written anywhere.
- **The host's saved password:** nothing is filled until you choose it. For a prompt that asks for a password (not a passphrase), *Fill from vault:name* (or `cred:` or a password manager's entry, whatever the host's *Password from* names) fills it. A password manager's entry is read by the Termi-nous that started `ssh`, which the box asks (see [Security](#security)); it may ask there for a master password first.
- ***Choose saved...*** opens the window for credentials with the Secret Vault's and Windows Credential Manager's entries; select one and choose *Use* to fill it. Password managers can't be looked in from there: name their entry in the host's *Password from* instead.
- **A new host key:** the box shows `ssh`'s question with the key's fingerprint, and *Yes* / *No* buttons. *Yes* lets `ssh` add the key to `~/.ssh/known_hosts`, as it would in a terminal.
- **Cancel** refuses the login. A tunnel then stops rather than asking again.

Each new connection asks again: a tunnel that reconnects, or the sidebar for another host. A key loaded into the SSH agent avoids being asked at all.

### The remote files sidebar (SFTP)

Press `Ctrl+Shift+L` in an SSH session, or choose *Toggle Remote Files Sidebar (SFTP)* in the command palette, to show the files on its host in a panel at the right of the terminal. Press it again, or the close button at its top, to hide it.

**What it follows.** The sidebar shows the host of the session in use. Switch to another SSH session and it shows that host's files; switch to a session that isn't SSH and it hides, coming back when you return to an SSH session. It starts in the login's own folder, then follows the shell: it knows where the shell is from OSC 7, or from the `user@host: ~/folder` title most Linux prompts set. You can browse elsewhere meanwhile; the next `cd` brings it back.

**Its own connection.** The sidebar opens its own SSH connection with the same command as the session (same host, user, port, key, jump hosts and options) and asks for a password through the box above if it needs one. Sessions that run a command of their own, such as `ssh host -t tmux`, can't show their files. A connection that hasn't been looked at for a minute is closed; hiding the sidebar closes those that aren't busy (a transfer carries on).

**Its place.** The [Output Inspector](inspector.md) uses the same place at the right of the window. The one opened last is shown, and closing it brings back the one under it.

**The panel:**

- **The header** shows the host's name, and four buttons from the right: close, upload, refresh and up a folder. For a production host it is red and the name starts with *⚠ PROD:*.
- **Below it**, the folder shown.
- **The list:** *..* (up a folder, except at `/`), then folders and then files by name, with each file's size. The mouse wheel scrolls it, three rows a notch.
- **The footer** says what is happening (*Connecting to Web...*, *Loading...*, *12 items*, *Empty folder*, or an error in red). During a transfer it shows what is being sent, how much is done, a progress bar and a cancel button.

**Doing things with the mouse** (the sidebar doesn't take the keyboard, which stays with the terminal):

- **Double-click** a folder to open it, or a file to download it to your Downloads folder. A name already there gets a number, such as *report (2).pdf*. A link is followed: to a folder it opens, to a file it downloads.
- **Drop files or folders** from Explorer onto the sidebar, or use the upload button (*Upload files*, several may be chosen), to upload them into the folder shown.
- **Drag** a file or folder out of the sidebar into Explorer or onto the desktop to copy it there. Explorer is told the names and sizes at once, and each file is downloaded only when dropped; Termi-nous waits while the files come down. Up to 10,000 files and folders can be dragged at once.
- **Right-click** a row for *Open* (folders), *Download*, *Download to...*, *Rename...*, *Delete* and *Copy path*, then *Upload files here...*, *Upload a folder here...*, *New folder...* and *Refresh*. Right-click below the last row for just the last four.

**Uploading.** Before uploading a folder, the sidebar counts what it holds and asks (*Upload site to Web:/home/me?* *That is 12 files, 3.4 MB.*). Before replacing anything already there, it lists up to 8 of the names and asks; *No* is the default. A folder that is already there is merged with the one uploaded: files with the same names are replaced, others are kept. Links and junctions inside an uploaded folder are skipped. When done, a banner says *Uploaded 12 files* (and how many links were skipped).

**Downloading.** *Download* saves into your Downloads folder; *Download to...* asks where (a file name for a file, a folder for a folder). A file is written to `name.part` and renamed when complete, so a cancelled or failed download leaves nothing behind, and leaves any earlier copy alone. A banner says where it went. Links inside a downloaded folder are skipped rather than followed, and remote names Windows doesn't allow, such as `what?.txt`, are saved with `_` in place of the characters it refuses.

**Renaming, deleting, making folders.** *Rename...* and *New folder...* ask for a name; a name can't be empty, `.`, `..`, or contain `/` or control characters. *Delete* asks first (*No* is the default); only an empty folder can be deleted.

**Sending files from Find Files.** Find Files (or Everything Search) can send found files to the sidebar with *Upload to SFTP*, while an SSH session is in use. The sidebar opens, and asks the same questions as a drop on it.

### Diff PR & Upload Changed Files

Choose *Diff PR & Upload Changed Files...* in the SSH menu (or *SSH: Diff PR with Host & Upload Changed Files...* in the command palette, or *PR Diff & Upload...* on the plugin's Settings page). This compares the files a pull request or branch changes with the same files in a folder on an SSH host, and uploads only those that differ. If one is a link to a file outside the repository's folder, nothing is compared, and the window names it.

1. **Pick the host.** *SSH Host* lists saved hosts, then `~/.ssh/config` hosts. If an SSH session is in use, its host is chosen, and *Remote dir* is filled with the folder its shell is in (otherwise `.`, the login's folder).
2. **Pick the local repository.** *Local repo* starts as the folder of the session in use, if it isn't SSH; otherwise Termi-nous's own folder. *Browse...* chooses another.
3. **Pick where the file list comes from** (*PR Source*), and fill in the box beside it:
   - *GitHub PR # or URL (gh pr view)*: a pull request number or address. Runs `gh pr view <PR> --json files` in the local repository.
   - *Git diff vs base branch (git diff)*: a branch or ref, `origin/main` by default. Runs `git diff --name-status <ref>...HEAD` there (the changes since the branch left `<ref>`).
   - *File list on disk (JSON / git / txt)*: a file chosen with *File...*: `gh`'s or GitHub's JSON, `git diff --name-status` output, or a plain list of paths, one a line (blank lines and lines starting with `#` are skipped).
4. **Press *Compare PR with SSH*.** The window looks at each local file, connects over SFTP, and checks each file on the host. With *Compare exact SHA-256 on remote* ticked (the default) it also hashes the local files, and runs `sha256sum` on the host for those that exist there.
5. **Check the table.** Each file shows its path, its *PR* status (*Added*, *Modified*, *Deleted*, *Renamed* or *File*), a *Diff Status*, local and remote sizes and details:
   - *New*: missing on the host. Ticked.
   - *Changed*: the SHA-256 differs; or, without hashes, the size differs or the local file is more than 2 seconds newer. Ticked.
   - *Unchanged*: the same. Not ticked.
   - *Deleted in PR*: never uploaded, and not deleted on the host either.
   - *Missing locally*: not in the local repository. Never uploaded.

   Tick or untick rows as you like; *Select Changed Only* puts the ticks back on the new and changed files.
6. **Press *Upload Selected Changed*.** The ticked new and changed files are uploaded over SFTP to the same relative paths under *Remote dir*, making folders as needed. For a production host it asks first (*Production Upload Confirmation*, *No* the default), and the window shows a warning line as soon as such a host is chosen.

*Stop* cancels a comparison or upload in progress. The status line at the bottom says what is happening, and how it ended (*Successfully uploaded 3 changed file(s) via SFTP.*, or how many were uploaded before it stopped, and why).

### SSH keys and known hosts

Choose *SSH Keys & Known Hosts...* in the SSH menu, or *SSH Keys and Known Hosts...* in the command palette. It works in `~/.ssh`, or the folder `"sshDirectory"` names. See [The SSH Keys & Known Hosts window](#the-ssh-keys--known-hosts-window).

## Windows and dialogs

### The SSH Hosts and Tunnels window

Opened by *SSH Hosts and Tunnels...* in the command palette, *Add a host...* and *Add a tunnel...* in the SSH menu, and *Manage Hosts & Tunnels...*, *Add Host...* and *Add Tunnel...* on the plugin's Settings page.

- ***SSH hosts:*** each saved host's *Name* and *Address* (`user@host`, `port N` when it isn't 22, and `via` its jump hosts). *Add...*, *Edit...* and *Remove* beside it; double-click edits, `Delete` removes. A line below says *Hosts in ~/.ssh/config are listed under SSH automatically.*
- ***SSH tunnels (port forwards):*** each tunnel's *Name*, the host it goes *Through*, and the *Forward* it makes. *Add...*, *Edit...* and *Remove*; double-click edits, `Delete` removes (without asking).
- ***OK*** saves the hosts and tunnels to `settings.json` and applies them at once: changed or removed tunnels are stopped, unchanged ones keep running. The same goes for any other change to the settings, such as *Reload settings.json* or a restore from a git repository; changed tunnels with *Start when Termi-nous starts* then start again, and open sessions stay open. ***Cancel*** keeps nothing.

Adding a tunnel with no saved hosts says *Tunnels go through a saved SSH host. Add one first.*

### The Add Host and Edit Host box

| Field | What it is |
|---|---|
| *Name* | What the host is called in the menu and its sessions. Empty: the host's name. Up to 100 characters, no control characters, and unique. |
| *Host* | The host name or IP address (required). Letters, digits and `. - _ : %` only, up to 255 characters, not starting with `-`. |
| *Port* | 1 to 65535; 22 by default. |
| *User* | Optional. Letters, digits and `. - _ @ \ + $`, up to 100 characters, not starting with `-`. |
| *Key file* | Optional private key, given to `ssh -i`. *Browse...* chooses one. Up to 1,000 characters; no `"`, control characters, leading `-` or trailing `\`. |
| *Jump via* | Optional hosts to go through first, as `ssh -J` takes them: `[user@]host[:port]`, several separated by commas, without spaces. IPv6 addresses in brackets. The jump hosts' keys come from `~/.ssh/config`, the SSH agent or the usual key files (`~/.ssh/id_*`), as `-i` is for the destination only. Tunnels, the sidebar and PR uploads go through them too. |
| *SSH options* | More of `ssh`'s settings, as `-o` takes them: `Key=Value`, separated by spaces (such as `MACs=hmac-sha2-256-etm@openssh.com ServerAliveInterval=30`). A pasted `-o` before one, or `-oKey=Value`, is taken too. Used by the session, its tunnels, its sidebar and PR uploads. See [Security](#security) for those refused. Up to 32. |
| *Forward my SSH agent (only to hosts you trust)* | `ssh -A`, for the terminal session only (not tunnels). |
| *Password from* | Optional saved password, offered in the password box of tunnels, the sidebar and PR uploads: a Secret Vault entry (`vault:<name>`), a generic Windows Credential Manager entry (`cred:<name>`, as `cmdkey /generic` saves them) or a password manager's entry (`op:<id>`, `bw:<id>`, `dashlane:<id>`, `keeper:<uid>` or `keepass:<database>\|<entry path>`). The list offers your Secret Vault and Credential Manager entries; *...* opens the window for credentials, where *Look in password managers* adds theirs. Only the name is saved, never the password. The terminal session doesn't use it: `ssh` asks there as usual. |
| *Timezone* | Optional: an IANA name (`America/New_York`, `UTC`), a Windows time zone name, or a UTC offset (`UTC+9`, `UTC-05:30`). The list offers over 200. |
| *Production system (show warning banner)* | Marks the host as production. |

*OK* checks the fields in order and shows the first problem in a message box, leaving the box open:

- *Enter the host's name or IP address.*
- *The name is too long or has characters that can't be used.*
- *The host must be a host name or IP address, without spaces or other punctuation.*
- *The port must be between 1 and 65535.*
- *The user name has characters that can't be used.*
- *The key file's path has characters that can't be used.*
- *The jump hosts must be [user@]host[:port], separated by commas, without spaces.*
- *The saved password must be vault:<name> ...* (an unknown kind of reference)
- *The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.*
- *A host can have up to 32 SSH options.*
- For an option: *... must be Key=Value, such as ServerAliveInterval=30.*, *... must start with a setting's name, in letters and digits.*, *The SSH option X is too long.* (over 500 characters), *The SSH option X's value can't have spaces, quotes or control characters.*, or *The SSH option X can't be used here: it runs a program on this computer, or reads settings from elsewhere. Put it in ~/.ssh/config if you need it.*
- *There is already a host called "X".*

### The Add Tunnel and Edit Tunnel box

| Field | What it is |
|---|---|
| *Name* | Unique, up to 100 characters, no control characters. |
| *Through host* | The saved host it goes through (the first is chosen for a new tunnel). |
| *Type* | *Local*, *Remote* or *Dynamic (SOCKS)*. A note below explains the one chosen. |
| *Listen here on* / *Listen on server* | The address to listen on (on this computer, or on the server for *Remote*), and its *Port* (1 to 65535). Empty (or `localhost`): the loopback address only. `*`: all addresses. Otherwise a host name or IP address. A remote tunnel listening on more than the server's own address needs `GatewayPorts` in the server's settings. |
| *Connect to* | The destination's host name or IP address, and its *Port*. Off for *Dynamic*. |
| *Start when Termi-nous starts* | Starts the tunnel when the plugin loads. |

Messages on *OK*: *Enter a name.*, *The name is too long or has characters that can't be used.*, *Choose the SSH host that the tunnel goes through.*, *The port to listen on must be between 1 and 65535.*, *The address to listen on must be a host name or IP address, or \* for all of them.*, *The destination must be a host name or IP address, without spaces or other punctuation.*, *The destination port must be between 1 and 65535.*, *There is already a tunnel called "X".*

### The password box (askpass)

Shown by Termi-nous run again as `ssh`'s askpass program (described in [Passwords for tunnels, the files sidebar and PR uploads](#passwords-for-tunnels-the-files-sidebar-and-pr-uploads)). It shows `ssh`'s question, a hidden text box, *Fill from ...* (only for a password prompt, when the host names a saved password; for a password manager's entry, only when the plugin's broker is there to ask), *Choose saved...*, *OK* and *Cancel*. For a yes/no question the buttons are *Yes* and *No*.

### The files sidebar's boxes

- ***Rename*** (*New name for X:*) and ***New folder*** (*Name of the new folder:*): one line of text, *OK* and *Cancel*.
- ***Upload files***, ***Download to***, ***Upload a folder to /path*** and ***Download X into***: Windows' file and folder pickers.
- **Questions:** upload of folders (how many files and how big), replacing names already there, and *Delete X from Web?* (*Only an empty folder can be deleted.* for a folder).

### The SSH Keys & Known Hosts window

- ***SSH Keys:*** each private key in the folder, with *Name*, *Type* (*Ed25519*, *RSA*, *ECDSA*, *DSA*, *Ed25519 (FIDO2)*, *ECDSA (FIDO2)*), *Passphrase* (*Yes*/*No*), *Fingerprint* (`SHA256:...`, from its `.pub` file, or *(no .pub)*) and *Comment*. Files named `config`, `known_hosts`, `known_hosts.old`, `authorized_keys` and `*.pub`, and files that don't look like private keys, aren't listed.
  - ***Generate...*** opens *Generate SSH Key* (below).
  - ***Import...*** (*Import SSH private key*) copies a private key into the folder under its own file name, with owner-only permissions. A `.pub` beside it is copied too; without one, for a key with no passphrase, the `.pub` is made with `ssh-keygen -y`.
  - ***Copy Public Key*** copies the selected key's `.pub` line to the clipboard (also a double-click on the key). Off when the key has no `.pub`.
  - ***Delete*** asks (*This removes the files from disk and cannot be undone.*, *No* the default), then deletes the key and its `.pub`.
- ***Known Hosts (~/.ssh/known_hosts):*** each entry's *Host* (with *(hashed)* for hashed entries, and `@cert-authority` or `@revoked` markers), *Type* and *Fingerprint*.
  - ***Remove Entry*** asks, then removes that one line, leaving comments and other entries as they were.
  - ***Refresh*** reads the folder and `known_hosts` again.
- The status line says how many keys and known hosts there are, or what was just done. *Close* closes the window.

**Generate SSH Key:**

| Field | What it is |
|---|---|
| *Type* | *Ed25519 (recommended)*, *RSA (4096-bit)*, *ECDSA (256-bit)*, *Ed25519 FIDO2 (hardware key)*, *ECDSA FIDO2 (hardware key)*. |
| *File name* | Starts as `id_ed25519`, `id_rsa`, `id_ecdsa`, `id_ed25519_sk` or `id_ecdsa_sk` for the type, with `_2`, `_3` and so on when taken. Follows the type until you change it. |
| *Comment* | Optional, up to 256 characters. |
| *Passphrase* / *Confirm* | Both the same; blank for a key without one. |

*Generate* runs `ssh-keygen` and gives the private key owner-only permissions. Refused names and their messages: empty (*Enter a file name for the key.*), over 120 characters, starting with `-`, `.` or a space or ending with `.` or a space, containing `..`, control characters or `/ \ : * ? " < > |`, ending in `.pub` (*Give the private key's name, without ".pub".*), `config`, `known_hosts` or `authorized_keys` (*That name is reserved by OpenSSH.*), and Windows' reserved names such as `con` or `com1` (*That name is reserved by Windows.*). A key or `.pub` of that name already there: *A key named "X" already exists.* Passphrases that differ: *The passphrases don't match.* A failure of `ssh-keygen` shows what it printed.

### The Diff PR with SSH Host & Upload Changed Files window

| Control | What it does |
|---|---|
| *SSH Host* | The host to compare with and upload to; production hosts end in *[PRODUCTION]*. |
| *Remote dir* | The folder on the host the repository's paths are relative to. Replaced by its full path after a comparison. |
| *Local repo* / *Browse...* | The local repository folder. |
| *PR Source* / its box / *File...* | Where the file list comes from (above). *File...* is on only for *File list on disk*. |
| *Compare exact SHA-256 on remote (via SSH, falls back to size/mtime)* | Hashes the files on both sides. On by default. |
| *Compare PR with SSH* | Runs the comparison. |
| The table | *File*, *PR*, *Diff Status*, *Local*, *Remote*, *Details*, with a tick box on each row. |
| *Select Changed Only* | Ticks the new and changed files, and unticks the rest. |
| *Upload Selected Changed* | Uploads the ticked new and changed files. |
| *Stop* | Cancels what is running. |
| *Close* | Closes the window, stopping anything running. |

Messages: *Select an SSH host first.*, *Choose an existing local repository folder.*, *Enter a pull request number/URL or a Git base branch.*, *The PR or Git reference cannot start with '-'.*, *The PR or Git reference cannot contain spaces or control characters.*, *The PR or Git reference contains an unsupported character.* (`;`, `|`, `&`, `$`, `<`, `>`, `"`, `'` or a backtick), *Choose a PR file list on disk.*, *Cannot derive an SFTP command for the selected SSH host.*, *No changed or new files are checked for upload.*, and in the status line *No SSH hosts configured. Add an SSH host first under SSH > Add a host...*, *gh pr view failed: ...*, *git diff failed: ...*, *No files were found in that PR / diff list.*, *Could not open the selected file list.*

## Commands and shortcuts

Command palette entries. Their ids, for `keybindings` in `settings.json`, start with `ssh.`. You can also do it under *Settings > Shortcuts*.

| Command | Id | Default shortcut | What it does |
|---|---|---|---|
| *SSH Hosts and Tunnels...* | `ssh.hosts` | none | Opens the *SSH Hosts and Tunnels* window. |
| *SSH Keys and Known Hosts...* | `ssh.keys` | none | Opens the keys window. |
| *Stop All SSH Tunnels* | `ssh.stopTunnels` | none | Stops every tunnel (*Stopped all tunnels*). |
| *Toggle Remote Files Sidebar (SFTP)* | `ssh.toggleFileSidebar` | `Ctrl+Shift+L` | Shows or hides the files sidebar. |
| *SSH: Diff PR with Host & Upload Changed Files...* | `ssh.prSync` | none | Opens the PR window. |

To give a command a shortcut, or take one away:

```jsonc
"keybindings": {
  "ssh.hosts": "ctrl+alt+h",
  "ssh.toggleFileSidebar": "none"
}
```

[Writing a shortcut](../keyboard-shortcuts.md#writing-a-shortcut-in-settingsjson) has the names of the keys.

Other plugins can ask this one for the action `upload` (plugin API 5): its payload is local paths, one a line, uploaded to the folder the sidebar shows for the SSH session in use. Find Files' *Upload to SFTP* uses it.

## Settings

The plugin's settings in `settings.json` are its hosts (in `hostLookup`), `tunnels` and `sshDirectory`. The hosts and tunnels are written by the *SSH Hosts and Tunnels* window; you can also edit them by hand, then choose *Reload settings.json* in the command palette. A host or tunnel that can't be used is skipped, and a banner shows the first reason (*Host X was skipped: ...*, *Tunnel X was skipped: ...*) when the plugin loads or the settings change.

### `hosts`

Saved hosts are in `hostLookup`, the list of computers that all plugins share. A computer's `name`, `host`, `production` and `timezone` are in its record, and the other fields below are under `ssh` in its `plugins`:

```jsonc
"hostLookup": [
  { "name": "Web", "host": "web.example.com", "production": true,
    "plugins": { "ssh": { "port": 2222, "user": "deploy" } } }
]
```

- For two entries on one computer, such as two ports or users, make `ssh` a list: `"ssh": [ {}, { "name": "Web 2", "port": 2222 } ]`. The second needs a `name` of its own.
- An entry can have its own `production` or `timezone`, which goes before the computer's.
- `"hiddenFrom": [ "ssh" ]` in the record hides the computer from SSH.
- Up to version 0.1.23 the hosts were in a list of SSH's own, `"hosts": [ { "name": ..., "host": ..., ... } ]`, with all the fields in each. Such a list is still read, and is moved into `hostLookup` when Termi-nous starts or the hosts are next saved. At the start, the settings are first copied to `settings.before-one-host-list-<date>-<time>.json` beside `settings.json`. An entry without an address stays where it is.

[The whole format](../../plugins/scanner/HELP.MD#the-host-lookup-list) is in the Network Scanner's help.

The fields:

| Field | Type | Default | Meaning |
|---|---|---|---|
| `name` | string | the `host` | Shown in menus and on sessions. Unique. |
| `host` | string | (required) | Host name or IP address. |
| `port` | number | `22` | SSH port, 1 to 65535. |
| `user` | string | none | User name (`-l`). |
| `identityFile` | string | none | Private key file (`-i`). |
| `jumpHost` | string | none | Hosts to go through first (`-J`), comma-separated. |
| `forwardAgent` | boolean | `false` | Agent forwarding (`-A`) for the session. |
| `passwordFrom` | string | none | Where the saved password is: `vault:<name>`, `cred:<name>`, or a password manager's entry (`op:`, `bw:`, `dashlane:`, `keeper:`, `keepass:<database>\|<entry path>`). |
| `production` | boolean | `false` | Production warning. |
| `timezone` | string | none | The host's timezone. |
| `options` | list of strings, or one string | none | Extra `-o` options, `Key=Value` each. A single string is split at spaces. Up to 32. |
| `protocol` | string | `"ssh"` | Only in an old `hosts` list: `"telnet"` entries, from before Telnet was a plugin, are moved to the Telnet plugin's hosts. Anything else but `"ssh"` is skipped. |

The rules are the same as in the *Add Host* box. A host is also skipped if its `options` aren't a list or a string, if an option isn't a string, or if its name is used twice.

### `tunnels`

| Field | Type | Default | Meaning |
|---|---|---|---|
| `name` | string | (required) | Unique name. |
| `host` | string | (required) | The `name` of a saved host. |
| `type` | string | `"local"` | `"local"`, `"remote"` or `"dynamic"`. |
| `bindAddress` | string | none | Address to listen on; `*` for all. Empty: loopback only. |
| `listenPort` | number | (required) | Port to listen on, 1 to 65535. |
| `targetHost` | string | `"localhost"` | Destination host (not for `dynamic`). |
| `targetPort` | number | (required except `dynamic`) | Destination port, 1 to 65535. |
| `autoStart` | boolean | `false` | Start when Termi-nous starts. |

### `sshDirectory`

A string: the folder the *SSH Keys & Known Hosts* window works in. Empty or missing: `%USERPROFILE%\.ssh`. It doesn't change where `ssh` itself looks, nor which `~/.ssh/config` the SSH tab reads.

### Example

```jsonc
"hostLookup": [
  { "name": "Web", "host": "web.example.com", "production": true, "timezone": "Europe/London",
    "plugins": {
      "ssh": { "port": 2222, "user": "deploy",
               "identityFile": "C:\\Users\\me\\.ssh\\id_ed25519", "jumpHost": "me@bastion.example.com",
               "passwordFrom": "vault:web",
               "options": ["ServerAliveInterval=30", "MACs=hmac-sha2-256-etm@openssh.com"] } } }
],
"tunnels": [
  { "name": "Database", "host": "Web", "type": "local", "listenPort": 15432, "targetHost": "db", "targetPort": 5432, "autoStart": true },
  { "name": "Proxy", "host": "Web", "type": "dynamic", "listenPort": 1080 },
  { "name": "Preview", "host": "Web", "type": "remote", "listenPort": 8080, "targetHost": "localhost", "targetPort": 3000 }
],
"sshDirectory": "D:\\keys\\.ssh"
```

Hosts and tunnels can also come from a shared connection book (*Import Connection Book from File...*, `"connectionBooks"`); they are checked by the same rules when loaded, so an option that would run a program here is refused from a book too.

### The SSH page in Settings

The plugin has its own *SSH* tab in the Settings dialog, described as *Saved SSH hosts, background port-forwarding tunnels, SSH keys, SFTP sidebar, and PR diff upload.*, with the note *Configure per-host Production warnings, remote timezones, jump hosts, and saved passwords from Manage Hosts.*

Rows:

- *Saved SSH hosts*: how many.
- *Host: name*: `user@host:port` for each, with `[PROD]` and the timezone in brackets when set.
- *~/.ssh/config hosts*: how many.
- *SSH tunnels*: how many.
- *Tunnel: name*: where it goes, and its state.
- *SSH keys folder*: the folder the keys window uses.

Buttons: *Manage Hosts & Tunnels...*, *Add Host...*, *Add Tunnel...*, *SSH Keys...* and *PR Diff & Upload...*.

## Files and programs

### Files it reads and writes

- **`settings.json`** (`%APPDATA%\Termi-nous`): the hosts (`hostLookup`, and an old `hosts`), `tunnels` and `sshDirectory`, read when the plugin loads and whenever settings change; the hosts and `tunnels` written by the *SSH Hosts and Tunnels* window.
- **`%USERPROFILE%\.ssh\config`**: read for its `Host` names when the plugin loads, and again every few seconds. Names with `*`, `?` or `!` (patterns) are left out. The files its `Include` lines name are read too (up to 64 files, 8 deep).
- **The keys folder** (`%USERPROFILE%\.ssh`, or `"sshDirectory"`): private keys and `.pub` files listed, generated, imported and deleted by the keys window; `known_hosts` read and, to remove an entry, rewritten through `known_hosts.tmp`.
- **`known_hosts`** is also added to by `ssh` itself when you accept a new host key.
- **Your Downloads folder**, or where you choose: files downloaded from the sidebar, written as `name.part` first.
- **`%TEMP%\Termi-nous drags\<process>-<n>`**: files dragged out of the sidebar, downloaded there as Explorer asks for them, and deleted when the drag is over.
- **The local repository folder** in the PR window: read and hashed, never written.

### Programs it runs

All without a window.

| What | Command line |
|---|---|
| A saved host's session | `ssh.exe -p <port> [-l <user>] [-i "<key>"] [-J <jump>] [-A] [-o SendEnv=TZ] [-o <option>...] -- <host>` |
| A `~/.ssh/config` host's session | `ssh.exe <alias>` |
| A tunnel | `ssh.exe -N -T -v -o ExitOnForwardFailure=yes -o ServerAliveInterval=15 -o ServerAliveCountMax=3 -o ConnectTimeout=20 -p <port> [-l <user>] [-i "<key>"] [-J <jump>] -o RemoteCommand=none [-o <option>...] -L\|-R\|-D <spec> -- <host>` |
| The sidebar, and the PR window's SFTP | The session's command with `-s -T -o ClearAllForwardings=yes -o ConnectTimeout=20 -o ServerAliveInterval=15 -o RemoteCommand=none -o RequestTTY=no` after `ssh.exe`, and `sftp` at the end |
| The PR window's hashes | `ssh.exe -o BatchMode=yes -T <the host's arguments> "sha256sum -- '<path>' ..."`, in batches of about 4,000 characters |
| A pull request's files | `gh pr view <PR> --json files`, in the local repository |
| A branch's files | `git diff --name-status <ref>...HEAD`, in the local repository |
| Generating a key | `ssh-keygen.exe -q -t <type> [-b 4096\|256] -C <comment> -f <path>`, with `-N ""` for no passphrase; a passphrase is asked for by `ssh-keygen` through `Termi-nous.exe` as its askpass (`SSH_ASKPASS_REQUIRE=force`) |
| A `.pub` for an imported key | `ssh-keygen.exe -y -f <path>` |
| Password prompts | `Termi-nous.exe` again, as `SSH_ASKPASS` (see [Security](#security)) |

A tunnel's forward is `[bind:]listenPort:target:targetPort` (`-L`, `-R`) or `[bind:]listenPort` (`-D`), with IPv6 addresses in brackets. The host's own options come after `RemoteCommand=none`, and `ssh` keeps the first value it is given, so a `RemoteCommand` meant for the terminal isn't run by tunnels or the sidebar. Tunnels don't use `-A`.

Tunnel and sidebar `ssh` processes get only the handles they need, and each runs in a Windows job object that ends it, and anything it starts, when the tunnel stops, the connection closes, or Termi-nous exits.

## Security

**What goes on `ssh`'s command line.** Host names, user names, key paths, jump hosts, tunnel addresses and options are checked so that nothing in them can become another argument: no spaces, quotes or control characters where they don't belong, nothing starting with `-`, and `--` before the host. The `json` fuzz target checks that every host the plugin accepts splits back into the same words with the host last.

**Refused SSH options.** `ProxyCommand`, `LocalCommand`, `PermitLocalCommand`, `KnownHostsCommand`, `PKCS11Provider`, `SecurityKeyProvider`, `Include`, `Match` and `Host` (in any case) are refused in the *Add Host* box and in `settings.json`. They run a program or load code on this computer, or read settings from elsewhere, and a shared connection book could otherwise run a program on everyone's computer. A host with one in `settings.json` is skipped with a warning and never started. Put them in `~/.ssh/config` if you need them.

**Passwords are never stored by the plugin.** `settings.json` holds only the name of a saved password (`"passwordFrom"`). A password typed into the askpass box goes straight to `ssh` on its standard input and is wiped from memory. Passwords filled from a saved entry are read only when you click *Fill from*.

**The askpass broker.** The askpass box is Termi-nous run again without plugins, so it can't read a password manager by itself. While the plugin is loaded, it keeps a hidden window (the broker) that answers for it. Each password manager reference handed to an `ssh` gets a random 128-bit token (from `BCryptGenRandom`), passed in `TERMINOUS_ASKPASS_BROKER`. The broker answers only a request carrying the token made for that very reference, only for password managers' entries, and only to a window of a process running the same `Termi-nous.exe`. A wrong token gets no answer at all. Tokens are forgotten when the plugin unloads. Secret Vault and Credential Manager entries are read by the askpass box itself.

**Environment for `ssh`.** Tunnels, the sidebar and the PR window set `SSH_ASKPASS` (Termi-nous), `SSH_ASKPASS_REQUIRE=force`, `TERMINOUS_ASKPASS`, `TERMINOUS_ASKPASS_TITLE`, `TERMINOUS_ASKPASS_CREDENTIAL` (the reference's name, not the password) and `TERMINOUS_ASKPASS_BROKER`, replacing any of those already in the environment.

**Host keys.** New host keys are never accepted silently: `ssh` asks, and the box shows its question and fingerprint. A key that isn't accepted, or has changed, stops a tunnel for good rather than retrying.

**Agent forwarding** is off by default, labelled *only to hosts you trust*, and used only by the terminal session, never by tunnels.

**Keys.** Generated and imported private keys get a protected access list that only your account can use, as OpenSSH expects. The passphrase for a new key never goes on `ssh-keygen`'s command line or in its environment, where other programs running as you could read it. `ssh-keygen` asks its askpass program for it, which is `Termi-nous.exe` run again: that asks the plugin, by a window message carrying a random one-time token, and the plugin answers only that token, from a copy of this same `Termi-nous.exe`, until `ssh-keygen` has ended. The plugin then wipes its copies. Deleting a key asks first, and removing a `known_hosts` entry touches only that line.

**The PR window.** PR numbers and refs are refused if they start with `-` or contain spaces, control characters, or any of `;`, `|`, `&`, `$`, `<`, `>`, `"`, `'` or a backtick. Paths in a file list are refused if absolute, on a drive, containing `..` or control characters, so nothing can be read or written outside the repository and *Remote dir*. Remote paths given to `sha256sum` are single-quoted. The hash check runs with `BatchMode=yes`, so it never asks for anything. Uploading to a production host asks first.

**The sidebar** asks before replacing files, before uploading folders and before deleting. It doesn't ask more for a production host; its header is red.

## Unloading

Unticking SSH in *Settings > Plugins* unloads it at once:

- Every tunnel's `ssh` is ended, with anything it started.
- The files sidebar is taken away and its connections end; a transfer in progress stops.
- The broker window closes, and its tokens are forgotten.
- The SSH tab, its menu, the commands, `Ctrl+Shift+L` and the Settings page go.
- SSH sessions already open in terminals keep running: Termi-nous runs them, not the plugin.

Ticking it again loads the settings again, and starts the tunnels marked *Start when Termi-nous starts*.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)). The *Help* button on an error, in the keys window and in the PR window opens the plugin's [help](../../plugins/ssh/HELP.MD) at the section about it.

| Message | What it means | What to do |
|---|---|---|
| *ssh.exe wasn't found. Install the OpenSSH client from Windows' optional features.* | A tunnel or the sidebar couldn't find `ssh.exe`. | Add the OpenSSH client (*OpenSSH Client in Optional Features...* in the SSH menu), or put `ssh.exe` on `PATH`. |
| *Couldn't start ssh-keygen.exe. Make sure Windows' OpenSSH Client is installed.* | The same, for the keys window. | As above. |
| *Couldn't start ssh: ...* | Windows refused to start `ssh`. | The reason follows; try again. |
| *The host's key wasn't accepted, or has changed since it was.* | `ssh` stopped at the host key: *No* in the box, or the key changed. | If the change is expected, remove the old entry in *SSH Keys & Known Hosts* and connect again. |
| *The server refused the login: the password or key wasn't accepted, or the login was cancelled.* | Wrong password, key not authorised, or *Cancel*. The tunnel stops. | Check the user, key or saved password, and start it again. |
| *Port N can't be used on this computer: another program has it, or it is reserved.* | The local port of a local or SOCKS tunnel is taken. | Choose another port, or stop the program using it. The tunnel keeps retrying. |
| *The server couldn't listen on port N: it may be in use, or not allowed.* | A remote tunnel's port on the server is taken or not allowed. | Choose another port, or check the server's `AllowTcpForwarding` / `GatewayPorts`. |
| *Tunnel X dropped. ... Trying again.* / *Tunnel X couldn't open. ... Trying again.* | The connection ended; it will be retried. | Usually nothing; it reconnects when it can. |
| *Host X was skipped: ...* / *Tunnel X was skipped: ...* | Something in `settings.json` can't be used. | Fix that entry; the reason is given. |
| *An SSH tunnel goes through X. ...* | In *All Hosts...*, you removed a host that a tunnel uses, or hid it from SSH. | Change or remove the tunnel first, in *SSH Hosts and Tunnels...*. |
| *The SSH hosts and tunnels couldn't be saved: ...* | `settings.json` couldn't be written. | Check the file isn't read-only or locked. |
| *The files sidebar shows the files of an SSH session's host. Switch to one to see them.* | The session in use isn't SSH. | Switch to an SSH session. |
| *This SSH session runs a command of its own, so its files can't be shown.* | The session's command has something after the host. | Open the host without a command. |
| *The server sent something that isn't SFTP.* / *The server didn't start SFTP.* | The SFTP subsystem isn't there, or the login prints text (a `.bashrc` echoing) into the channel. | Enable `Subsystem sftp` in `sshd_config`; keep login scripts quiet for non-interactive shells. |
| *The connection closed.* | `ssh` ended. If `ssh` said why, that is shown instead. | Refresh to connect again. |
| *path: there is no such file or folder.* / *path: permission denied.* | The server's answer. | Check the path and its permissions. |
| *Couldn't save X: it may be open in another program.* | The download couldn't replace the file. | Close it, and download again. |
| *Wait for the transfer to finish, then drag again.* | A drag out was started during a transfer. | Wait, or cancel the transfer. |
| *That is more than 10000 files and folders to drag. Use Download instead.* | The drag is too big. | Use *Download to...*. |
| *The connection is busy.* | A drag couldn't list what it holds within 30 seconds, or a PR comparison took over a minute or an upload over 5 minutes. | Use *Download to...* for big folders; split a large PR upload. |
| *The remote files sidebar is still connecting to X. Send them again once it shows a folder.* | *Upload to SFTP* before the sidebar was ready. | Wait for the folder to show, and send again. |
| *The active session isn't an SSH session. Switch to one, then send the files again.* | *Upload to SFTP* from a non-SSH session. | Switch to the SSH session. |
| *Cannot derive an SFTP command for the selected SSH host.* | The PR window couldn't make an SFTP command from the host. | Check the host in *SSH Hosts and Tunnels*. |
| *Remote dir* gives *no such file or folder* | The folder doesn't exist on the host. (`~` and `~/...` are taken from the login's own folder; `~user/...` isn't expanded.) | Type the full path. |
| All PR files show *Changed* by size or time, never *Identical (SHA-256 match)* | The hash check needs a login without questions (a key or the agent) and `sha256sum` on the host; otherwise it falls back to size and time. | Load your key into the agent, or accept the size/time comparison. |
| *Its window couldn't be made.* | The plugin failed to load. | Restart Termi-nous. |

## Limitations

- **Hosts from `~/.ssh/config`** are listed by name only, and can't carry tunnels or saved passwords. Host patterns (`*`, `?`, `!`) aren't listed, nor names starting with `-` or holding quotes or spaces.
- **Tunnels** go only through saved hosts, don't use agent forwarding, and ask for a password again each time they reconnect unless the key is in the agent.
- **The remote timezone's `TZ`** reaches the remote shell only if the server accepts it (`AcceptEnv TZ`); the clock in Termi-nous shows either way.
- **Images in a session:** Sixel and Kitty graphics don't get through Windows' pseudoconsole, so they don't show in SSH sessions. Images sent with iTerm2's `OSC 1337 File=` do.
- **The files sidebar** is mouse-only; it follows the shell only with OSC 7 or a `user@host: folder` title; it skips links in folders; it can't show sessions that run a command of their own; folders of more than 200,000 files and folders aren't copied whole.
- **The PR window:** `gh pr view --json files` gives no status, so a pull request's files all show as *Modified*, and files it deletes are looked for locally and show as *Missing locally*. Files deleted in a PR are never deleted on the host. A comparison must finish within 1 minute and an upload within 5. The window is modal.
- **Importing a key** keeps its file name, and is refused if a key of that name is already in the folder.
- **Not yet tested** (from [remaining_tests.MD](../../remaining_tests.MD)):
  - FIDO2 keys (`ed25519-sk`, `ecdsa-sk`) generated with a real security key.
  - Agent forwarding with an agent other than Windows' own (1Password's, Pageant's), and a jump host that asks for a password.
  - A real mouse drag from Explorer onto the sidebar (tested by posting the drop), and out of it.
  - Editing a host that other plugins have too, in the *SSH Hosts and Tunnels* window (unit-tested; listing and removing one are tested live).
  - A locked password manager asking for its master password over the askpass box, and 1Password, Bitwarden, Dashlane and Keeper entries for SSH.
- **The PR window** has unit tests for its parsing and comparison, but no live test.

## For developers

### Source files

| File | Job |
|---|---|
| [SshPlugin.cpp](../../plugins/ssh/SshPlugin.cpp) | The plugin's entry (`TnGetPlugin`): load and unload, the SSH section and its profiles, the section menu, commands, the Settings page (`GetSettingsTab` / `RunSettingsAction`), the `upload` action (`HandleAction`), and timers that poll tunnels (1 s) and the sidebar (200 ms). |
| [SshConfig.h](../../plugins/ssh/SshConfig.h), [SshConfig.cpp](../../plugins/ssh/SshConfig.cpp) | `Host` and `Tunnel`: validation (`ValidateHost`, `ValidateSshOption`, `ValidateTunnel`), reading and writing `settings.json` (`LoadSshSettings`, `HostsToJson`, `TunnelToJson`), the session and tunnel command lines (`HostCommandLine`, `TunnelCommandLine`), and `~/.ssh/config` names (`SshConfigHosts`). |
| [SshDialog.h](../../plugins/ssh/SshDialog.h), [SshDialog.cpp](../../plugins/ssh/SshDialog.cpp) | The *SSH Hosts and Tunnels* window and its *Add/Edit Host* and *Add/Edit Tunnel* boxes. |
| [Tunnels.h](../../plugins/ssh/Tunnels.h), [Tunnels.cpp](../../plugins/ssh/Tunnels.cpp) | `TunnelManager`: each tunnel's hidden `ssh` in a job object, a thread reading its `-v` log, states, retry delays (`RetryDelayMs`) and banner news. |
| [SshCommon.h](../../plugins/ssh/SshCommon.h), [SshCommon.cpp](../../plugins/ssh/SshCommon.cpp) | `ClassifySshLine` (what a line of `ssh -v` means, and the user's message), and `AskPassEnvironment`. |
| [AskPassBroker.h](../../plugins/ssh/AskPassBroker.h), [AskPassBroker.cpp](../../plugins/ssh/AskPassBroker.cpp) | The broker window that reads password managers' entries for the askpass box. The box itself is `RunAskPass` in [../../src/SettingsDialog.cpp](../../src/SettingsDialog.cpp), started from [../../src/main.cpp](../../src/main.cpp); the message ids are in [../../src/SecretVault.h](../../src/SecretVault.h). |
| [Sftp.h](../../plugins/ssh/Sftp.h), [Sftp.cpp](../../plugins/ssh/Sftp.cpp) | An SFTP version 3 client (16 requests of 32 KB in flight), whole-folder copies, `SftpConnection` (an `ssh -s ... sftp` process and a worker thread), `SftpCommandLine` and `RemoteFolderFromTerminal`. |
| [SftpDrag.h](../../plugins/ssh/SftpDrag.h), [SftpDrag.cpp](../../plugins/ssh/SftpDrag.cpp) | Dragging out of the sidebar as virtual files (`CollectDragItems`, `CreateRemoteDataObject`). |
| [FilesPanel.h](../../plugins/ssh/FilesPanel.h), [FilesPanel.cpp](../../plugins/ssh/FilesPanel.cpp) | The files sidebar: a Direct2D child window given to the host with `SetSidePanel`, one browser per SFTP command line, the menus, uploads and downloads, and `UploadToActive`. |
| [SshKeys.h](../../plugins/ssh/SshKeys.h), [SshKeys.cpp](../../plugins/ssh/SshKeys.cpp) | Key listing, SHA-256 fingerprints, passphrase detection, `ssh-keygen` command lines, import with owner-only ACLs, and `known_hosts` parsing and line removal. |
| [SshKeysDialog.h](../../plugins/ssh/SshKeysDialog.h), [SshKeysDialog.cpp](../../plugins/ssh/SshKeysDialog.cpp) | The *SSH Keys & Known Hosts* window and *Generate SSH Key*. |
| [PrSync.h](../../plugins/ssh/PrSync.h), [PrSync.cpp](../../plugins/ssh/PrSync.cpp) | PR file lists (`gh` JSON, GitHub REST JSON, `git diff --name-status`, plain lists), path normalisation, SHA-256, `sha256sum` output, and the comparison (`ComputePrSshDiff`). |
| [PrSyncDialog.h](../../plugins/ssh/PrSyncDialog.h), [PrSyncDialog.cpp](../../plugins/ssh/PrSyncDialog.cpp) | The PR window, running `gh`, `git` and `ssh` on a worker thread. |
| [ssh.vcxproj](../../plugins/ssh/ssh.vcxproj) | The Visual Studio project for `ssh.dll`. |

In the CMake build, the parts without windows (`SshConfig`, `Tunnels`, `SshCommon`, `Sftp`, `SftpDrag`, `SshKeys`, `PrSync`) are the static library `tn_ssh`, which the tests link; `plugin_ssh` adds the windows and builds `ssh.dll`.

### Tests

**Unit tests** in [../../tests/core_tests.cpp](../../tests/core_tests.cpp):

- `TestHosts` and `TestHostSshOptions`: host validation, jump hosts, refused and allowed options, typing options, saving and loading, telnet entries kept, the session command line.
- `TestTunnels`: tunnel validation, descriptions, command lines (without `-A`, with `RemoteCommand=none` first), `ssh -v` log lines (`ClassifySshLine`) and retry delays.
- `TestTunnelLaunch`: a real `ssh.exe` tunnel to a closed port, which must retry or fail with `ssh`'s reason.
- `TestSftp`: SFTP packets, the client against a fake server (listing, transfers, folders, errors, cancelling), drag items, `SftpCommandLine` and `RemoteFolderFromTerminal`.
- `TestSftpLive`: the client against a real server, when `TN_SFTP_TEST` holds an `ssh` command.
- `TestSshKeys`: fingerprints, Base64, key parsing, name rules, `ssh-keygen` quoting, `known_hosts`; real `ssh-keygen` generation, import and deletion in temporary folders.
- `TestPrSshSync`: path normalisation, PR source checks, every file list format, `sha256sum` output, remote paths and the comparison.
- `TestProductionAndRemoteTimezones`: a host's production flag and timezone, and `-o SendEnv=TZ` only with a timezone.
- `TestHostLookup` and `TestHostRecords`: hosts moved from the old `hosts` list to `hostLookup`, saved by a plugin's window, and tunnels following a renamed host.

**Fuzz targets** in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h), run by `robustness_tests`: `json` (SSH hosts, tunnels and options in `settings.json`, and each accepted host's command line), `sftp` (server replies), `ssh-files` (`known_hosts`, public and private keys), `ssh-config` (`~/.ssh/config`) and `pr-sync` (file lists, `sha256sum` output, paths and refs).

**Live tests** in [../../tests](../../tests), run against the running program. [How to run them](../development.md#live-tests) is in the development notes. `live_ssh_options_test.py`, `live_jump_test.py` and `live_ssh_sidebar_tunnel_test.py` use a test `sshd` in WSL's Ubuntu ([wsl_test_servers.sh](../../tests/wsl_test_servers.sh)). `live_ssh_password_test.py`, `live_ssh_manager_password_test.py` and `live_ssh_flood_test.py` run a small server with paramiko (in `out\pydeps`), and the first two of these need KeePassXC.

- [live_ssh_options_test.py](../../tests/live_ssh_options_test.py): the *Add Host* box refusing `ProxyCommand` and saving allowed options; a session's `ssh.exe` getting each option; a host with `ProxyCommand` in `settings.json` never started.
- [live_jump_test.py](../../tests/live_jump_test.py): *Jump via* and agent forwarding on a session, two logins seen by the server.
- [live_ssh_password_test.py](../../tests/live_ssh_password_test.py): a password login in a session, and the sidebar signing in by *Fill from* a KeePass entry.
- [live_ssh_manager_password_test.py](../../tests/live_ssh_manager_password_test.py): an autostart tunnel signing in with a KeePass entry through the broker, and a made-up token getting nothing.
- [live_askpass_saved_test.py](../../tests/live_askpass_saved_test.py): the askpass box's *Fill from vault:...* and *Choose saved...*, and no *Fill from* for a passphrase.
- [live_ssh_keys_test.py](../../tests/live_ssh_keys_test.py): the keys window with a temporary `sshDirectory`: generating, copying, removing a `known_hosts` entry and deleting a key.
- [live_ssh_flood_test.py](../../tests/live_ssh_flood_test.py): `python tests\live_ssh_flood_test.py [rounds]`. A local server floods every shell, and a duplicated SSH pane is closed while connecting, as the flood begins and after seconds of it. Each pane's `ssh.exe` must end, the server must see it go, and Termi-nous's GDI objects, USER objects, kernel handles and windows must not grow.
- [live_everything_upload_test.py](../../tests/live_everything_upload_test.py): *Upload to SFTP* from Everything Search through the `upload` action.
- [live_timezones_test.py](../../tests/live_timezones_test.py) and [live_connection_book_test.py](../../tests/live_connection_book_test.py) also cover the host box's *Timezone* list and SSH hosts from connection books. [live_all_hosts_test.py](../../tests/live_all_hosts_test.py) covers an old `hosts` list moved to `hostLookup`, and [live_assistant_keys_ssh_test.py](../../tests/live_assistant_keys_ssh_test.py) the AI Assistant's keys in an SSH session (needs Docker).
- [live_ssh_sidebar_tunnel_test.py](../../tests/live_ssh_sidebar_tunnel_test.py): a host's own options on its tunnel and in the sidebar, files dropped on the sidebar, the Output Inspector taking its place and giving it back, and Windows' SSH agent forwarded; in the light theme.
- [live_ssh_config_test.py](../../tests/live_ssh_config_test.py): hosts added to `~/.ssh/config`, and to a file it includes, listed within a few seconds.

The askpass box with both OpenSSH clients, and unloading and loading the plugin, were tested in the running program without a script of their own; `progress.MD` (kept locally, not in the repository) says what was checked.

What has been tested by hand, and how, is in `progress.MD` (kept locally, not in the repository); what hasn't is in [../../remaining_tests.MD](../../remaining_tests.MD).

## License

Copyright © 2026 Luke Boland. The SSH plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/ssh/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [FTP](ftp.md): files on servers without SSH
- [Telnet](telnet.md): equipment without SSH
- [VNC](vnc.md): and [Remote Desktop](rdp.md), which can go through a tunnel
- [Network Scanner](scanner.md): finds computers on the network and adds them here
- [Password Managers](vault.md): signs in with a password from your password manager
- [Output Inspector](inspector.md): shares the sidebar's place
- [Everything Search](everything.md): sends found files to the sidebar
- [The host lookup list](../../plugins/scanner/HELP.MD#the-host-lookup-list): computers that several plugins share
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
