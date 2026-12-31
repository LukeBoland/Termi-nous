# AI Assistant

The AI Assistant plugin (`assistant.dll`) adds a chat panel along the right of the terminal. In it you talk to Claude (Anthropic), Gemini (Google) or a local model served on your own computer or network (Ollama, LM Studio, Foundry Local, llama.cpp's `llama-server`, or another server that speaks OpenAI's chat completions API). The assistant knows which kind of session is active and its folder, and can be shown the session's output, with secrets masked first.

New to it? Its [help](../../plugins/assistant/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It can also turn a description into one command and type it at the prompt for you to run, explain the last command's output, and, in a session you grant it, run commands and press keys in interactive programs itself: each one shown to you and approved before it runs, and written to a log. It appears as a side panel, in the command palette (commands starting with *AI*), and as its own tab in the Settings dialog.

## Requirements

- **Windows** with Termi-nous and `assistant.dll` in its `plugins` folder, ticked under **Settings > Plugins**.
- **For Claude:** an Anthropic API key, entered in the assistant's settings or set as `ANTHROPIC_API_KEY`.
- **For Gemini:** a Google AI API key, entered in the settings or set as `GEMINI_API_KEY` (or `GOOGLE_API_KEY`). Gemini's free tier includes its Flash models, not Pro.
- **For a local model:** a server running with at least one model loaded. No key is needed unless the server asks for one.
  - **Ollama:** listens on `http://127.0.0.1:11434`. `ollama pull llama3.2` (or another name) fetches a model.
  - **LM Studio:** turn on its server under *Developer*; it listens on `http://127.0.0.1:1234`.
  - **Foundry Local** (Microsoft's runtime for ONNX Runtime models): run `python tools\foundry_local_server.py` from the Termi-nous source (Python 3.11 or later, and `pip install foundry-local-sdk`). It listens on `http://127.0.0.1:5272`. Give it a model's alias (default `qwen2.5-0.5b`), `--gpu` for a GPU or NPU variant, `--list` to see the catalog, or `--url` to listen elsewhere. See [The Foundry Local server script](#the-foundry-local-server-script).
  - **llama.cpp:** a model's server started from the [AI Agents](agents.md#local-models) tab, or `llama-server` yourself; it listens on `http://127.0.0.1:9931` by default (`8080` in older versions).
- **Network access** to `api.anthropic.com` or `generativelanguage.googleapis.com` over HTTPS for Claude and Gemini. Windows' proxy settings are used for these.
- **Running commands** works best in a shell that marks its prompts (shell integration); without it, the assistant goes by the screen instead (see [Commands the assistant runs](#commands-the-assistant-runs)).

## Using it

### Opening and closing the panel

Press `Ctrl+Shift+X`, or choose *AI Assistant* in the command palette. The panel opens beside the terminal, 42% of the window's width at most 560 pixels (at 100% scaling), and the keyboard goes to its question box. Press `Ctrl+Shift+X` again while the panel has the keyboard, click **✕**, or press `Esc` in the panel to close it; the keyboard goes back to the terminal. Closing the panel keeps the chat: open it again and it is still there.

**Each terminal has its own chat.** The panel belongs to the terminal (the tab or pane) it was opened in, and shows only while that terminal is the active one. Go to another terminal and the panel goes away, or shows that terminal's own chat if one was opened there. Each chat keeps its conversation, its granted session, its question box (what is typed but not sent) and whether its panel is open or closed. An answer or a command under way in one terminal's chat goes on while you work in another. If it needs your approval meanwhile (a command to run, keys to press), a banner says so, naming the session, and the question comes when you go back to that terminal. A chat is forgotten when its terminal closes. Opening the panel needs a terminal: with none open, a banner says *The AI Assistant opens beside a terminal: open one first.*

The panel follows Termi-nous's theme (dark, light or high contrast) and the monitor's scaling, and redraws the chat when either changes.

### Asking a question

Type in the box at the bottom (its hint reads *Ask about your terminal work (Enter sends, Shift+Enter for a new line)*) and press `Enter` or click *Send*. `Shift+Enter` starts a new line.

- **The answer streams in** as it is written, shown as Markdown: headings, **bold**, *italic*, ~~struck-out~~ text, `code`, bullet and numbered lists, quotes, code blocks, rules and tables. Web links (`http://` and `https://`) are underlined and open in your browser when clicked. While an answer arrives, the chat follows its end, unless you have scrolled up to read; then it stays where you are. You can select and copy text in the chat.
- **The status line** under the box says *Waiting for the answer...* while you wait, then the model that answered and how many tokens went in and out (such as `claude-opus-5-5 - 1520 in, 230 out`).
- **Stop** ends the answer under way. *Stopped.* appears on the status line; a question that got no answer is left out of the conversation.
- **New chat** clears the chat and starts a fresh conversation. It can't be used while an answer or a command is under way.
- **The conversation is remembered** while Termi-nous runs: each question goes with the questions and answers before it. It isn't saved to disk. If you change provider in the settings, the next question starts the conversation over (the panel says *Another provider: the chat starts over from here.*), as one provider can't read another's answers.

With each question the assistant is told it is the assistant built into Termi-nous, which session is active (its profile name and kind, such as `Command Prompt (local)`) and the folder the shell reports. These are masked for secrets like everything else taken from a session.

### Including the session's output

Tick **Include the session's output (secrets masked)** to send part of the active session along with your question. The first of these that has anything in it is sent:

1. **The selection** in the terminal.
2. **The last command and its output**, from the line where it was typed, where the shell marks its commands (shell integration).
3. **The screen.**

Secrets in it are masked first (see [Security](#security)). Then only its end is kept: at most 24,000 characters for Claude and Gemini, and 8,000 for a local model, as Ollama's default context is small and cuts what doesn't fit from the front. The status line says what was sent and how much, such as *Sent the last command and its output (1834 characters, 2 secrets masked). Waiting for the answer...*. Without the box ticked, only what you type is sent.

### Explaining the last command's output

*AI: Explain the Last Command's Output* in the command palette opens the panel and sends the session's output (chosen as above, and masked) with the question *Explain this output. If there is an error, say what caused it and how to fix it.* If the session has no output to send, the question goes alone.

### Suggesting a command

*AI: Suggest a Command...* asks *What do you want to do?*. Describe it, tick *Include the session's output (secrets masked)* if the answer depends on what is on screen, and click *Suggest*. The panel opens, shows *Command for: ...* and the status *Working out the command...*. The answer is one command for the active session's shell, in a code block, with a one or two sentence explanation. A command that could do harm has a **Careful:** line saying why (see [Risky commands](#risky-commands)).

### Typing a command at the prompt

The assistant never runs a command you only asked about: it types it at the prompt, and you read it and press `Enter` yourself.

- **▶ Send to terminal**: under each command in an answer. A command is a code block marked as a shell's (`sh`, `bash`, `shell`, `zsh`, `fish`, `ksh`, `console`, `shellsession`, `shell-session`, `terminal`, `powershell`, `pwsh`, `ps`, `ps1`, `posh`, `cmd`, `bat`, `batch` or `dos`), or a one-line block with no language. Prompts written in front of the commands (`$ `, `PS> `, `PS C:\path> `, `C:\path>`) are taken off, and in a block that shows a session (commands with prompts, and their output), only the commands go. Blocks of `console`, `shellsession`, `shell-session` or `terminal` without any prompt, blocks of more than 20 commands, and blocks in other languages (such as Python) get no button. Click it, or put the caret on it in the chat and press `Enter`.
- **Type it**: types the last command suggested: the answer to *Suggest a Command...*, or the one-line command in the last code block of a chat answer.

Either way, the command is typed at the prompt of the **active** session (and that pane alone, even while typing goes to all panes), Termi-nous comes to the front, and the status says *Typed at the prompt: press Enter in the terminal to run it.* Before typing, it asks first:

- when the command could do harm: *This could do harm:* with the command and why, then *Type it at the prompt anyway?*;
- when it has several lines, as some shells run each line as soon as it arrives: *It is N lines. Some shells run each line as soon as it is typed, without waiting for Enter.*

*No* is the default in both.

### Commands the assistant runs

Tick **Let it run commands in this session (you approve each one)** in the panel, or choose *AI: Let the Assistant Run Commands in This Session* in the command palette, to let the assistant run commands itself. It is granted the session that is active at that moment, and only that one, whichever session you use later; the box then names it (*Let it run commands in PowerShell (you approve each one)*). Untick the box, choose *AI: Stop the Assistant Running Commands*, or close the session, to take it back. Without the box ticked, the assistant can only suggest commands.

While a session is granted, the assistant may call a tool, `run_command`, with a command and a sentence saying why. For each one:

1. **Checks.** The command is refused, and the assistant told why, if: the session has closed; it is more than one line; it has control characters or invisible ones (see [Security](#security)); it is empty; the session isn't at an empty prompt (where the shell marks its prompt, a command still running or something typed at the prompt counts as not empty); or the assistant has already run 25 commands for your last message. If another window, such as a dialog or a menu, is open in Termi-nous, the question waits until it has gone.
2. **You approve it.** The chat shows *Wants to run in **session**:* with the command and why. A window titled *AI Assistant* asks *The assistant wants to run a command*, with the session, the command, *Why:* and, for a risky one, *Careful:* and the reason. Where the shell doesn't mark its prompt, it adds *This shell doesn't mark its prompt: check that nothing is running or typed at it before running this.* The buttons are *Run it* and *Don't run it*. *Don't run it* is the default, and *Run it* has no access key and can't be clicked for the first 0.8 seconds, so keys you were typing elsewhere can't run it. For a command that only looks at things, such as `ls`, `git status` or `docker ps`, there is also *Don't ask again in this chat for commands that only look at things*: tick it with *Run it* and the rest of this chat's commands of that kind in this session run without asking (the chat says *Run without asking, as you chose for this chat.*). Every other command still asks: one that isn't on the list of those that only look, or that has a redirection, a variable or another command inside it. New chat, and granting or taking back a session, turn that off again.
3. **It runs.** After you approve, the session is checked again (it may have closed, been taken back or become busy meanwhile). Then the command is typed into the granted session and `Enter` pressed, as you would. The status says *Running in session... (Stop ends the wait)*.
4. **It finishes** when the shell shows its next prompt, where the shell marks its prompts. Without prompt marks, it is taken as done once the screen has been still for 2 seconds. With prompt marks but no new prompt and a still screen for 10 seconds, the assistant is told it may still be running, waiting for input, or inside another program (such as `ssh` or `python`). After 2 minutes it is left running and the output so far goes back.
5. **Its output goes back.** The output is the last command's text where the shell marks its commands, or else the screen. Secrets are masked, then the end is kept: 12,000 bytes (about as many characters) for Claude and Gemini, 4,000 for a local model. The exit code goes too, where the shell gives one. The chat notes what was sent, such as *Ran (exit code 0) 812 characters of output sent back, 1 secret masked.*
6. **The assistant carries on**, with the status *Sending what it came to back...*: it may answer, or run another command.

**Stop** while a command runs ends the wait (the command is left running in its session), and the assistant's other commands for that answer aren't run. The chat says *Stopped. Say what to do next, and the assistant carries on from here.*

After 25 commands for one message, the assistant is told to stop and say where things stand; the chat says *The assistant has run 25 commands for this message. Ask it to carry on.*

Each command it wanted to run is written to a log (see [Files and programs](#files-and-programs)).

### Keys the assistant presses

In a granted session the assistant can also work programs that need keys rather than a command: an editor such as vim or nano, a pager, a REPL such as `python`, a program asking a question, an `ssh` login, `top`, an installer's menu. It has two more tools:

- **`send_keys`** presses keys in the granted session, as if typed at its keyboard, and gets the screen back once it has been still for a second (or after the number of seconds it asked to wait at most, 1 to 30, 10 if it didn't say). It gives a list, in order, of:
  - **text**, typed as keystrokes, not as a paste, so a program like vim takes it as commands. Only one line, and plain text (no control or invisible characters);
  - **keys**: `Enter`, `Tab`, `Esc`, `Backspace`, `Delete`, `Insert`, `Up`, `Down`, `Left`, `Right`, `Home`, `End`, `PageUp`, `PageDown`, `Space`, `F1` to `F12`, or `Ctrl`, `Alt` and `Shift` with a letter (`Ctrl+C`, `Ctrl+D`, `Alt+X`, `Shift+Tab`). Keys go the way the program there asked for (application cursor keys, the Kitty keyboard protocol), as your keyboard's would.

  At most 50 entries and 2,000 characters of text at a time. A wrong entry (an unknown key, a line break or a control character in the text) is refused without asking, and the assistant is told how to fix it.
- **`read_screen`** sends the granted session's screen back (secrets masked, the end of it if long), so it can see where a program is. It changes nothing, so it isn't asked about; the chat notes it, such as *Read the screen of PowerShell: 1,024 characters sent back.*

Keys are approved like commands: the chat shows *Wants to press keys in **session**:* with them written out (`":wq" [Enter]`), and a window asks *The assistant wants to press keys*, with *Press them* and *Don't press them* (the default; *Press them* can't be clicked for the first 0.8 seconds). Text that would type a risky command (see below; `Enter` counts as the end of a line) is asked about with *Careful:* every time. Keys are asked about every time, whatever you chose for commands: what they come to depends on the program they go to. Once the screen has settled the chat says *Pressed. The screen was sent back.*, with the number of secrets masked, or why it stopped waiting. Unlike a command, keys don't need the session to be at an empty prompt: that is what they are for.

**Stop** while it waits for the screen to settle ends the wait. Reading the screen and pressing keys count toward the 25 steps for each message, as commands do. Pressed, declined and failed keys are written to the command log.

### Risky commands

These are taken as risky, with the reason shown. They ask before being typed (*Type it*, *Send to terminal*), always ask before the assistant runs them (even after *Don't ask again*), and get a **Careful:** line in a suggested command:

| What | Reason shown |
|---|---|
| `rm` or `rmdir` with `-r`, `-f`, `--recursive` or `--force` | It deletes files, recursively or forced. |
| `del` or `erase` with `/s` or `/q` | It deletes files. |
| `rd` or `rmdir` with `/s` | It deletes a folder and everything in it. |
| `Remove-Item` with `-Recurse` or `-Force` | It deletes files, recursively or forced. |
| `format`, `mkfs`, `diskpart`, `fdisk`, `parted`, `wipefs` | It formats or partitions a disk. |
| `dd ... of=` | It writes straight to a file or device. |
| `shutdown`, `reboot`, `halt`, `poweroff`, `Stop-Computer`, `Restart-Computer` | It shuts down or restarts the computer. |
| `git reset --hard`, `git clean -f`, `git push --force` / `-f`, `git checkout -- `, `git branch -D` | It throws away Git work or rewrites what others have. |
| `DROP` or `TRUNCATE` of a table, database or schema | It deletes database tables or data. |
| `chmod`, `chown`, `icacls`, `takeown` with `-R`, `/t` or `/r` | It changes permissions on many files at once. |
| `curl`, `wget`, `iwr`, `Invoke-WebRequest`, `irm`, `Invoke-RestMethod` piped into `sh`, `bash`, `iex`, `Invoke-Expression`, `python`, `pwsh` or `powershell` | It runs a script downloaded from the internet. |
| `kill`, `pkill`, `killall`, `taskkill`, `Stop-Process` | It ends running programs. |
| `>` writing to a file (not `>>`) | It overwrites a file with >. |
| `sudo`, `runas` | It runs as an administrator. |
| `reg delete`, `reg add`, `Remove-ItemProperty`, `Set-ItemProperty` on `HKLM` or `HKCU` | It changes the Windows registry. |

Case doesn't matter. This list goes by the look of a command, so it can't catch everything that could do harm; read what you approve.

### Choosing a provider and model

Click *Settings* in the panel (see [Windows and dialogs](#windows-and-dialogs)). The line at the top of the panel shows the provider and model in use, such as *Claude - claude-opus-5-5*, *Gemini - Gemini Flash, latest* (none chosen yet) or *Local model - the server's first model*.

- **Claude:** with no model chosen, `claude-opus-5-5`. Answers use medium effort (low for suggested commands) with models that take it. With models that support Anthropic's server-side fallbacks, a request the model's safety classifiers decline is answered by another Claude model chosen by Anthropic; the answer shows *[model continued]* where it took over, and the status line adds *(another model answered after a refusal)*.
- **Gemini:** with no model chosen, the first request asks Google for the models the key can use and picks `gemini-flash-latest` (else `gemini-pro-latest`, else the newest `gemini-N-pro`), then keeps that choice in the settings.
- **Local model:** with no server address set, the assistant tries Ollama's (`http://127.0.0.1:11434`), LM Studio's (`http://127.0.0.1:1234`), Foundry Local's (`http://127.0.0.1:5272`) and llama.cpp's (`http://127.0.0.1:9931`, then `http://127.0.0.1:8080`, where older versions listen), in that order, and uses the first that answers with a list of models; another web server on one of those ports isn't taken for one. With no model chosen, it uses the model Foundry Local's script says it has loaded (when that server is the one found and the model is in its list), or else the server's first model, and keeps that choice in the settings. Embedding models are left out of the list. A model that writes its reasoning between `<think>` and `</think>` at the start of its answer has that part left out.

## Windows and dialogs

### The panel

From top to bottom:

| Part | What it does |
|---|---|
| Provider and model | The provider and model in use. |
| *New chat* (`Alt+N`) | Clears the chat and the conversation. Disabled while busy. |
| *Settings* (`Alt+T`) | Opens *AI Assistant Settings*. |
| *✕* | Closes the panel. |
| The chat | Questions (under *You*), answers (under *Claude*, *Gemini* or *Local model*), and notes in grey italics. Read-only; text can be selected and copied. `Enter` on a link or a *▶ Send to terminal* button does what clicking it does. |
| *Let it run commands in this session (you approve each one)* (`Alt+R`) | Grants the active session to the assistant, or takes it back. Names the session while ticked. |
| *Type it* (`Alt+Y`) | Types the last command suggested at the active session's prompt. Disabled until there is one, and while busy. |
| *Include the session's output (secrets masked)* (`Alt+I`) | Sends the session's output with each question while ticked. |
| The question box | `Enter` sends; `Shift+Enter` starts a new line. |
| Status line | What is happening, or the model and tokens of the last answer. |
| *Stop* (`Alt+P`) | Ends the answer under way, or the wait for a command. Enabled only while busy. |
| *Send* (`Alt+S`) | Sends the question. Disabled while busy. |

`Tab` moves between them, and `Esc` closes the panel. The mouse wheel scrolls whatever part is under the pointer.

### AI Assistant Settings

Opened by *Settings* in the panel, *AI Assistant Settings...* in the command palette, or *Configure AI Assistant...* on the Settings page.

| Field | What it does |
|---|---|
| *Provider* | *Claude (Anthropic)*, *Gemini (Google)* or *Local model (Ollama, LM Studio, Foundry Local, llama.cpp)*. Changing it shows that provider's model and key; what you typed for the one before is kept until OK. |
| *Server* | A local model's server address. Enabled only for *Local model*. Left empty (hint: *Ollama's, LM Studio's, Foundry Local's or llama.cpp's*), the assistant looks for one. |
| *Model* | The model to use. Type a model's id, or click *List models* and pick one. For Claude an empty box shows `claude-opus-5-5`; for Gemini the hint is *(the latest Gemini Flash)*, and for a local model *(the server's default model)*. |
| *List models* | Asks the provider (or the local server) for its models, using the key in the *API key* box or else the saved one, and drops the list down. For a local model with no address, it looks for a server as above and fills in the address of the one found. Claude and Gemini need a key first (*Enter an API key first.*). |
| *API key* | A new key for the chosen provider, hidden as you type. Leave it empty to keep the one you have. Spaces and line breaks at its end are taken off. |
| Key status | *A key is saved in Windows Credential Manager.*, *A key is from the ANTHROPIC_API_KEY environment variable.* (or `GEMINI_API_KEY`, `GOOGLE_API_KEY`), *No key yet.*, or for a local model *No key: a server on this computer usually needs none.* |
| *Forget the saved key* | Deletes the chosen provider's key from Credential Manager at once (not waiting for OK). Enabled only when one is saved there. |
| Note | *A key entered here is kept in Credential Manager, never in settings.json. Without one, ANTHROPIC_API_KEY, GEMINI_API_KEY or GOOGLE_API_KEY is used if set. What you send, and any terminal output you include (secrets masked), goes to the provider. With a local model, it goes only to the server named above.* |
| *OK* | Checks a local model's server address, saves a key you entered, and saves the settings. |
| *Cancel* | Closes without saving (a key typed is cleared). |

### Suggest a Command

Opened by *AI: Suggest a Command...*. *What do you want to do?* takes the description; *Include the session's output (secrets masked)* sends the session's output with it; *Suggest* sends it (nothing happens while the box is empty); *Cancel* closes it.

### Run a command

The *AI Assistant* window that asks before the assistant runs a command is described in [Commands the assistant runs](#commands-the-assistant-runs). On a system where the task dialog isn't available, a Yes/No message box asks *Run it?* instead, with *No* the default.

## Commands and shortcuts

Commands appear in the command palette. Their ids, for `keybindings` in `settings.json`, are the plugin's id and the command's: `assistant.open` and so on. You can also do it under **Settings > Shortcuts**.

| Command (palette) | Id | Default shortcut | What it does |
|---|---|---|---|
| *AI Assistant* | `assistant.open` | `Ctrl+Shift+X` | Opens the panel; closes it if it is open and has the keyboard. |
| *AI: Suggest a Command...* | `assistant.suggest` | none | Asks what you want to do, then answers with a command. |
| *AI: Explain the Last Command's Output* | `assistant.explain` | none | Sends the session's output (masked) and asks what it means. |
| *AI: Let the Assistant Run Commands in This Session* | `assistant.grant` | none | Opens the panel and grants the active session. |
| *AI: Stop the Assistant Running Commands* | `assistant.revoke` | none | Takes the granted session back. |
| *AI Assistant Settings...* | `assistant.settings` | none | Opens *AI Assistant Settings*. |

In the panel: `Enter` sends, `Shift+Enter` is a new line, `Esc` closes, and the access keys in [The panel](#the-panel) work.

## Settings

### `assistant` in settings.json

The assistant's settings are kept under `"assistant"` in `settings.json`, written by *AI Assistant Settings*. API keys are never kept there.

| Field | Type | Default | Meaning |
|---|---|---|---|
| `provider` | string | `"anthropic"` | `"anthropic"` (Claude), `"gemini"` or `"local"`. Anything else is taken as `"anthropic"`. |
| `anthropicModel` | string | none (`claude-opus-5-5` is used) | Claude's model id. |
| `geminiModel` | string | none (picked from the key's models, then saved) | Gemini's model id, such as `gemini-flash-latest`. Characters other than letters, digits, `.`, `-` and `_` are percent-encoded in the request, so it can only name a model. |
| `localModel` | string | none (the served or first model, then saved) | A local model's id, as its server lists it, such as `llama3.2:latest`. |
| `localServer` | string | none (looked for) | A local model's server address. Empty fields are left out when saved. |

`localServer` takes `http://` or `https://` addresses; with neither, `http://` is used, and the port defaults to 80 or 443. Examples: `http://127.0.0.1:11434`, `localhost:1234`, `http://gpu-box:11434`, `https://host/ollama`, `[::1]:1234`. A `/v1` at the end is left out (each request adds it), and so is a whole endpoint pasted in (`.../v1/chat/completions` or `.../v1/models`). An address is refused, with the reason, if it has another scheme, a user name or password, an IPv6 address outside brackets, a port that isn't 1 to 65535, characters a computer's name can't have, or a query, `#` or spaces. *AI Assistant Settings* checks it on OK; an address edited by hand that can't be used is reported when you ask a question.

Model ids aren't checked: an id the provider doesn't have is reported when you ask (see [Troubleshooting](#troubleshooting)).

```jsonc
"assistant": {
  "provider": "local",
  "anthropicModel": "claude-opus-5-5",
  "geminiModel": "gemini-flash-latest",
  "localServer": "http://127.0.0.1:11434",
  "localModel": "llama3.2:latest"
}
```

If the settings can't be saved, a banner says *The assistant's settings couldn't be saved:* and why.

### Its page in Settings

The *AI Assistant* tab in the Settings dialog shows the subtitle *Side-panel chat with Claude, Gemini, or a local model (Ollama, LM Studio, Foundry Local, llama.cpp) with secret masking.* and the note *Stored under "assistant" in settings.json; API keys stay in Windows Credential Manager or environment variables.*

| Row | Shows |
|---|---|
| Active provider | *Claude*, *Gemini* or *Local model*. |
| Claude model | `anthropicModel`, or *(default)*. |
| Gemini model | `geminiModel`, or *(default)*. |
| Local model | `localModel`, or *(auto)*. |
| Local server URL | `localServer`, or *(auto-detect Ollama / LM Studio / Foundry Local / llama.cpp)*. |
| API key status | For the active provider: *Configured (saved in Windows Credential Manager)*, *Configured (from the ... environment variable)*, or *Not configured*. |

| Button | What it does |
|---|---|
| *Configure AI Assistant...* | Opens *AI Assistant Settings*; the page shows the new values afterwards. |
| *Toggle Assistant Panel* | Runs *AI Assistant* (`assistant.open`). |

## Files and programs

| What | Where | Read or written |
|---|---|---|
| Settings | `"assistant"` in `settings.json` | Read and written through Termi-nous. |
| API keys | Windows Credential Manager, generic credentials `Termi-nous AI Anthropic`, `Termi-nous AI Gemini` and `Termi-nous AI Local` (user names *Anthropic API key*, *Gemini API key*, *Local model server key*), kept on this computer | Read; written by OK and deleted by *Forget the saved key*. |
| Environment variables | `ANTHROPIC_API_KEY`; `GEMINI_API_KEY`, then `GOOGLE_API_KEY` | Read when no key is saved for Claude or Gemini (not for a local model). |
| Command log | `%APPDATA%\Termi-nous\assistant.log` | Appended to, a line for each event of a command the assistant wanted to run. |
| Foundry Local's state | `%APPDATA%\Termi-nous\foundry-local.json` | Read, for the model `tools/foundry_local_server.py` has loaded and the address it serves on. Written and removed by that script, not by the plugin. |

**The command log** has one line for each event, with tabs between: the local date and time (`2026-12-15 14:03:22`), the session's name, what happened, the exit code (or `-`), and the command with secrets masked and control characters turned into spaces. What happened is one of:

- `ran`: approved and typed into the session;
- `ran (not asked)`: run under *Don't ask again in this chat*;
- `declined`: you clicked *Don't run it*;
- `failed`: the session closed, was taken back or became busy while you were asked, or the command couldn't be typed;
- `exit`: it finished, with its exit code (where the shell reports one);
- `ended waiting`: the wait ended without an exit code (the session ended, 10 still seconds without a prompt, 2 minutes, or *Stop*);
- `pressed`, `declined keys`, `failed keys`: the same for keys (`send_keys`), with the keys written out as the approval shows them.

Commands refused by the checks before you are asked aren't logged. The log never holds a command's output. It isn't cut down or rotated.

**Programs and libraries:** the plugin uses WinHTTP for its requests, the rich edit control (`Msftedit.dll`) for the chat, the task dialog from Windows' common controls to ask before running a command, and `Cascadia Mono` for code where it is installed (`Consolas` otherwise). It starts no programs of its own; links open in your default browser.

## Security

**What is sent, and where:**

- **Claude:** to `https://api.anthropic.com/v1/messages`. **Gemini:** to `https://generativelanguage.googleapis.com/v1beta/models/<model>:streamGenerateContent`. **A local model:** only to the server you set or the one found on `127.0.0.1`, at `<address>/v1/chat/completions`.
- Each request holds the conversation so far (your questions as typed, the answers, and the commands the assistant ran with their masked output), instructions naming the active session (its profile name and folder masked, and its kind), and, when you include it, the session's output (masked).
- Model lists are fetched from `/v1/models` (Claude, local) or `/v1beta/models` (Gemini).

**Secrets masked:** everything taken from a session is masked before it is sent: the selection, the screen, the last command's output, the output of commands the assistant runs, and the session's folder and profile name (a folder's name can hold a token, and a remote shell can report its folder as a URL with a password in it). What looks like a secret becomes `[REDACTED]`: private key blocks; API keys and tokens of known forms (Anthropic, OpenAI, GitHub, GitLab, AWS, Google, Slack, Stripe, JSON web tokens); `Authorization` headers and bearer tokens; passwords in URLs (`https://user:[REDACTED]@host`); options such as `--password` and `--token`; and the values of settings named like password, secret, token or key (`DB_PASSWORD=...`, `"api_key": "..."`, `Password=...;` in connection strings). Text is masked before it is cut to length, so a secret's start can't be cut off and the rest sent. This is the same masking as *Save This Session as Text...*. It goes by the look of things: a password with nothing around it to say so can't be told from other text. What you type into the question box is sent as typed. Leave *Include the session's output* unticked for output you wouldn't share.

**API keys:**

- A key you enter is saved in Windows Credential Manager, for your user on this computer, and never in `settings.json`. The dialog's key box is cleared once the key is saved, or when you cancel.
- Keys are sent only to their provider: `x-api-key` for Anthropic, `x-goog-api-key` for Google, and, only when one is saved, `Authorization: Bearer` for a local server.
- *Credentials and Secret Vault...* in the command palette lists the saved keys too, as kept in *Termi-nous* (see [Secret Vault](../passwords-and-logs.md#secret-vault)). They can't be chosen there as a host's password.
- Copies of a key in memory are wiped once a request has used it.

**Local servers:** a local model's server is always reached directly, never through a proxy, as a proxy would see the conversation and any key in the clear; and redirects aren't followed, as they could take the key elsewhere. Any server on `127.x.x.x`, `localhost` or `::1` is also reached directly. Plain `http://` is allowed for local servers; Claude and Gemini always use HTTPS.

**Commands typed at the prompt:** nothing the assistant suggests is run by *Type it* or *Send to terminal*: it is typed at the prompt for you to read, and only runs when you press `Enter`. Risky commands, and commands of several lines, ask first.

**Commands the assistant runs:**

- Only while you have ticked the box, only in the one session you granted, and each approved by you (unless you chose *Don't ask again in this chat*, which covers only commands that just look at things).
- The approval window defaults to *Don't run it*; *Run it* has no access key and is disabled for its first 0.8 seconds, so keys typed elsewhere can't approve a command.
- Refused before you are asked: commands of more than one line; commands with control characters (other than tab), DEL, C1 control characters, zero-width spaces and marks (U+200B to U+200F), bidirectional embeddings and isolates (U+202A to U+202E, U+2066 to U+2069) or a byte-order mark (U+FEFF), so that what you approve is exactly what is typed; commands while the session isn't at an empty prompt (where the shell marks it); and more than 25 commands for one message.
- Termi-nous also takes any `ESC` character out of what is typed into a granted session.
- The session is checked again after you approve: if it closed, was taken back or became busy, the command isn't typed.
- Every command is logged, with secrets masked and without its output.
- The assistant is told to prefer commands that only read, to say what and why before changing or deleting anything, never to start editors, pagers or interactive programs, and not to retry a command you declined. These are instructions to the model, not checks: approve with care.

## Unloading

Unticking the plugin under **Settings > Plugins** (or closing Termi-nous):

- ends a request under way and waits for its thread to finish;
- stops waiting for a command the assistant was running (the command is left running in its session) and drops the commands left;
- takes back any granted session;
- removes the panel and its window class, and frees its fonts, brushes and the rich edit library;
- forgets every terminal's chat, conversation and last command suggested.

Settings, saved keys and `assistant.log` stay. Loading the plugin again starts with an empty chat and no session granted.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

Notes appear in the chat in grey italics; message boxes are titled *Termi-nous*.

| Message | What it means and what to do |
|---|---|
| *No API key for Claude yet. Choose Settings to enter one; it is kept in Windows Credential Manager.* (or Gemini) | No key is saved or set in the environment. Enter one in *AI Assistant Settings*. |
| *The API key was refused. (HTTP 401) ...* | The key is wrong or revoked. Enter a new one, or *Forget the saved key* to use the environment variable. |
| *The account has no credit left for the API.* | Anthropic's account needs credit. |
| *This model's free-tier quota is used up, or the free tier doesn't include it: choose a Flash model in Settings, or turn on billing for the key.* | Gemini: a Pro model on a free-tier key, or the day's quota used. |
| *Too many requests, or the account's quota is used up. (HTTP 429)* | Wait and try again, or check the account's limits. |
| *This key isn't allowed to do that. (HTTP 403)* | The key lacks permission for that model or API. |
| *The model wasn't found. (HTTP 404)* | The model id in Settings doesn't exist for that provider. Use *List models*. |
| *The provider had a problem. (HTTP 5xx)* | The provider's server failed; try again later. |
| *The model declined to answer this (...). Try putting it another way.* | The model refused, or Gemini blocked the prompt for safety. |
| *The answer reached its length limit and was cut off.* | The answer hit the model's token limit. Ask for less, or for the rest. |
| *No more to say.* | The model ended its turn with nothing to add (Claude can, after a command's result). |
| *The answer wasn't a command: ...* | *Suggest a Command...* got something other than a command back. Try again or reword it. |
| *None of Ollama (127.0.0.1:11434), LM Studio (127.0.0.1:1234), Foundry Local (127.0.0.1:5272) and llama.cpp (127.0.0.1:9931 or 8080) answered. ...* | No local server is running on the usual ports, or none answered with a list of models. Start one, or enter its address in Settings. |
| *Nothing answered at http://...: is the local model's server running? (...)* | The address set in Settings didn't answer. |
| *The local server's address in Settings can't be used: ...* | `localServer` in `settings.json` isn't a usable address; the reason follows. |
| *The local server at ... has no models yet. ...* / *The server has no models yet. ...* | Fetch one: `ollama pull` and a name for Ollama; download and load one in LM Studio; start llama.cpp's server with a model. |
| *The local server doesn't have that model (for Ollama, `ollama pull` and its name fetches it).* | The model in Settings isn't on the server. Pull it, or pick another with *List models*. |
| *Nothing at that address takes chat requests: is it Ollama's, LM Studio's, Foundry Local's or llama.cpp's server?* | The address answers, but not as a chat server (HTTP 404). Check the address and port. |
| *The local server wants an API key: enter the one it was given in Settings.* | The server (such as LM Studio with authentication on) needs a key. |
| *Foundry Local has that model but hasn't loaded it: ...* | Choose the model the script says it is serving, or start the script with this one. |
| *The local server had a problem (it may be out of memory for that model).* | The server failed (HTTP 5xx); try a smaller model. |
| *The model was still reasoning when it reached its length limit, so there is no answer.* / *The model wrote only its reasoning, with no answer.* | A local model's `<think>` block never closed. Ask again, or raise the model's context. |
| *The server wasn't found (is the computer online?).* / *The server couldn't be reached.* / *The secure connection to the server failed.* / *The connection to the server was lost.* | Network problems. Check the connection and any proxy. |
| *The server took too long to answer.* | Nothing came for 30 seconds while connecting or sending, or for 5 minutes while waiting for the answer. A local server loading a big model can take a while. |
| *The server stopped answering partway (did it stop or restart?).* | The server quit in the middle of an answer. |
| *The request failed (WinHTTP error N).* | Another network error. |
| *Another provider: the chat starts over from here.* | You changed provider; earlier answers aren't sent to the new one. |
| *There is no session to let the assistant use.* (banner) | No session was active when you granted one. |
| *It couldn't be typed into the active session.* (banner) | There is no active session to type into. |
| *The server's address can't be used: ...* | The *Server* field in the settings dialog isn't a usable address. |
| *The key couldn't be saved in Windows Credential Manager.* | Credential Manager refused it. |
| *Not run: you declined it.* / *Not run: the session closed, was taken back, or became busy meanwhile.* / *It couldn't be typed into ...* | A command the assistant wanted to run wasn't run, and why. The assistant is told too. |
| *The assistant can no longer run commands in ...* | The grant was taken back, or the granted session closed. |
| Status *Not answered.* | The request failed; the note above it says why. |

To send more session output to Ollama than its default context holds, raise it with `OLLAMA_CONTEXT_LENGTH` where Ollama runs (the assistant sends at most 8,000 characters to a local model either way).

## Limitations

- One request at a time in each terminal's chat. *New chat*, *Send* and the other commands wait until it finishes, or until you click *Stop*.
- The panel notices a switch to another terminal within about 150 ms, as Termi-nous doesn't tell plugins when the active terminal changes.
- The chat and conversation are kept only while the plugin is loaded; they aren't saved.
- Changing provider starts the conversation over.
- At most 24,000 characters of session output go with a question (8,000 to a local model), and 12,000 bytes of a command's output go back (4,000 for a local model): the end of it.
- The assistant may run one-line commands only, in one session at a time, up to 25 steps (commands, keys and screen reads) for each message you send, and waits for each command up to 2 minutes. For interactive programs it presses keys and reads the screen: it sees the screen as text, without colours or where the cursor is, and takes a still screen for a second as the program having answered.
- Without shell integration, the assistant can't tell whether the session is at an empty prompt (you are asked to check), gets no exit code, and takes a still screen for 2 seconds as the end of a command.
- Secret masking goes by the look of things and can't find every secret.
- Risky-command detection is a list of patterns, not a guarantee.
- Only web links (`http://`, `https://`) in answers can be clicked. The Markdown shown isn't the whole of CommonMark; what isn't recognized is shown as written.
- Images, files and attachments can't be sent.
- The model list for Gemini leaves out speech, image, embedding, live, audio, robotics and computer-use models; local servers' lists leave out embedding models.

**Not yet tested** (from [remaining_tests.MD](../../remaining_tests.MD)):

- Running commands and pressing keys with Claude and Gemini (tested live with a stand-in model and with a real local one); granting a session from the command palette; a command typed into the granted session while another is in use; a program using the Kitty keyboard protocol.
- The Markdown and *Send to terminal* in the real program: real answers from Claude and Gemini (a local model's is laid out in the live test); *Send to terminal* in PowerShell, Command Prompt and WSL bash; risky and multi-line commands asking; a link opening the browser; theme and text size changes with a chat shown; *New chat*; a monitor at 150%.
- LM Studio itself (found on port 1234 and with its API key required), a local server on another computer, the first answer after a big model has to load, and a server too old for `response_format`.
- A refusal and Claude's server-side fallback; a wrong or revoked key; no network; *Forget the saved key*; *Type it* with typing to all panes turned on; the light and high contrast themes; the last command's text (`TN_TEXT_LAST_COMMAND`) in PowerShell and WSL (tried in Command Prompt).

## For developers

### Source files

| File | Its job |
|---|---|
| [AssistantPlugin.cpp](../../plugins/assistant/AssistantPlugin.cpp) | The plugin: its table (`TnGetPlugin`), commands, settings load and save, API keys in Credential Manager and the environment, the side panel and its controls, the chat drawn as Markdown in a rich edit control (streamed, redrawn on theme and DPI changes, keeping the user's scroll position and selection), requests on a worker thread, the `run_command` tool loop (checks, approval task dialog, typing into the granted session, waiting by prompt marks or a still screen, output sent back), `assistant.log`, the settings and *Suggest a Command* dialogs, the Settings page tab, and unloading. |
| [AiCore.h](../../plugins/assistant/AiCore.h), [AiCore.cpp](../../plugins/assistant/AiCore.cpp) | What needs no window or network: risky commands (`RiskyCommand`), the command in an answer (`CommandFromAnswer`), server addresses (`ParseServer`, `ServerText`, `ServerFor`, `LocalServers`, `IsLoopback`, `IsModelList`), request bodies, paths and headers for Anthropic's Messages API, Gemini's `streamGenerateContent` and OpenAI-style chat completions, with tools and structured output (`RequestBody`, `RequestPath`, `RequestHeaders`, `ModelsHeaders`); server-sent events (`SseParser`) and each provider's stream (`StreamReader`, including `<think>` removal and tool calls); error bodies (`ErrorText`); model lists and defaults (`ParseModels`, `ModelsPath`, `DefaultModel`, `ServedModel`). Masking is `tn::RedactSecrets` from [../../src/Secrets.h](../../src/Secrets.h). |
| [AiHttp.h](../../plugins/assistant/AiHttp.h), [AiHttp.cpp](../../plugins/assistant/AiHttp.cpp) | `HttpCall`: one WinHTTP request at a time, the body passed on as it arrives, stoppable from another thread; direct (no proxy, no redirects) for local servers and loopback addresses; timeouts; WinHTTP errors in words. |
| [Markdown.h](../../plugins/assistant/Markdown.h), [Markdown.cpp](../../plugins/assistant/Markdown.cpp) | Markdown as models write it: blocks (`ParseMarkdown`), inline spans (`ParseInline`), and the command in a code block for *Send to terminal* (`CommandInBlock`). |
| [assistant.vcxproj](../../plugins/assistant/assistant.vcxproj) | The DLL's project; it also builds `src/Json.cpp` and `src/Secrets.cpp`. |

Host API functions it uses: `Setting` / `SetSetting`, `Theme`, `SetSidePanel`, `AddDialog` / `RemoveDialog`, `GetActiveSession`, `GetSessionText` and `GetSessionTextOf` (`TN_TEXT_SELECTION`, `TN_TEXT_LAST_COMMAND`, `TN_TEXT_SCREEN`), `GetSessionState` (alive, shell integration, prompt count, last exit code, at an empty prompt), `TypeIntoActiveSession`, `TypeIntoSession`, and banners. It provides `Commands`, `RunCommand`, `ShowSettings`, `SettingsChanged`, `GetSettingsTab` and `RunSettingsAction`.

### The Foundry Local server script

[../../tools/foundry_local_server.py](../../tools/foundry_local_server.py) serves one Foundry Local model through an OpenAI-compatible API, where the assistant looks for it. It needs Python 3.11 or later and `pip install foundry-local-sdk`.

```bat
python tools\foundry_local_server.py
python tools\foundry_local_server.py phi-4-mini --gpu
python tools\foundry_local_server.py --list
```

| Argument | Default | Meaning |
|---|---|---|
| a model's alias | `qwen2.5-0.5b` | The model to serve. |
| `--gpu` | off | The GPU or NPU variant, if the model has one, instead of the CPU one. The execution providers this PC can use (such as CUDA or QNN) are downloaded first. |
| `--list` | | Lists the catalog's models and stops. |
| `--url` | `http://127.0.0.1:5272` | Where to listen. With another address, enter it as the *Server* in *AI Assistant Settings*. |

The model is downloaded the first time, loaded, and served until `Ctrl+C`. While it runs, the script keeps its address and the loaded model's id in `%APPDATA%\Termi-nous\foundry-local.json`, so that the assistant picks the loaded model rather than the first in Foundry Local's catalog. It removes the file when it stops.

### Tests

**Unit tests** in [../../tests/core_tests.cpp](../../tests/core_tests.cpp):

- `TestAssistantCore`: secret masking; risky and ordinary commands; the command from an answer; the chat's Markdown and `CommandInBlock`; Claude's and Gemini's requests (effort, fallbacks and their beta header, structured output, earlier answers sent back with a declined model's thinking dropped); server-sent events split anywhere; Claude's and Gemini's streams, fallbacks, refusals and errors; error bodies; model lists and defaults; local server addresses, whole endpoints pasted in, what counts as a model list; local chat-completions requests and streams (reasoning, usage, `[DONE]`, `<think>` blocks split across chunks); the `run_command` tool offered to, called by and answered to each provider.
- `TestLocalModelServer`: against a stand-in OpenAI-style server on loopback: the model list with a preferred served model, a streamed chat, a missing model (404), an unloaded Foundry Local model (400), what the server was sent, and a refused connection.
- `TestRedactedSessionText`: a session's text masked as it is for saving and for the assistant.

**Fuzz targets** in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h), run by [../../tests/run_fuzz.py](../../tests/run_fuzz.py) and [../../tests/robustness_tests.cpp](../../tests/robustness_tests.cpp): `ai` (server-sent events split at any point through each provider's `StreamReader`, `ParseModels` for each provider, `ParseServer`) and `markdown` (`ParseMarkdown`, `CommandInBlock`, `ParseInline`).

**Contract tests:** [../../tests/plugin_contract_tests.cpp](../../tests/plugin_contract_tests.cpp) loads every plugin DLL, `assistant.dll` among them, against a stand-in host: each function called with null pointers, small buffers and unknown ids, then loaded and unloaded many times checking for leaked windows, threads, handles and GDI/USER objects.

**Live tests** (in the running program; see [../../tests/live_harness.py](../../tests/live_harness.py)):

- [../../tests/live_assistant_secrets_test.py](../../tests/live_assistant_secrets_test.py): a fake local model server records every request while a session full of made-up secrets (and a token in its folder's name) is sent by a question with output included, by *Explain*, and through an approved `run_command`; no secret may reach a request.
- [../../tests/live_assistant_commands_test.py](../../tests/live_assistant_commands_test.py): commands run in a granted session: declined, approved, *Don't ask again in this chat*, risky ones still asked about, the limit of 25, and *Stop*.
- [../../tests/live_assistant_keys_test.py](../../tests/live_assistant_keys_test.py), [../../tests/live_assistant_keys_shells_test.py](../../tests/live_assistant_keys_shells_test.py) and [../../tests/live_assistant_keys_ssh_test.py](../../tests/live_assistant_keys_ssh_test.py): keys pressed and the screen read, in Command Prompt, PowerShell and WSL, and in nano, vim and less over SSH.
- [../../tests/live_assistant_per_terminal_test.py](../../tests/live_assistant_per_terminal_test.py) and [../../tests/live_assistant_split_panes_test.py](../../tests/live_assistant_split_panes_test.py): a chat for each terminal, and for each pane of a split tab.
- [../../tests/live_assistant_real_model_test.py](../../tests/live_assistant_real_model_test.py): a real local model using the tools, and its Markdown laid out.
- [../../tests/live_assistant_slide_test.py](../../tests/live_assistant_slide_test.py): the panel drawn whole, and the keyboard back in its box, after the terminal slides away and back.
- [../../tests/live_ollama_test.py](../../tests/live_ollama_test.py): Ollama in Docker: finding it with no server or model set, two turns, *List models*, *Suggest a Command...*, a thinking model's thinking hidden, a missing model, the server stopped mid-answer and restarted, a server set by address.
- [../../tests/live_local_models_test.py](../../tests/live_local_models_test.py): a plain web page on port 8080 not taken for a model server (`webpage`), and llama.cpp's server started from the AI Agents tab found and answering (`server`).
- [../../tests/live_foundry_test.py](../../tests/live_foundry_test.py): Foundry Local through `tools/foundry_local_server.py`: found on port 5272, its loaded model chosen, a two-turn chat, an unloaded catalog model's error, and `foundry-local.json` removed on stop.
- [../../tests/foundry_local_test.py](../../tests/foundry_local_test.py): unit tests of the Foundry Local script itself.

What has been tested, and how, is recorded in `progress.MD` (kept locally, not in the repository); what hasn't, in [../../remaining_tests.MD](../../remaining_tests.MD).

## License

Copyright © 2026 Luke Boland. The AI Assistant plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/assistant/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [AI Agents](agents.md): coding agents in tabs of their own, and local models
- [Output Inspector](inspector.md): reads JSON and tables without AI
- [Shell integration](../using.md#shell-integration-and-folding-output): how the assistant knows a command has finished
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
