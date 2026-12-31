# AI Agents: help

How to use each part of the AI Agents plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/agents.md) has the full details.

## What it's good for

- Starting Claude Code, Codex, Gemini CLI, Copilot CLI, Aider and others in the right project folder, without `cd`.
- Agents that live inside WSL, listed beside the Windows ones.
- Chatting with a local model through Ollama or llama.cpp, or running a llama.cpp server for the AI Assistant.
- Always starting an agent with the same flags.
- Putting a tool of your own in the same menu.

## How to use each function

| To do this | Do this |
|---|---|
| Start an agent | Open the *AI Agents* tab's menu, choose it, then choose a folder: *current*, *recent*, *home* or *Choose a folder...*. |
| Chat with a local model | Choose the model in the menu, such as *qwen2.5:0.5b (Ollama)*. Ollama's and llama.cpp's downloaded models are listed. |
| Find agents inside WSL | *Look for AI Agents in WSL* in the command palette. It starts each distribution, so it can take a minute. What it finds is remembered. |
| Give every session of an agent or kind of model the same flags | *AI Agents: Command Lines and Flags...*, choose the entry, type them in the *Flags* box. |
| Give one model or entry extra flags of its own | In the same window, type them in *Extra flags for ... only*. They go after the group's flags and keep the default command line. |
| Change one entry's whole command line | In the same window, edit *Command line for ...* (flags above are then ignored for that entry). *Use default* puts it back. |
| Add an agent it doesn't know | *AI Agents: Add an Agent...*: a name, the program, and any options. *It runs* shows the result as you type. |
| Change or remove one you added | *AI Agents: Your Agents...*. *Remove* doesn't ask first; *Cancel* undoes it. |
| Mend an agent marked *fix* | Choose it to see what is wrong with its program, and reinstall it. |

Changes apply to sessions opened from then on.

## Settings: correct and incorrect values

### An agent you add (*Add an Agent...*, or `aiAgents.custom` in `settings.json`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Name* / `name` | `My Tool` | `Claude Code`, empty, over 64 characters | Not one the plugin already knows, or one you added. |
| *Program* / `path` | `C:\Tools\mytool.exe`, `wsl.exe` | `C:\Tools\mytool.py`, `mytool.exe --fast` | A `.exe`, `.com`, `.cmd` or `.bat`, or its name on the `PATH`. Its options go in *Options*. |
| *Options* / `options` | `--model small`, `-d Ubuntu -- bash -lic mytool` | an API key | They are kept in `settings.json` as plain text. |
| *Ask for a project folder* / `projectFolder` | `true`, `false` | `"no"` | Turn it off for a tool that doesn't care where it starts. |
| `id` | left out | `My Tool!` | Made from the name. Only `a` to `z`, `0` to `9` and `-`. |

### Flags and command lines (`aiAgents.flags`, `aiAgents.entryFlags`, `aiAgents.commandLines`)

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `flags`: the key | `"claude"`, `"ollama"`, `"llamacpp-server"`, `"custom:my-tool"` | `"Claude Code"` | The agent's or group's id, not its name. |
| `flags`: the value | `"--model opus"` | `"claude --model opus"` | Only the flags: the program is already there. |
| `entryFlags`: the key | `"llamacpp-server:qwen3-0.6b-q8_0"`, `"native:claude"` | `"claude"` | The kind, then the id (same keys as `commandLines`). |
| `entryFlags`: the value | `"--chat-template-file C:\\t\\qwen.jinja"` | the whole command line | Extra flags for that one entry, added after its group's flags. |
| `commandLines`: the key | `"native:claude"`, `"ollama:qwen2.5:0.5b"` | `"claude"` | The kind, then the id. |
| `commandLines`: the value | the whole command line, a path with spaces in quotes | only the flags | It replaces everything, all flags included. |

`recentFolders` and `wsl` are written for you. Leave them alone.

```json
"aiAgents": {
  "flags": { "claude": "--model opus" },
  "custom": [ { "id": "my-tool", "name": "My Tool", "path": "C:\\Tools\\mytool.exe", "options": "--alpha 1" } ]
}
```

## If something goes wrong

| What you see | What to do |
|---|---|
| *No AI agents found* | None is installed where the plugin looks. Check that its command works in a new PowerShell session, or add it yourself. |
| *(broken install)* | The program isn't one Windows can run, often because an npm install didn't finish. Reinstall it. |
| *There is no such program* or *It isn't on the PATH* | Correct the path, or use *Browse...*. |
| *(not read from settings.json)* | An entry under `custom` breaks a rule above. Choose the row to see which. |
| *Ollama: no models yet* | Fetch one, such as `ollama pull llama3.2`. |
| A second llama.cpp server won't start | Both want port 8080. Add `--port 8081` to one, and give that address to the AI Assistant if it uses it. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
