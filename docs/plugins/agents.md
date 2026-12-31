# AI Agents

The AI Agents plugin adds the *AI Agents* tab. It lists the AI coding agents and terminal harnesses installed on your PC, in Windows or inside WSL, and starts each one in a project folder you choose when it opens. It also lists the local models that [Ollama](https://ollama.com/) and [llama.cpp](https://github.com/ggml-org/llama.cpp) have, so you can chat with them in a terminal, offline, and it starts llama.cpp's server for a model, which the AI Assistant finds by itself. You can change the command line of anything it lists, add flags of your own, and add agents it doesn't know.

This plugin starts agents. Letting an agent control Termi-nous itself (open tabs, run commands, change settings) is part of the program, not of this plugin: see [Letting AI agents control Termi-nous](../ai-agents.md).

New to it? Its [help](../../plugins/agents/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is the plugin `agents.dll`, listed as *AI Agents* in **Settings > Plugins**. It adds the *AI Agents* tab (purple), rows at the end of that tab's menu, four commands in the command palette, a page of its own in Settings, and the `aiAgents` key in `settings.json`.

## Requirements

- Termi-nous with `agents.dll` in its `plugins` folder, loaded (ticked in **Settings > Plugins**).
- At least one agent or model installed. With none, the tab says *No AI agents found*.
- For agents inside WSL: WSL with at least one distribution, and `bash` in it.
- For local models: Ollama (`ollama.exe`), or llama.cpp (`llama-cli.exe` and/or `llama-server.exe`), and at least one model downloaded.
- For *current* in the folder choice: a shell that tells Termi-nous its folder (shell integration, OSC 7 or OSC 9;9). Without it, the session's folder isn't offered.

## Using it

### The agents it knows

| Agent | Program it looks for | Id (in `settings.json`) |
|---|---|---|
| Claude Code | `claude` | `claude` |
| Codex CLI | `codex` | `codex` |
| Gemini CLI | `gemini` | `gemini` |
| Antigravity CLI | `agy` | `antigravity` |
| GitHub Copilot CLI | `copilot` | `copilot` |
| Aider | `aider` | `aider` |
| OpenCode | `opencode` | `opencode` |
| Hermes | `hermes` | `hermes` |
| OpenClaw | `openclaw` | `openclaw` |
| Goose | `goose` | `goose` |
| OpenHands | `openhands` | `openhands` |
| Crush | `crush` | `crush` |
| Amp | `amp` | `amp` |
| Kimi CLI | `kimi` | `kimi` |
| Qwen Code | `qwen` | `qwen` |
| DeepSeek | `deepseek` | `deepseek` |
| OmniRoute | `omniroute` | `omniroute` |

Each has its own colour in the tab's menu.

OmniRoute isn't a chat agent but an AI router: plain `omniroute` starts its server (`omniroute serve`), which keeps running in the session and serves its dashboard and an OpenAI-compatible endpoint, by default at `http://localhost:20128`, and opens the dashboard in your browser. Close the session, or run `omniroute stop`, to stop it. Its command line can be changed like the others', such as to `omniroute serve --no-open` (no browser) or `omniroute serve --port 20129`.

### Where agents are found in Windows

For each agent, the plugin looks for `<program>.exe`, then `<program>.cmd`, then `<program>.bat`, in each of these folders in turn, and takes the first that can run:

1. The folders on the `PATH` Termi-nous started with.
2. The folders on your user `PATH` and the system `PATH` as the registry holds them now. So an agent installed while Termi-nous runs (winget's portable packages, such as Antigravity CLI, go on the user `PATH`) is found without restarting Termi-nous.
3. Folders installers use, even when they aren't on the `PATH` yet: `%USERPROFILE%\.local\bin`, `%APPDATA%\npm`, `%USERPROFILE%\.bun\bin`, `%LOCALAPPDATA%\Microsoft\WinGet\Links`, `%USERPROFILE%\.cargo\bin` and `%LOCALAPPDATA%\agy\bin` (Antigravity CLI's own installer).

The plugin looks again every time the tab's menu opens, and when settings change. If what it finds has changed, the menu is updated a moment later.

### Broken installs

Before it offers an agent, the plugin checks that it can start:

- **An `.exe`** must be a real 32-bit or 64-bit Windows program (x64, x86, ARM64 or ARM). App Execution Aliases (the zero-size links in `WindowsApps` and winget's `Links`) are accepted. A text file named `.exe` (an npm placeholder left when its postinstall script didn't run), a 16-bit or DOS program, or a Linux program is refused.
- **A `.cmd` or `.bat` launcher** (as npm installs) is read, and each `.exe` it names by a full path (or by `%dp0%` / `%~dp0`, the launcher's own folder) is checked the same way. `cmd.exe`, `node.exe`, `powershell.exe` and `pwsh.exe` aren't checked. A target that doesn't exist is ignored, as it may be another branch of the launcher.

If the plugin finds the agent's program but none of the copies can run, the menu shows *<name> (broken install)* with a *fix* badge instead of offering to start it. Choosing it shows a banner with the file and the reason, such as:

> OpenClaw cannot start: C:\Users\me\AppData\Roaming\npm\openclaw.exe — Invalid executable stub (openclaw: postinstall did not run). Reinstall the agent or run its postinstall script.

The reasons are *Not found*, *Not a valid 32/64-bit Windows executable*, or *Invalid executable stub (...)* with the first line of the text that was there. Once you fix it, the next time the menu opens it offers the agent again.

### Agents inside WSL

Looking inside WSL starts each distribution, which can take a while, so the plugin only does it when you ask: *Look for agents in WSL* in the tab's menu, *Look for AI Agents in WSL* in the command palette, or *Scan WSL Agents* on the plugin's Settings page.

- It takes the distributions registered for your Windows account, leaving out Docker Desktop's (`docker-desktop...`).
- In each one it runs a login shell (`bash -lic`) that checks for each known agent's program with `command -v`. A program found under `/mnt/...` is a Windows install seen through WSL, and isn't counted.
- Each distribution has 60 seconds to answer. While it looks, the menu row reads *Looking for agents in WSL...*.
- When it has finished, a banner says how many it found, such as *Found 2 AI agents in WSL*, or *No AI agents were found in WSL*, and names the first distribution that didn't answer.

What it finds is saved in `settings.json` (`aiAgents.wsl`), so it is listed again after a restart without looking again. A distribution where nothing was found is removed from that list. One that didn't answer keeps what was found there before. Each agent found is listed as *<name> (<distribution>)*, such as *Claude Code (Ubuntu)*, and runs in a login shell, so whatever sets up its `PATH` (nvm, `~/.local/bin`) has run.

### Starting an agent

Choose an agent in the *AI Agents* tab. Termi-nous asks where to start it:

- ***In <folder>*** marked *current*: the folder of the session you are in, when it is known and is a folder Windows can open. A WSL session's Linux folder is offered through `\\wsl.localhost`.
- ***In <folder>*** marked *recent*: folders you started agents in before, latest first (up to 8).
- ***In <folder>*** marked *home*: your user folder (`%USERPROFILE%`).
- ***Choose a folder...***: a folder box titled *Start the agent in*.

A folder is offered only once, and only if it still exists. The folder you choose goes to the top of the recent list, which is saved at once. The session is named after the agent and the folder, such as *Claude Code - shop*.

### Local models

**Ollama.** If `ollama.exe` is found (on the `PATH`, in the folders above, or in `%LOCALAPPDATA%\Programs\Ollama`), the plugin lists each model Ollama has downloaded, such as *qwen2.5:0.5b (Ollama)*. It reads Ollama's manifest files (in `OLLAMA_MODELS`, or `%USERPROFILE%\.ollama\models`, under `manifests` and `manifests-v2`), so Ollama's server needn't be running. A model from Ollama's own library is shown by its short name (`qwen2.5:0.5b`), someone else's with their name (`someone/coder:7b`), and one from another registry with its host (`hf.co/org/repo:Q4_K_M`). A name with characters a model's name can't have is left out. Opening one runs `ollama run <model>`. With Ollama installed and no models, the menu shows *Ollama: no models yet*, which explains how to fetch one (`ollama pull` and a model's name).

**llama.cpp.** If `llama-cli.exe` or `llama-server.exe` is found (on the `PATH`, in the folders above, or in `C:\llama.cpp`, `%USERPROFILE%\llama.cpp` or `%LOCALAPPDATA%\llama.cpp`, or their `bin`, `build\bin\Release` or `build\bin` folders), the plugin looks for `.gguf` model files in:

1. `LLAMA_CACHE`, if set;
2. `%LOCALAPPDATA%\llama.cpp`;
3. `HF_HUB_CACHE`, if set, and `HF_HOME\hub`, if `HF_HOME` is set;
4. `%USERPROFILE%\.cache\huggingface\hub` (where `llama-cli -hf` puts them);
5. a `models` folder beside llama.cpp's programs;
6. `%USERPROFILE%\models`.

It looks up to six folders down, doesn't follow links to folders, and looks at no more than 20,000 entries in each place. A model split in parts (`name-00001-of-00003.gguf`) is offered once, by its first part; vision projectors (any file with `mmproj` in its name) are left out; and a model found in several places (or snapshots) is offered once. Each model gets:

- ***<model> (llama.cpp)***, a chat: `llama-cli -m "<file>"`, if `llama-cli.exe` was found;
- ***<model> (llama.cpp server)***: `llama-server -m "<file>" --host 127.0.0.1 --port 8080`, if `llama-server.exe` was found. The AI Assistant tries port 8080 by itself.

llama.cpp sizes the model's context, and how much of the model goes on the GPU, to fit the memory free. To set them yourself, add flags in [Command lines and flags](#command-lines-and-flags), such as `-c 16384`.

With llama.cpp installed and no models found, the menu shows *llama.cpp: no models found*, which says where models are looked for.

Models don't ask for a folder: they open at once.

### Command lines and flags

*Command lines and flags...* (in the tab's menu, the command palette and the Settings page) shows what each entry runs and lets you change it. See [the window](#command-lines-and-flags-window) below. You can:

- **Add flags to every entry of a kind:** one agent (all its copies, in Windows and in each WSL distribution), all of Ollama's models, all of llama.cpp's chats, all of llama.cpp's servers, or one agent you added. Flags go at the end of each command line, inside the quotes of the `cmd` or `bash` that starts an agent from a `.cmd` launcher or in WSL. llama.cpp takes the last of an option given twice, so `--port 9000` in the servers' flags overrides `--port 8080` (the AI Assistant then needs `http://127.0.0.1:9000` as its server's address).
- **Add extra flags to one entry alone:** added after its kind's flags, so model-specific flags (such as `--chat-template-file` or a different `--port`) apply only to that model while keeping Termi-nous's default command line and any group flags.
- **Give one entry a command line of its own,** which replaces its default and all flags above.

What each entry runs by default, with `<flags>` where the flags go:

| Entry | Command line |
|---|---|
| An agent's `.exe` | `"C:\...\claude.exe" <flags>` |
| An agent's `.cmd` or `.bat` | `cmd.exe /d /s /c ""C:\...\claude.cmd" <flags>"` |
| An agent in WSL | `wsl.exe -d Ubuntu -- bash -lic "exec claude <flags>"` |
| An Ollama model | `"C:\...\ollama.exe" run qwen2.5:0.5b <flags>` |
| A llama.cpp chat | `"C:\...\llama-cli.exe" -m "C:\...\model.gguf" <flags>` |
| A llama.cpp server | `"C:\...\llama-server.exe" -m "C:\...\model.gguf" --host 127.0.0.1 --port 8080 <flags>` |
| An agent you added | `"C:\...\mytool.exe" <options> <flags>` (a script through `cmd.exe /d /s /c` as above) |

Line breaks and tabs in flags become spaces, and spaces at either end are dropped. Changes apply to sessions opened from then on.

### Agents you add

*Add an agent...* (in the tab's menu, the command palette and the Settings page) puts an agent Termi-nous doesn't know in the tab. You give:

- **Name:** as shown in the tab.
- **Program:** its path, or its name if it is on the `PATH`. It can be a program (`.exe`, `.com`) or a script (`.cmd`, `.bat`, run through `cmd`). `%VARIABLES%` in the path are expanded when it runs. A name without an extension is tried as it is, then with `.exe`, `.com`, `.cmd` and `.bat`. A name without a folder is looked for in the same folders as the known agents. For a program inside WSL, give `wsl.exe` and options such as `-d Ubuntu -- bash -lic mytool`.
- **Options:** given to it each time it starts. Its flags from *Command lines and flags...* go after them.
- **Ask for a project folder to start it in:** on (the default), it asks for a folder like the other agents; off, it opens at once.

It is listed in the tab with a wrench icon. If its program can't be found, it is still kept, and the menu shows *<name> (program not found)* with a *fix* badge until the program is there. Choosing that row shows a banner such as *My Tool can't start: It isn't on the PATH: mytool. Change its program in Your agents...*.

*Your agents...* (in the tab's menu once you have added one, and always in the command palette and on the Settings page) lists the agents you added, to add, change or remove. Removing one also removes its flags and its own command line.

## Windows and dialogs

### Command lines and flags window

Title: *AI Agents: Command Lines*. Before it opens, the plugin looks for what is installed again.

- **List** (*Name*, *Command line*): every agent and model found, with the command line it runs now. Agents with broken installs and agents you added whose program is missing aren't listed. The first row is chosen when the window opens. With nothing installed, the window says *No agents or models are installed.* and its boxes are disabled.
- ***Flags for every one of <kind>, added to each command line:*** (`Alt+F`): the flags for the chosen entry's kind, such as *Claude Code*, *Ollama models*, *llama.cpp chats*, *llama.cpp servers*, or an added agent's name. Wraps and scrolls; pasted line breaks become spaces. Changing them updates every row of that kind in the list as you type.
- ***Extra flags for <name> only, added after the group's flags:*** (`Alt+E`): flags added only to the chosen entry, after its kind's flags (so they can override a group flag without detaching the entry from its default command line). Also wraps and scrolls, with pasted line breaks turned into spaces. Disabled for custom agents (which already have their own group box above).
- ***Command line for <name> (edit only to replace the whole command line):*** (`Alt+C`): the command line the chosen entry runs. The box wraps and scrolls, so you can read a long command line to its end, and select and copy any part of it. Change it only to give the entry a static command line of its own; while a custom command line is active, both flags boxes above are disabled and the labels and status line warn that flags are ignored for this entry. If you empty it, or make it the same as the default, the entry has no command line of its own and follows its flags again.
- ***Use default*** (`Alt+D`): enabled when the chosen entry has a custom command line; drops it and restores the default command line with its flags.
- A note: changes apply to sessions opened from now on, and a llama.cpp server on another port than 8080 needs its address in the AI Assistant's settings.
- ***OK*** saves to `settings.json` and updates the tab. `Enter` presses *OK*, even in the command line box (a line break pasted there becomes a space). ***Cancel*** (or `Esc`) leaves everything as it was.

### Add an agent and change an agent

Title: *AI Agents: Add an Agent*, or *AI Agents: Change <name>* when opened from *Your agents...*.

- ***Name:*** (`Alt+N`).
- ***Program:*** (`Alt+P`) and ***Browse...*** (`Alt+B`), which opens a file box titled *Choose the agent's program*, showing *Programs and scripts (\*.exe, \*.com, \*.cmd, \*.bat)* or *All files*.
- ***Options:*** (`Alt+O`).
- A line explaining the program and options.
- ***Ask for a project folder to start it in*** (`Alt+A`), ticked for a new agent.
- ***It runs:***: a read-only box showing the command line it will run, updated as you type, with the agent's flags if it has any. If the program can't be found it says why instead: *There is no such program: <path>*, *It isn't on the PATH: <name>*, or *It isn't a Windows program it can run (<reason>): <path>*. You can select and scroll the text.
- ***OK*** checks what you typed. If something is wrong, a message box says what (see [Troubleshooting](#troubleshooting)), and the box with the problem gets the keyboard, its text selected. ***Cancel*** closes without saving.

Before checking, spaces at the ends of the name and program are dropped, quotes around the program's path are removed, and line breaks in the options become spaces.

After adding an agent from the menu, palette or Settings page, a banner says *<name> is in the AI Agents tab.*, or *<name> was added, but its program can't be found: <why>.*

### Your agents

Title: *AI Agents: Your Agents*.

- **List** (*Name*, *Program*, *Options*). Double-click a row to change it.
- ***Add...*** (`Alt+A`): the add window.
- ***Change...*** (`Alt+C`): the change window for the chosen agent.
- ***Remove*** (`Alt+R`): removes the chosen agent at once, without asking. Nothing is saved until *OK*.
- ***OK*** saves the list and updates the tab. ***Cancel*** forgets every change made in the window.

### Folder box

*Choose a folder...* opens Windows' folder box, titled *Start the agent in*. Cancelling it starts nothing.

## Commands and shortcuts

None of these has a default shortcut. Give one a shortcut in `keybindings` in `settings.json`, by its action id, or under **Settings > Shortcuts**.

| Command palette | Action id | Tab menu | Settings page button |
|---|---|---|---|
| *Look for AI Agents in WSL* | `agents.scanWsl` | *Look for agents in WSL* | *Scan WSL Agents* |
| *AI Agents: Command Lines and Flags...* | `agents.editCommandLines` | *Command lines and flags...* | *Command Lines and Flags...* |
| *AI Agents: Add an Agent...* | `agents.addAgent` | *Add an agent...* | *Add an Agent...* |
| *AI Agents: Your Agents...* | `agents.yourAgents` | *Your agents...* (once you have added one) | *Your Agents...* |
| | | | *Rescan Windows Agents* |

The tab's menu also has, at its end, a row for each broken install or missing program, *Ollama: no models yet* and *llama.cpp: no models found* when they apply. The rows to start agents and models (*New ...*) come from Termi-nous itself, as in every tab.

## Settings

### `aiAgents` in settings.json

The plugin writes this key itself when you choose a folder, finish looking in WSL, or press *OK* in its windows. You can also edit it by hand, then use *Reload settings.json* in the command palette. When the plugin saves, it writes its own fields again and keeps anything else under `aiAgents` as it was.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `recentFolders` | array of strings | `[]` | Folders agents were started in, latest first, at most 8. Offered as *recent*. |
| `wsl` | object | `{}` | By WSL distribution name, the ids of the agents found there (such as `"Ubuntu": ["claude"]`). Ids that aren't [known agents](#the-agents-it-knows) are ignored. Written by *Look for agents in WSL*. |
| `flags` | object | absent | Flags added to each command line of a kind, by key: an agent's id (such as `claude`), `ollama`, `llamacpp` (chats), `llamacpp-server`, or `custom:` and an added agent's id. Empty values are ignored. |
| `entryFlags` | object | absent | Extra flags added to one entry alone, after its kind's flags, by entry id (same keys as `commandLines`). Empty values are ignored. |
| `commandLines` | object | absent | Whole command lines of entries' own, by entry id: `native:<agent id>`, `wsl:<distribution>:<agent id>`, `custom:<id>`, `ollama:<model>`, `llamacpp:<model, lower case>` or `llamacpp-server:<model, lower case>`. Replaces the default and all flags. Empty values are ignored. |
| `custom` | array of objects | absent | The agents you added (below). |

Each object in `custom`:

| Field | Type | Default | Meaning |
|---|---|---|---|
| `id` | string | made from the name | Its id, kept when it is renamed: 1 to 40 of `a`–`z`, `0`–`9` and `-`. A missing, invalid or repeated id is replaced by one made from the name (its letters and digits, lower case, joined by `-`, at most 32 characters, with `-2`, `-3`... if taken). |
| `name` | string | required | As shown. 1 to 64 characters, no control characters, not the same (in any case) as another added agent's or a known agent's name. |
| `path` | string | required | The program's path or its name on the `PATH`. Up to 1024 characters, no quotes or control characters. With an extension, it must be `.exe`, `.com`, `.cmd` or `.bat`. |
| `options` | string | `""` | Given to it each time, before any flags. Up to 4096 characters. Written only when not empty. |
| `projectFolder` | boolean | `true` | Whether it asks for a project folder. Written only when `false`. |

An entry in `custom` that breaks these rules is left out of the tab, and kept in `settings.json` as it is for you to put right. Until then the tab's menu shows it as *<name> (not read from settings.json)*; choosing that says what is wrong.

Example (made-up paths):

```json
"aiAgents": {
  "recentFolders": ["C:\\src\\shop", "C:\\Users\\me"],
  "wsl": { "Ubuntu": ["claude", "codex"] },
  "flags": {
    "claude": "--model opus",
    "llamacpp-server": "-c 16384 --jinja",
    "custom:my-tool": "--verbose"
  },
  "commandLines": {
    "ollama:qwen2.5:0.5b": "\"C:\\Users\\me\\AppData\\Local\\Programs\\Ollama\\ollama.exe\" run qwen2.5:0.5b --verbose"
  },
  "custom": [
    { "id": "my-tool", "name": "My Tool", "path": "C:\\Tools\\mytool.exe", "options": "--alpha 1" },
    { "id": "lab-agent", "name": "Lab agent", "path": "wsl.exe", "options": "-d Ubuntu -- bash -lic mytool", "projectFolder": false }
  ]
}
```

### Its page in Settings

**Settings > AI Agents** shows:

| Row | What it shows |
|---|---|
| *Detected agents* | How many agents are in the tab: those found in Windows and WSL, and those you added (not models). |
| *Agent: <name>* | One row per entry, agents and models alike, with the command line it runs. |
| *Broken: <name>* | One row per broken install or missing program: its path, then why. |
| *Agents you added* | How many are in `custom`. |
| *Ollama* | *N models*, or *not found*. |
| *llama.cpp* | *N models*, or *not found*. |
| *WSL distributions with agents* | How many distributions agents were found in (`aiAgents.wsl`). |
| *Recent project folders* | How many folders are in the recent list. |

Buttons: *Rescan Windows Agents* (looks in Windows again and updates the tab), *Scan WSL Agents*, *Command Lines and Flags...*, *Add an Agent...* and *Your Agents...*. The windows open over the Settings dialog.

## Files and programs

**Read:**

- `settings.json`, its `aiAgents` key (through Termi-nous).
- The `Path` value of `HKEY_CURRENT_USER\Environment` and of `HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Session Manager\Environment`.
- `HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Lxss`, for the WSL distributions' names.
- The start of each agent `.exe` it finds (its first 4 KB, and the PE header if that is further on), and the first 8 KB of each `.cmd` or `.bat` launcher.
- The names of the files under Ollama's `manifests` and `manifests-v2` folders (up to four folders down, 5,000 entries each), and of the `.gguf` files in the places listed under [Local models](#local-models). It reads only names, not the models.
- Environment variables: `PATH`, `USERPROFILE`, `APPDATA`, `LOCALAPPDATA`, `OLLAMA_MODELS`, `LLAMA_CACHE`, `HF_HUB_CACHE` and `HF_HOME`.

**Written:** only `settings.json`'s `aiAgents` key.

**Programs run:**

- `wsl.exe -d <distribution> -- bash -lic '<check>'` for each distribution, when you ask it to look in WSL, without a window. The check runs `command -v` for each known agent's program and prints the ones found. Each has 60 seconds. They run in a Windows job object, so they are ended if the plugin is unloaded.
- The agent or model's command line, in a new terminal session, when you open an entry. Termi-nous starts it; the plugin only supplies the command line and folder.

## Security

- **No secrets.** The plugin holds no passwords or keys. Agents sign in with their own saved sign-ins.
- **Only real programs are offered.** An agent's `.exe` must be a valid 32- or 64-bit Windows program before it is listed, so a placeholder or a 16-bit program never starts (which once made Windows ask about 16-bit support).
- **Quoting.** Program and model paths are put in quotes. WSL distribution names (from Windows' list or `aiAgents.wsl`) are used only if they consist of letters, digits, `.`, `_` and `-`. Ollama model names are taken only if they consist of letters, digits, `.`, `_` and `-` (and don't start with `.` or `-`), so a file name can't add anything to the command line. Quotes in the flags of an agent in WSL are kept, as in `--name "a b"`. Scripts run through `cmd.exe /d`, which skips cmd's AutoRun commands.
- **WSL results.** Only known agent ids are taken from what WSL prints and from `aiAgents.wsl`, and a Windows program seen through `/mnt` isn't counted.
- **Agents you add** are checked: no quotes or control characters in the path, only `.exe`, `.com`, `.cmd` or `.bat`, no control characters in the name or options, and length limits.
- **Your command lines are run as you wrote them.** `commandLines`, `flags` and `options` are put on the command line without changes, and the WSL distribution names in `aiAgents.wsl` aren't quoted. Treat `settings.json` like a script: anyone who can change it can change what runs when you open an entry.
- The plugin doesn't run anything when it loads or when the menu opens except to look at files; WSL is only started when you ask.

## Unloading

Untick *AI Agents* in **Settings > Plugins** to unload it. Its tab, menu rows, commands and Settings page go. Sessions it started (agents and models) keep running.

While it is looking in WSL, it refuses to unload, and Termi-nous says: *Couldn't unload AI Agents. It is still looking for agents in WSL. Try again when it has finished.* If it is unloaded anyway (when Termi-nous exits), the `wsl.exe` processes are ended and the look is abandoned.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| Message or sign | What it means | What to do |
|---|---|---|
| *No AI agents found* in the tab | Nothing known was found, and you haven't added an agent. | Install an agent, check it is on your `PATH` or in one of the [folders above](#where-agents-are-found-in-windows), then open the menu again. For WSL, choose *Look for agents in WSL*. |
| *<name> (broken install)*, and *<name> cannot start: <path> — <reason>. Reinstall the agent or run its postinstall script.* | The program is there but can't run: an npm placeholder, not a 32/64-bit Windows program, or a launcher pointing at one. | Reinstall the agent (for npm, `npm install -g <package>` again), or run its postinstall script. |
| *<name> (program not found)*, and *<name> can't start: <why>: <path>. Change its program in Your agents...* | An agent you added whose program isn't there. *<why>* is *There is no such program*, *It isn't on the PATH*, or *It isn't a Windows program it can run (...)*. | Fix the path in *Your agents...*, or install the program. |
| *Ollama: no models yet* | `ollama.exe` was found, but no model manifests. | In a terminal, `ollama pull llama3.2` (or another model's name). It shows up the next time the menu opens. |
| *llama.cpp: no models found* | llama.cpp's programs were found, but no `.gguf` files in the places looked in. | Download one with `llama-cli -hf <repo>`, or put the file in a `models` folder beside llama.cpp or in `%USERPROFILE%\models`. |
| *No WSL distributions are installed.* | No distributions are registered for your account (Docker Desktop's don't count). | Install one (`wsl --install`). |
| *Looking for AI agents in N WSL distributions...* | It has started looking. | Wait for the result banner. |
| *Found N AI agents in WSL* / *No AI agents were found in WSL* | The result. *; <distribution> didn't answer* is added if one failed or took over 60 seconds. | For one that didn't answer, start it once in a terminal, then look again. |
| *The AI agents' settings couldn't be saved: <error>* | `settings.json` couldn't be written. | Check the file isn't read-only or open in a program that locks it. |
| *Give the agent a name.* | The name is empty. | Type a name. |
| *The name is too long (64 characters at most).* | | Shorten it. |
| *The name can't have control characters.* | | Remove them. |
| *There is already an agent named <name>.* | Another agent you added has that name (in any case). | Choose another name. |
| *<name> is the name of an agent Termi-nous finds itself.* | The name is a known agent's, such as *Claude Code*. | Choose another name. |
| *Give the program's path, or its name if it is on the PATH.* | The program is empty. | Type it or use *Browse...*. |
| *The path is too long.* | Over 1024 characters. | |
| *The path can't have quotes or control characters in it.* | Quotes are only allowed around the whole path (they are removed). | Remove the quotes inside it. |
| *It has to be a program (.exe or .com) or a script (.cmd or .bat).* | The file has another extension, such as `.ps1`. | Use a launcher it can run. For a PowerShell script, give `powershell.exe` or `pwsh.exe` as the program and `-File <script>` as options. |
| *The options are too long.* / *The options can't have control characters.* | Over 4096 characters, or control characters. | |
| *Couldn't unload AI Agents. It is still looking for agents in WSL...* | Unloading was asked for during a WSL look. | Wait for it to finish. |
| An agent you just installed isn't listed | It is in a folder the plugin doesn't look in. | Put its folder on your `PATH` (the plugin reads the registry's `PATH`, so a restart isn't needed), or add it with *Add an agent...*. |
| A llama.cpp server starts but the AI Assistant doesn't find it | Its port isn't 8080. | Put `http://127.0.0.1:<port>` as the server's address in the AI Assistant's settings. |

## Limitations

- Agents are found in Windows by the program names in the table above only; for anything else use *Add an agent...*.
- Agents inside WSL are found only when you ask, and only in `bash` login shells. Ollama and llama.cpp inside WSL aren't looked for.
- A `.cmd` launcher whose target `.exe` is missing is offered as a working agent, because a missing target is taken to be another branch of the launcher (seen with Hermes). Starting it then fails in the terminal.
- On the Settings page, *Broken:* rows put the path before the reason, so the reason is cut off unless the column is widened.
- llama.cpp's server is always given port 8080 unless you change its flags or command line. Two servers at once on the default port will clash.
- *Remove* in *Your agents...* doesn't ask first (*Cancel* undoes it).
- Model folders are looked through up to a limit (5,000 entries for Ollama's manifests, 20,000 per place for `.gguf` files), so a model in a very large folder may be missed.

**Not yet tested** (from [remaining_tests.MD](../../remaining_tests.MD)):

- An agent given a prompt and working through it; *Choose a folder...*; the recent folder remembered across restarts; the VS Code Copilot shim.
- An agent installed inside WSL, found by *Look for agents in WSL* and started in a folder from there.
- A WSL session's folder offered through `\\wsl.localhost`, and a Windows agent starting there.
- Antigravity CLI's sign-in and a prompt, installed by its own installer (`%LOCALAPPDATA%\agy\bin`) rather than winget, and in WSL.
- The real Ollama: its models listed and `ollama run` from the real `ollama.exe` (tested with a stand-in, [tests/fake_ollama.cpp](../../tests/fake_ollama.cpp)); Ollama inside WSL.
- In *Command lines and flags*: flags for a WSL agent, and a command line of its own for a llama.cpp chat or server (unit-tested; live only for Ollama's models).
- Agents you add: *Browse...* in the file box; one that asks for a project folder, opened from the tab and started in the folder chosen; `wsl.exe` as the program; the *(program not found)* row and its banner.
- The input box of Claude Code, Gemini CLI and Codex through the text sizes (a stand-in agent passed).

## For developers

### Source files

| File | Its job |
|---|---|
| [AgentsPlugin.cpp](../../plugins/agents/AgentsPlugin.cpp) | The plugin: `TnGetPlugin`, finding agents in Windows (`SearchFolders`, `Discover`), WSL (`Distros`, `ScanWsl` on a thread, `ScanFinished` back on the window's thread through a `plugin::Mailbox`), Ollama (`DiscoverOllama`) and llama.cpp (`DiscoverLlamaCpp`), agents you added (`ResolveCustomAgent`, `CustomParts`), settings (`ReadSettings`, `SaveSettings`), the tab's profiles, menu rows, folder variants, palette commands, Settings page and unloading. |
| [Agents.h](../../plugins/agents/Agents.h), [Agents.cpp](../../plugins/agents/Agents.cpp) | The parts that don't need Windows, so tests can call them: the known agents (`KnownAgents`, `FindAgent`), the WSL check command and parsing what it prints (`WslProbeCommand`, `ParseProbe`), PE header checks (`IsValidWindowsPe`), placeholder text (`StubHint`), launcher targets (`ExtractCmdTargetExes`), model names (`OllamaModelName`, `IsChatGguf`, `GgufModelName`), flags and command lines (`CleanFlags`, `ComposeCommandLine`), and agents you add (`CustomAgent`, `CheckCustomAgent`, `NewCustomAgentId`, `IsCustomAgentId`, `IsRunnableFile`). |
| [AgentFiles.cpp](../../plugins/agents/AgentFiles.cpp) | Checking files on disk: `CheckPeExecutable` (App Execution Aliases, large DOS stubs) and `ValidateAgentCandidate` (an `.exe`, or a `.cmd`/`.bat` launcher's targets). |
| [CommandLinesDialog.h](../../plugins/agents/CommandLinesDialog.h), [CommandLinesDialog.cpp](../../plugins/agents/CommandLinesDialog.cpp) | The *AI Agents: Command Lines* window (`EditCommandLines`). |
| [CustomAgentsDialog.h](../../plugins/agents/CustomAgentsDialog.h), [CustomAgentsDialog.cpp](../../plugins/agents/CustomAgentsDialog.cpp) | The add/change window (`EditCustomAgent`) and *AI Agents: Your Agents* (`ManageCustomAgents`). |
| [../FolderKit.h](../../plugins/FolderKit.h), [../FolderKit.cpp](../../plugins/FolderKit.cpp) | Shared with other plugins: a terminal's folder as a Windows folder (`WindowsFolder`, `DistroOf`) and the recent list (`Remember`, 8 at most). |
| [agents.vcxproj](../../plugins/agents/agents.vcxproj) | The Visual Studio project (also built by CMake). Links `ole32`, `shell32`, `advapi32`, `comctl32` and `comdlg32`. |

Plugin facts: id `agents`, section *AI Agents* (colour `0x7C3AED`). Entries are profiles of kind `local` or `wsl`. Those that start in a folder have `TN_PROFILE_CHOOSE_VARIANT | TN_PROFILE_VARIANT_IS_FOLDER`; the variant chosen is the folder, and `?choose` opens the folder box. The menu is rebuilt with `Discover()` each time it opens, and a change is posted (`kAgentsChanged`) rather than reported from inside the host's menu building.

### Tests

Unit tests in [../../tests/core_tests.cpp](../../tests/core_tests.cpp):

- `TestAgents`: the 17 known agents, the WSL check command and `ParseProbe`, and related cases.
- `TestAgentStubsEdges`: `IsValidWindowsPe` at its edges in exact-size buffers, `StubHint`, and `ExtractCmdTargetExes` (`%dp0%`/`%~dp0`, UNC, duplicates, the hosts left out).
- `TestAgentFiles`: `CheckPeExecutable` and `ValidateAgentCandidate` on real files in a temporary folder.
- `TestCustomAgents`: tidying, every refusal in `CheckCustomAgent`, ids from names, and command lines with options before flags.
- `TestLocalModelNames`: Ollama manifest paths to model names (and names that could inject a command refused), `.gguf` chat models (split parts and `mmproj` left out), `CleanFlags` and `ComposeCommandLine`.
- `TestAgentTerminalFeatures`: terminal features agents use (synchronized output, focus reports and others), in Termi-nous's terminal rather than this plugin.

Contract and robustness tests:

- [../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp): loads and unloads the plugin with junk input like every plugin; `TestAgentsBroken` checks the *broken:* rows, their labels and banners against a text-stub `openclaw.exe` and a `hermes.cmd` pointing at a 16-bit program.
- [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h): the `agent-stubs` target (`IsValidWindowsPe`, `StubHint`, `ExtractCmdTargetExes`), run by `robustness_tests` and libFuzzer.

Live tests, run against the program (see [../../tests/live_harness.py](../../tests/live_harness.py)):

- [../../tests/live_agents_broken_test.py](../../tests/live_agents_broken_test.py): broken installs in the menu, their banners, and the rows going once fixed.
- [../../tests/live_custom_agents_test.py](../../tests/live_custom_agents_test.py): `add`, `manage` and `run`, with stand-ins (a program in a folder with a space, and a `.cmd` on the `PATH`).
- [../../tests/live_local_models_test.py](../../tests/live_local_models_test.py): `ollama` (a stand-in [fake_ollama.cpp](../../tests/fake_ollama.cpp) with made-up manifests, and the *Command lines and flags* window), `webpage`, `server` and `chat` with a real llama.cpp model.
- [../../tests/live_omniroute_test.py](../../tests/live_omniroute_test.py): the real OmniRoute, its server started with the flags `serve --no-open`, and stopped when its session closes.
- [../../tests/live_plugins_reload_test.py](../../tests/live_plugins_reload_test.py): the plugin unloaded and loaded again, and refused while looking in WSL.
- [../../tests/live_cursor_focus_test.py](../../tests/live_cursor_focus_test.py) and [../../tests/live_visual_test.py](../../tests/live_visual_test.py): how Termi-nous draws agents' own cursors and input boxes (with [fake_agent.ps1](../../tests/fake_agent.ps1)); these test the terminal, not the plugin.

After changing the code, run `graphify update .` to keep the knowledge graph current.

## License

Copyright © 2026 Luke Boland. The AI Agents plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/agents/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [AI Assistant](assistant.md): a chat beside the terminal, which can use the same local models
- [Output Inspector](inspector.md): reads the Markdown agents print
- [Git Bash](gitbash.md): the shell some agents need on Windows
- [Letting AI agents control Termi-nous](../ai-agents.md): for an agent to work in your tabs, wherever it runs on this PC
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
