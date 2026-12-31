# AI Assistant: help

How to use each part of the AI Assistant plugin, what to type in its settings, and what it is good for. The [reference](../../docs/plugins/assistant.md) has the full details.

**What leaves this PC:** what you type, and the session's output if you include it, go to the provider you chose. Secrets are masked by how they look, which can miss some. With a local model, nothing leaves the server you named.

## What it's good for

- Finding out what an error means, and how to put it right.
- Getting a command you can describe but not remember.
- Letting it work through a job in one session, while you approve each step.
- Doing any of these with a local model, for work that must stay on your network.

## How to use each function

| To do this | Do this |
|---|---|
| Open or close the panel | `Ctrl+Shift+X`. Each terminal has a chat of its own. |
| Ask a question | Type it and press `Enter`. `Shift+Enter` starts a new line. |
| Show it what is on the screen | Tick *Include the session's output (secrets masked)*. Select some text first to send only that. |
| Explain an error | *AI: Explain the Last Command's Output* in the command palette. |
| Get a command | *AI: Suggest a Command...*, describe what you want, *Suggest*. |
| Use a command it gave | *Send to terminal* under it, or *Type it*. It is typed at the prompt; you press `Enter`. |
| Let it run commands | Tick *Let it run commands in this session (you approve each one)*, or choose *AI: Let the Assistant Run Commands in This Session* in the command palette. For each command you choose *Run it* or *Don't run it*. |
| Let it use a program that asks things | With the same box ticked, it can also press keys and read the screen. You approve the keys too. |
| Take that back | Untick the box, or *AI: Stop the Assistant Running Commands*. |
| Stop an answer or a wait | *Stop*. A command already started goes on running. |
| Start again | *New chat*. Chats aren't saved. |
| Choose the model or key | *AI Assistant Settings...*. *List models* shows what your key or server offers. |
| Remove a saved key | *Forget the saved key* in the same window. |

Read each command before you approve it. *Don't ask again in this chat* skips the question only for commands that just look at things, such as `ls` or `git status`. Anything else, and every key it wants to press, still asks.

## Settings: correct and incorrect values

*AI Assistant Settings...*, or `assistant` in `settings.json`.

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| *Provider* / `provider` | `"anthropic"`, `"gemini"`, `"local"` | `"claude"`, `"ollama"` | Anything else is read as `"anthropic"`, so `"ollama"` would send your questions to Claude. |
| *Model* / `anthropicModel`, `geminiModel`, `localModel` | an id from *List models*, such as `gemini-flash-latest` or `llama3.2:latest`; empty | `Gemini Flash` | The id, not the name people use. Empty picks one. |
| *Server* / `localServer` | `http://127.0.0.1:11434`, `localhost:1234`, `https://host/ollama`, `[::1]:1234` | `ftp://host`, `http://me:pw@host`, `http://host?x=1`, `::1:1234` | An `http` or `https` address, with no user name or query. IPv6 goes in brackets. |
| *API key* | pasted in the box | in `settings.json` | The box keeps it in Windows Credential Manager. A key in `settings.json` isn't read, and anyone with the file could use it. |

The usual local addresses are 11434 for Ollama, 1234 for LM Studio, 5272 for Foundry Local and 9931 for llama.cpp (8080 in older versions). Leave *Server* empty and the assistant looks at these.

```json
"assistant": { "provider": "local", "localServer": "http://127.0.0.1:11434", "localModel": "llama3.2:latest" }
```

## If something goes wrong

| What you see | What to do |
|---|---|
| *No key yet.* | Paste a key in the settings, or set `ANTHROPIC_API_KEY` or `GEMINI_API_KEY` and restart Termi-nous. |
| The key is refused | It was mistyped or revoked, or belongs to the other provider. Paste it again. |
| The model isn't found | Use *List models* and pick one. |
| No local server is found | Start it and load a model. In LM Studio, turn on its server under *Developer*. |
| *Let it run commands* does nothing useful with a local model | Small models often can't use tools. Try a larger one. |
| It says the prompt isn't empty | Finish or clear what is typed at the prompt, then ask again. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times. Your questions and the answers aren't written there.
