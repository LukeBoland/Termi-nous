# Git Bash: help

How to use each part of the Git Bash plugin, and what it is good for. The [reference](../../docs/plugins/gitbash.md) has the full details.

## What it's good for

- Bash and its tools (`grep`, `sed`, `awk`, `ssh`) on Windows files, without WSL.
- Projects whose scripts and Git hooks expect bash.
- Bash as administrator, for files under `Program Files` or `C:\Windows`.

For Linux programs and package managers, use a WSL session.

## How to use each function

| To do this | Do this |
|---|---|
| Open Git Bash | Open the *Git Bash* tab's menu and choose *+ New Git Bash*. |
| Open it as administrator | `Ctrl+Shift+G`, or *New Git Bash as Administrator* in the command palette. The session is marked **ADMIN**. |
| Drop a file on it | The path is typed as bash writes it, `/c/work/file.txt`, in quotes if it needs them. |
| Find a newly installed Git | *Rescan Git Bash* on the plugin's Settings page. |

## Settings

The plugin has none in `settings.json`. Git for Windows must be where its installer puts it:

| Correct | Incorrect | What then |
|---|---|---|
| `C:\Program Files\Git` | | Found, and can run as administrator. |
| `%LOCALAPPDATA%\Programs\Git` | | Found. It can't run as administrator, as any program of yours could change it. |
| | `D:\Git`, `C:\Program Files (x86)\Git`, Scoop's folder | Not found. Add it as a profile in `settings.json`, below. |

```json
"profiles": [ { "name": "Git Bash (D:)", "commandLine": "\"D:\\Git\\bin\\bash.exe\" --login -i" } ]
```

Use `bin\bash.exe` and not `git-bash.exe`, which opens a window of its own. Settings for bash itself go in `~/.bashrc`.

To change the shortcut, put `"keybindings": { "gitbash.admin": "ctrl+alt+g" }` in `settings.json`, then *Reload settings.json*. You can also do it under **Settings > Shortcuts**. The name is `gitbash.admin`, not `admin`.

## Paths in Git Bash

| Correct | Incorrect | Why |
|---|---|---|
| `cd /c/work` | `cd C:\work` | Bash drops the `\`. |
| `cd "/c/Program Files"` | `cd /c/Program Files` | A space ends the word. |
| `MSYS_NO_PATHCONV=1 docker run -v /data:/data ...` | the same without it | Git Bash turns `/data` into a Windows path before the program sees it. |

## If something goes wrong

| What you see | What to do |
|---|---|
| *Git for Windows is not installed* | Install it from <https://git-scm.com/>, or add your copy as a profile. |
| No *(Administrator)* row | Git is installed for you only. Install it for everyone. |
| The administrator session doesn't open | Windows' question was answered *No*, or your account isn't an administrator. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
