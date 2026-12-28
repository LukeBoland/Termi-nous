# Termi-nous: help

This is what the *Help* button opens for errors from Termi-nous itself. Each plugin has a help file of its own. The [readme](readme.MD) introduces Termi-nous and lists the rest of its documentation.

## If something goes wrong

- *Help on the Last Error*, in the command palette (`Ctrl+Shift+P`), opens the help for the last banner that said something went wrong.
- *Open Error Log*, in the command palette, opens `%APPDATA%\Termi-nous\errors.log`. Each line has the time (UTC), what was being done and why it failed. Anything that looks like a secret is masked.
- After an unexpected error, Termi-nous carries on. If it keeps happening, restart Termi-nous, and turn off the plugin the log names under *Settings > Plugins*.
- If Termi-nous can't make its window, update the graphics driver or restart Windows.

## Settings that can't be read or saved

Termi-nous and its plugins keep their settings in `%APPDATA%\Termi-nous\settings.json`.

| What you see | What to do |
|---|---|
| The settings can't be read | Another program may have the file open, or it isn't valid JSON. The message says where. Termi-nous uses its defaults meanwhile and leaves the file as it is. |
| The settings can't be saved | Close the program that has the file open. Check that the file isn't read-only and that the disk has room. |
| *This isn't valid JSON*, *Write a number from ...* | What you wrote under *More Settings* can't be used, so nothing was saved. Correct it, or press *Default*. |
| *... was changed somewhere else* | A plugin's window or another program saved that setting while Settings was open. Copy what you wrote, choose *Cancel* and open Settings again. |
| *Invalid tabBarMonitor*, *Invalid globalHotkey* and the like | That one setting is wrong. The others are used. See the values below. |
| *Profile ... inherits unknown profile* | `inherits` must be the name of another profile, spelled the same. |
| *The trigger pattern ... isn't a valid regular expression* | Correct the pattern, such as a bracket that is never closed. It is left out until then. |

| Setting | Correct | Incorrect |
|---|---|---|
| Any text | `"dark"` | `dark` (no quotation marks) |
| Folders and files | `"C:\\Tools"` or `"C:/Tools"` | `"C:\Tools"` (one `\` begins an escape) |
| On and off | `true`, `false` | `"true"`, `yes` |
| `tabBarMonitor` | `"focused"`, `"pointer"`, `"terminal"` | `"left"` |
| `globalHotkey` | `"ctrl+shift+space"`, `"none"` | `"ctrl+shift+spacebar key"` |

Comments and a comma after the last item are fine. After editing the file, choose *Reload settings.json* in the command palette.

## Keyboard shortcuts

- **A shortcut is refused in Settings:** letters and numbers need `Ctrl`, `Alt` or the Windows key held with them, and so does any shortcut that works in every program. The keys that switch tabs must be `F1` to `F12` with something held.
- **Shortcut conflict:** two actions have the same keys. Change one under *Settings > Shortcuts*, or give it `"none"` in `keybindings`. A plugin's command isn't listed there: change it in `keybindings`, by its [name](docs/keyboard-shortcuts.md#every-command-and-its-name).
- **Some shortcuts are unavailable:** Windows didn't let Termi-nous listen for keys. Restart Termi-nous. Security software can also block this.

## Sessions that don't start

| What you see | What to do |
|---|---|
| The program can't be found | Check `commandline` in the profile: the full path, in quotation marks if it has spaces. |
| *Windows couldn't start installing WSL* | Run `wsl --install` yourself in an administrator terminal, and read what it says. |
| The folder can't be used | Check `startingDirectory`. The folder may have been renamed, or its drive may not be connected. |
| *The ... plugin isn't loaded* | Tick it under *Settings > Plugins*. |
| A detached window can't be opened | Close some windows and try again. The session stays in the panel. |

## Opening files, folders and links

*Windows couldn't open ...* means that no program is set for that kind of file, or that the file has gone. Choose a program for it in Windows' *Settings > Apps > Default apps*, then try again.

## Find Files

| What you see | What to do |
|---|---|
| *The search failed* | Windows Search may be off. Start the *Windows Search* service, or install Everything and use its plugin. |
| Nothing matches | Windows Search only knows folders it indexes. Add the folder in Windows' *Settings > Privacy & security > Searching Windows*. |
| *Upload to SFTP* is refused | Switch to an SSH session first, and wait until its files sidebar shows a folder. |

## Named workspaces

A workspace's name can have up to 80 characters and no quotation marks. It must have at least one session. `--workspace` on the command line takes the name as you saved it.

## Files that can't be written

Recordings, exported text, colour schemes and named workspaces are files you can choose the place of, or that Termi-nous keeps in `%APPDATA%\Termi-nous`.

- Choose a folder that you may write to. `C:\Program Files` isn't one.
- Check that the disk has room and that no other program has the file open.
- Recordings go to `logDirectory` in `settings.json`. The folder must be one that can be made.

## Shared connection books

| What you see | What to do |
|---|---|
| *Connection book not found* | Check the path in `connectionBooks`. A network drive must be connected. `%USERPROFILE%` and the like may be used. |
| The book can't be read | It must be valid JSON, with the same keys as `settings.json` (`hosts`, `tunnels`, `rdpHosts` and so on). |
| An entry wasn't added | You already have one of that name, which is kept. Use `"overwrite": true` for that book to replace it. |
| *... came with a shared connection book* | A command from a book is about to run for the first time, or the book has changed it. Read it, and choose *Yes* only if you want it to run. |

## Icon packs, colour schemes and pictures

- **An icon pack** is a JSON object with a `"name"` and at least one icon, or a list of such objects.
- **Windows Terminal's settings** must be valid JSON to be imported. Open them in Windows Terminal and correct what it complains of.
- **A background picture** must be a file Windows can show, such as PNG or JPEG.

## All your hosts in one window

*All Hosts...* in the command palette shows and edits every host. See [how it works](docs/remote.md#all-your-hosts-in-one-window).

| What you see | What to do |
|---|---|
| The name or address is taken | Each computer is there once. Edit that one instead, or clear *Find* to see it. |
| The address is refused | Give the address alone, such as `192.168.1.20` or `nas.lan`, without `https://`, a port or spaces. |
| The port is refused | Use a number from 1 to 65535. |
| An SSH tunnel uses the host | Change or remove the tunnel first, in *SSH Hosts and Tunnels...*. |
| A host is missing in a plugin | *Edit...* it, and tick that plugin under *Plugins that can see this host*. |
| Hosts are gone after going back to version 0.1.23 or earlier | It can't read the one list. Update again, or put back `settings.before-one-host-list-...json`, which is next to `settings.json`. |

## Secret Vault and saved passwords

| What you see | What to do |
|---|---|
| The name is refused | Use a short name without control characters or `*`, such as `openai_key`. |
| There is already a credential of that name | Use another name, or select that one and choose *Edit...*. |
| A password or name has to be changed | Select it in *Credentials and Secret Vault...* and choose *Edit...*. A new name is also put wherever Termi-nous uses the old one. |
| The name can't be changed | Another program saved it and looks for that name, or you are choosing a password for a host: rename it in *Credentials and Secret Vault...* then. |
| *Edit...* and *Delete...* are grey | The entry is a password manager's. Change it there. |
| The value is too large | Windows keeps at most 2560 bytes. Keep a longer secret, such as a key file, in a file instead. |
| A saved password can't be read | It was deleted or renamed. Choose it again in the host's editor, under *Password from*. |
| There are no saved passwords | Choose *Add...* in the same window. |
| A password manager's entry can't be read | Unlock the password manager and try again. See the help of the Password Managers plugin. |

## Settings in a git repository

*Upload Settings to a Git Repository...* and *Restore Settings from a Git Repository...*, in the command palette, copy the settings files you tick to a repository and back, with the git on this PC. See [how it works](docs/settings.md#settings-in-a-git-repository), with [moving to another computer](docs/settings.md#moving-to-another-computer) and [undoing a restore](docs/settings.md#undoing-a-restore).

| What you see | What to do |
|---|---|
| Git isn't installed | Install [Git for Windows](https://git-scm.com/download/win), then try again. |
| The address is refused | Use `https://example.com/you/settings.git`, `ssh://git@example.com/you/settings.git`, `git@example.com:you/settings.git` or a full path such as `C:\Backup\settings.git`. Leave out user names and passwords in an `https://` address: git signs in by itself. |
| There seems to be a secret | The message names each setting, such as `profiles[2].environment.API_KEY` (the first profile is 0), and its line. Put the secret in the Secret Vault, and `"vault:<name>"` in its place. Look through the comments too. |
| Git doesn't know who you are | Every commit has a name and an e-mail address. Set them with the two `git config` commands shown. |
| *Authentication failed*, *Permission denied* or *Host key verification failed* | Run `git ls-remote` with the address in a terminal, and sign in or accept the server's key there. Then try again. An SSH key with a passphrase must be added to the SSH agent first (`ssh-add`). |
| The repository isn't found | Check the address, and that you may see it. Make a new repository on the server first: Termi-nous doesn't. |
| There is no branch or folder of that name | Correct it. For the repository's default branch, leave the branch empty. |
| It is a link, or something else that isn't a folder or file | That name is taken in the repository. Choose another folder. |
| *refusing to update checked out branch* | The folder is a working copy. Use a bare repository (`git init --bare`). |
| Git took too long | It is stopped after five minutes. Check the connection, and whether git's sign-in window is waiting behind another. |
| None of the ticked files is there | Check the folder and the branch, and that the files were uploaded. |
| A file in the repository isn't valid JSON, is too large, or isn't what Termi-nous writes | Nothing was changed. Correct the file in the repository, or upload it again. |
| A file can't be copied or replaced | Close the program that has it open, such as an editor, and try again. The files are as they were, unless the message says otherwise and names the copies. |
| Passwords that aren't saved on this computer | They are never in the repository. Add each `vault:` and `cred:` name with *Credentials and Secret Vault...*. |

## AI agents

*AI Agent Access...* in the command palette lets AI agents on this PC ask to control Termi-nous, shows those that are connected, and disconnects them.

- **"AI agents can't connect":** another copy of Termi-nous, or another program, has the connection they use. Close it, then turn access off and on again.
- **An agent says that access is off:** turn it on there. The agent must run on this PC, under the same Windows account.
- **The code's window is black or missing:** it is kept out of screen sharing and remote control. Read it on the PC itself.
- **The code doesn't work:** it lasts two minutes and three tries. Ask the agent to start again, after 30 seconds.
- **The *Allow* buttons do nothing:** only a real mouse, keyboard or touch can allow something, not an on-screen keyboard or a program that clicks for you.

## Updates

| What you see | What to do |
|---|---|
| Updates can't be checked for or downloaded | Check the internet connection, and that a proxy or firewall lets Termi-nous reach `github.com`. |
| The installer has changed, or doesn't match | It was deleted, not run. Choose *Check for Updates...* to download it again. |
| The installer doesn't start | Windows has to give permission. Accept its prompt, or run the installer from the release's page on GitHub. |

## Plugins

| What you see | What to do |
|---|---|
| A plugin isn't loaded, or can't be | It may be made for another version of Termi-nous, or damaged. Install Termi-nous again, or get a newer version of the plugin. |
| A plugin can't be unloaded | It is still working, such as a file transfer. Wait for it or stop it, then try again. |
| A plugin had an unexpected error | Termi-nous carries on without it. Untick and tick it under *Settings > Plugins* to start it again. |

## Starting with Windows, and Explorer's menu

*Start Termi-nous when I sign in to Windows* and *Open in Termi-nous* are entries in your own part of the Windows registry. If they can't be changed, a policy or security software is stopping it. On a work computer, ask whoever manages it. Task Manager's *Startup apps* page can also turn starting off.
