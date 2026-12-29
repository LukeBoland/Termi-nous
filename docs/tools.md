# AI, Output Inspector and DOSBox

- [AI agents](#ai-agents)
- [AI Assistant](#ai-assistant)
- [Output Inspector](#output-inspector)
- [DOSBox](#dosbox)

## AI agents

*An overview. The full reference: [AI Agents](plugins/agents.md).*

The *AI Agents* tab lists the AI coding agents and terminal harnesses that are installed: Claude Code (`claude`), OpenAI Codex CLI (`codex`), Gemini CLI (`gemini`), Google's Antigravity CLI (`agy`), GitHub Copilot CLI (`copilot`), Aider (`aider`), OpenCode (`opencode`), Hermes (`hermes`), OpenClaw (`openclaw`), Goose (`goose`), OpenHands (`openhands`), Crush (`crush`), Amp (`amp`), Kimi CLI (`kimi`), Qwen Code (`qwen`), DeepSeek (`deepseek`) and the OmniRoute AI router (`omniroute`, which starts its server). In Windows they are found on the `PATH` and where their installers put them, such as `%APPDATA%\npm`, `%USERPROFILE%\.local\bin` and `%LOCALAPPDATA%\agy\bin` (where Antigravity CLI's installer puts it), and on the `PATH` as Windows has it now, so that one installed with winget while Termi-nous runs is found too. The tab's menu looks again each time it opens.

Starting one asks where: the folder of the session you are in, a folder you used recently, your home folder, or *Choose a folder...*. Its sessions are named after the agent and the folder, such as *Claude Code - shop*. A session in WSL can start a Windows agent in its folder, through `\\wsl.localhost`.

An agent whose program is there but can't run is listed as *(broken install)* with a *fix* badge instead of *New ...*: an npm placeholder left where the real program should be (when its postinstall script didn't run), a file that isn't a 32- or 64-bit Windows program, or a `.cmd` launcher that points at one. Choosing it shows the path and why, and what to do (reinstall the agent, or run its postinstall script). The AI Agents page in Settings lists them under *Broken:*. Once it is fixed, the next time the menu opens it offers *New ...* again.

**Local models:** the tab also lists the models [Ollama](https://ollama.com/) and [llama.cpp](https://github.com/ggml-org/llama.cpp) have, to chat with in a terminal, offline:

- **Ollama:** each model it has downloaded, such as *qwen2.5:0.5b (Ollama)*, runs as `ollama run <model>`. The models are read from Ollama's own folder (`%USERPROFILE%\.ollama\models`, or `OLLAMA_MODELS`), so its server needn't be running to list them. `ollama.exe` is found on the `PATH` or where its installer puts it (`%LOCALAPPDATA%\Programs\Ollama`). With Ollama installed and no models yet, the menu says so, and how to fetch one (`ollama pull` and a name).
- **llama.cpp:** each `.gguf` model gets a chat, *<model> (llama.cpp)*, run as `llama-cli -m <file>`, and a server, *<model> (llama.cpp server)*, run as `llama-server -m <file> --host 127.0.0.1 --port 8080`, which the [AI Assistant](#ai-assistant) finds by itself. llama.cpp is found on the `PATH`, in winget's links, or unzipped in `C:\llama.cpp`, `%USERPROFILE%\llama.cpp` or `%LOCALAPPDATA%\llama.cpp` (or their `bin`, `build\bin` or `build\bin\Release` folders). Models are found in Hugging Face's cache (`%USERPROFILE%\.cache\huggingface\hub`, or `HF_HUB_CACHE` or `HF_HOME`, where `llama-cli -hf` puts them), llama.cpp's own (`LLAMA_CACHE` or `%LOCALAPPDATA%\llama.cpp`), and a `models` folder beside llama.cpp or in your user folder. A model split into parts (`name-00001-of-00002.gguf`) is offered once, by its first part, and vision projectors (`mmproj`) are left out. llama.cpp sizes the model's context and how much of it goes on the GPU to fit the memory free.

The AI Agents page in Settings shows how many models each has.

**Command lines and flags:** *Command lines and flags...* in the tab's menu (also in the command palette, and a button on the AI Agents page in Settings) shows what each agent and model runs, and changes it:

- **Flags for every one of a kind:** for an agent (such as `--model opus` for Claude Code), for all of Ollama's models, all of llama.cpp's chats, or all of its servers (such as `-c 16384 --jinja`). They go at the end of each one's command line, inside the quotes of the `cmd` or `bash` that starts an agent from npm or in WSL. llama.cpp takes the last of an option given twice, so `--port 9000` there overrides the server's `--port 8080` (the AI Assistant then needs `http://127.0.0.1:9000` as its server's address).
- **A command line of its own** for any one entry, instead of its default and those flags. The box shows the command line the entry runs, wrapped and scrolled so a long one can be read to its end and any part of it copied; change it to give that entry its own. *Use default* puts the default back.

They are saved under `aiAgents` in `settings.json`, as `flags` (by agent id, `ollama`, `llamacpp`, `llamacpp-server`, or `custom:` and the id of one you added) and `commandLines` (by entry), and used for sessions opened from then on.

**Agents you add:** *Add an agent...* in the tab's menu (also in the command palette, and a button on the AI Agents page in Settings) puts one Termi-nous doesn't know in the tab:

- **Name:** as shown in the tab; two can't have the same one, nor one of the agents found by themselves.
- **Program:** its path (with *Browse...*, and `%VARIABLES%` allowed), or its name if it is on the `PATH`. It can be a program (`.exe`, `.com`) or a script (`.cmd`, `.bat`, run through `cmd`), and a name without an extension is tried with each. For a program inside WSL, give `wsl.exe` and options such as `-d Ubuntu -- bash -lic mytool`.
- **Options:** given to it each time it starts. Its flags in *Command lines and flags...* go after them.
- **Ask for a project folder to start it in:** on, it starts in a folder chosen when it opens, like the other agents; off, it opens at once.

The window shows what it will run as you type. One whose program can't be found is still kept, and shows in the menu as *(program not found)* until it is there. *Your agents...* lists those you added, to change or remove; removing one also drops its flags and command line. They are saved under `aiAgents` in `settings.json`, as `custom`.

Agents installed inside WSL are found when you choose *Look for agents in WSL* in the tab's menu or the command palette, because looking starts each distribution. What it finds is remembered, under `aiAgents` in `settings.json`. They run in a login shell, so that whatever sets up their `PATH`, such as nvm, has run.

## AI Assistant

*An overview. The full reference: [AI Assistant](plugins/assistant.md).*

`Ctrl+Shift+X` (or *AI Assistant* in the command palette) opens a chat with Claude (Anthropic), Gemini (Google) or a local model (Ollama, LM Studio, Foundry Local, llama.cpp) in a panel beside the terminal. Ask about commands, errors, scripts and tools; it knows which kind of session is active and its folder.

- Answers are shown as Markdown as they arrive: headings, **bold**, *italic*, `code`, lists, quotes, tables, rules and links (which open in your browser). Under each command in an answer (a code block for a shell, such as `bash`, `powershell` or `cmd`, or a one-line block with no language) is a **▶ Send to terminal** button, which types it at the prompt of the active session without pressing Enter (or put the caret on it and press Enter). From a block that shows a session (`$ ls` and its output) only the commands go. A risky command asks first, as *Type it* does, and so does one of several lines, as some shells run each line as soon as it arrives. While an answer arrives, the panel follows its end unless you have scrolled up to read.
- **Include the session's output** sends the selection, or else the last command as typed at its prompt and its output (where the shell marks its commands), or else the screen, with the question. Secrets in it are masked first, and the status line says how much was sent and how many secrets were masked. Without that box ticked, only what you type is sent.
- *AI: Explain the Last Command's Output* in the command palette sends the session's output, masked, and asks what it means and how to fix any error.
- *AI: Suggest a Command...* asks what you want to do and answers with one command and a short explanation. **Type it** puts the command at the prompt of the active session, without pressing Enter: you read it and run it yourself. A command that deletes, overwrites, forces, formats, shuts down, changes the registry or runs a downloaded script asks first. *Type it* also takes a one-line command from the last code block of a chat answer.
- **Let it run commands in this session** (the box in the panel, or *AI: Let the Assistant Run Commands in This Session* in the command palette) lets the assistant run commands itself in the session that is active when you tick it, and in that one alone, whichever session you are using later. Each command it wants to run is shown first, with why it wants it, and runs only if you click *Run it* (*Don't run it* is the default, and *Run it* can't be chosen for the first moment, so keys typed elsewhere can't run a command); a risky one (deleting, overwriting, forcing, formatting, shutting down, the registry, a downloaded script) says why. *Don't ask again in this chat* skips asking for the rest of the chat, in that session, for commands that only look at things, such as `ls` or `git status`; everything else still asks. A command must be one line of plain text, and is run only at an empty prompt: where the shell marks where its command starts, one still running or something typed at the prompt is refused; otherwise the question asks you to check. A command is typed into its session and Enter pressed, as you would; it is done when the shell shows its next prompt (where the shell marks its prompts), or else when the screen has been still for 2 seconds; with prompt marks but none coming and the screen still for 10 seconds (a command that started ssh, python or another shell, or waits for input), the assistant is told so. It is waited for up to 2 minutes. Its output, the end of it (12,000 bytes of UTF-8, about as many characters; 4,000 for a local model) with secrets masked, and its exit code, where the shell gives one, go back to the assistant, which may run another: up to 25 for each message you send. *Stop* ends the wait (the command is left running) and the commands left aren't run. Each command is written to `%APPDATA%\Termi-nous\assistant.log`, secrets masked, with the time, the session, and what came of it: `ran`, `ran (not asked)`, `declined`, `failed`, then `exit` with its exit code or `ended waiting` (never its output). In the same session it can also press keys, for interactive programs (an editor, a REPL, a program asking a question, a login): text typed as keystrokes and keys such as `Enter`, arrows, `Esc` and `Ctrl+C`, approved each time (*Press them* / *Don't press them*), with the screen sent back once it is still; and it can read the screen. See the [AI Assistant's reference](plugins/assistant.md#keys-the-assistant-presses). Untick the box, or close the session, to stop it. Without the box ticked, the assistant runs and presses nothing.

**Masked secrets:** private key blocks; API keys and tokens of known forms (Anthropic, OpenAI, GitHub, GitLab, AWS, Google, Slack, Stripe, JSON web tokens); `Authorization` and `Bearer` values; passwords in URLs (`https://user:password@...`); `--password` and similar options; and the values of settings named like password, secret, token or key (`DB_PASSWORD=...`, `"api_key": "..."`, `Password=...;` in connection strings). The same masking as *Save This Session as Text...* is used for everything taken from a session: the selection, the screen, the last command's output, the output of commands the assistant runs, and the session's folder and profile name, which go with each request (a token in a folder's name, or a password in a URL a remote shell reports as its folder). What you type into the panel yourself is sent as typed. Masking can't recognize every secret; leave the box unticked for output you wouldn't share.

**Settings:** *AI Assistant Settings...* chooses the provider and model (*List models* shows the ones your key can use) and takes the API key, which is kept in Windows Credential Manager (as `Termi-nous AI Anthropic` or `Termi-nous AI Gemini`), never in `settings.json`; *Forget the saved key* removes it. Without a saved key, `ANTHROPIC_API_KEY`, or `GEMINI_API_KEY` / `GOOGLE_API_KEY`, is used if set. The model starts as Claude Opus 5.5, or Gemini's latest Flash model (`gemini-flash-latest`), which the free tier includes; a Pro model needs billing turned on for the key. When a model's quota is used up, or the free tier doesn't include it, the panel says so. With Claude models that support it, a request the model's safety classifiers decline is answered by another Claude model chosen by Anthropic (server-side fallbacks), and the status line says so. Answers stream in as they are written; *Stop* ends one.

**Local models:** choose *Local model (Ollama, LM Studio, Foundry Local, llama.cpp)* as the provider to keep everything on a server you run, for private or offline work. With the server's address left empty, the assistant tries Ollama's (`http://127.0.0.1:11434`), then LM Studio's (`http://127.0.0.1:1234`), then Foundry Local's (`http://127.0.0.1:5272`), then llama.cpp's `llama-server` (`http://127.0.0.1:8080`; start one for a model from the [AI Agents](#ai-agents) tab), and uses the first that answers with a list of models: another web server on one of those ports isn't taken for one; enter another address (`http://gpu-box:11434`, `https://host/ollama`, `[::1]:1234`; a whole endpoint pasted in, such as `.../v1/chat/completions`, works too) for a server elsewhere. For ONNX Runtime models through Microsoft's Foundry Local, run `python tools\foundry_local_server.py` (needs Python 3.11+ and `pip install foundry-local-sdk`; pass a model alias, `--gpu` for a GPU or NPU variant, or `--list` to see the catalog). While it runs, it writes `%APPDATA%\Termi-nous\foundry-local.json` with its listening address and loaded model so Termi-nous picks the loaded model by default instead of the first entry in Foundry Local's catalog, and removes the file when stopped. With no model chosen, it uses that served model (when present in the server's list) or else the server's first model; *List models* shows them all (embedding models left out). Requests go through the OpenAI-compatible API (`/v1/chat/completions`, streamed). No key is needed; one entered is kept as `Termi-nous AI Local` and sent as a bearer token (LM Studio's server can ask for one). A local model's server is always reached directly, never through a proxy, and redirects aren't followed. At most 8,000 characters of session output are sent to a local model (24,000 to Claude and Gemini), as Ollama's default context is small and cuts what doesn't fit from the front; for more, raise it with `OLLAMA_CONTEXT_LENGTH`. A model that writes its reasoning between `<think>` and `</think>` at the start of its answer has that left out (and if it never closes the block, the panel says there was no answer). The panel says when nothing answers, when the server has no models yet (`ollama pull` and a name fetches one), when a Foundry Local catalog model hasn't been loaded, or when the server doesn't have the one chosen.

```jsonc
"assistant": { "provider": "anthropic", "anthropicModel": "claude-opus-5-5", "geminiModel": "",
               "localServer": "http://127.0.0.1:11434", "localModel": "llama3.2:latest" }
```

## Output Inspector

*An overview. The full reference: [Output Inspector](plugins/inspector.md).*

`Ctrl+Shift+I` (or *Inspect Output (JSON, YAML, CSV)* in the command palette) reads the session you are in and shows what it finds in a panel beside the terminal:

- **What it reads:** what is selected; or else the last command's output, where the shell marks its commands (OSC 133 shell integration); or else the screen, and the whole scrollback if nothing on the screen reads. The list at the top chooses one of them instead.
- **What it understands:** JSON (also with a prompt or other text around it, and JSON Lines, one value a line), YAML (the block and flow forms programs print, several documents, comments, block text; anchors and tags are dropped), CSV and other delimited text (commas, tabs, semicolons, pipes and Markdown tables, with quoted fields), tables lined up in columns, as `docker ps`, `kubectl get` and PowerShell's tables print them, and Markdown, such as AI agents and documentation print (an outline of its sections by heading, with their paragraphs, lists, code blocks, quotes and tables). A prompt and the command just before, and the next prompt after, are left out. The second list makes it read one format only. Markdown with a heading at the top and only `key: value` lines under it reads as YAML (where `#` starts a comment); choose *Markdown* in the second list to read it as Markdown.
- **The tree** opens a level at a time and starts with the first level open. **The table** shows CSV and column tables, a list of objects (or the first one inside an object, such as kubectl's `items`), and the first table in Markdown, up to eight levels down; click a column to sort it, numbers as numbers.
- **The filter** keeps what matches: in the tree, the matching values and the branches that lead to them; in the table, the rows.
- **Variable dumps and Pretty-print:** a value as Python, Node (`console.log`) or PHP (`print_r`, `var_dump`, `var_export`) prints it shows in the text view, coloured; right-click *Pretty-print* lays it out a line per item, and indents JSON.
- **Copying:** `Ctrl+C`, or right-click: a value, its path as jq writes it (such as `.items[1].name`), or a branch as JSON; in the table, the selected rows, tab-separated or as CSV.

`Refresh` reads again, and `Esc` or the close button puts it away. The panel shares the right of the window with the remote files sidebar: the latest one opened is shown, and closing it brings back the one under it.

## DOSBox

*An overview. The full reference: [DOSBox](plugins/dosbox.md).*

The *DOSBox* tab offers each of DOSBox Staging, DOSBox-X and DOSBox that is installed. Starting one asks which folder to mount as `C:`: the folder of the session you are in, a recent one, or *Choose a folder...*. *Add a game...* saves a game: its folder, a name, and the DOS commands to start it with, such as `KEEN1`; it is then started from the tab in one step.

DOSBox's window is shown in its pane, in place of a terminal: it follows the pane's size, hides with its tab, and has the keyboard while its pane is the active one. The global shortcuts, such as `Ctrl+Alt+~` and `Ctrl+Alt+F1` to `F12`, still work while it does. *Pop Out or Put Back the Window in This Pane* in the command palette makes it a window of its own, for full screen with `Alt+Enter` for example, and puts it back. DOSBox Staging starts hidden, so its window never shows anywhere but in the pane. DOSBox-X and the original DOSBox can't start hidden, so they start over Termi-nous's window, which they leave a moment later for the pane. DOSBox-X draws through OpenGL so that it fills the pane, and isn't asked for a working folder on its first run. The original DOSBox draws through OpenGL at the pane's size when it starts (it doesn't follow later changes in size); it reads your own `dosbox-0.74-3.conf` as usual, and its `stdout.txt` and `stderr.txt` go to a folder in your temporary files rather than the game's. It is started with SDL's `windib` driver (unless `SDL_VIDEODRIVER` says otherwise), since its usual DirectInput keyboard doesn't reach a window shown inside another. Closing the tab closes DOSBox, the session ends when DOSBox does, and closing Termi-nous closes it too. With `"embed": false` under `dosbox`, it runs in its own window instead, tied to its tab, and `Enter` in the pane brings it to the front.

Games can also be written in `settings.json`, with a configuration file, more drives (a folder, a folder as a CD-ROM, or a CD image), and a DOSBox of their own. A DOSBox that isn't found where installers put it can be named under `emulators`:

```jsonc
"dosbox": {
  "emulators": [{ "id": "portable", "name": "Portable DOSBox", "path": "D:\\Tools\\dosbox\\dosbox.exe" }],
  "games": [{
    "name": "Doom",
    "folder": "D:\\DOS\\DOOM",
    "conf": "D:\\DOS\\doom.conf",        // optional
    "emulator": "staging",                // staging, x, dosbox or an id from "emulators"; the first found if left out
    "mounts": [{ "drive": "D", "path": "D:\\ISO\\doom.iso", "type": "iso" }],  // dir, cdrom or iso
    "commands": ["DOOM"],
    "exitAfter": true                     // close DOSBox when the commands end
  }]
}
```
