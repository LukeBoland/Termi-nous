# Letting AI agents control Termi-nous

An AI agent, such as Claude Code or Codex CLI, can work in Termi-nous for you: open tabs, run commands, read what they print, and change settings. It is off until you turn it on, and each agent needs a code from you before it can do anything.

## Turning it on

1. Open the command palette (`Ctrl+Shift+P`) and choose *AI Agent Access...*.
2. Choose *Turn access on*.
3. Choose *Copy what to tell your agent*, and paste it where you talk to the agent. It tells the agent where to find its instructions.

The agent must run on this PC, under your own Windows account, and be able to run commands. Nothing else needs installing.

### As a skill

The instructions are also a skill, for agents that load skills. An agent that has it knows when and how to use Termi-nous without being told each time. It is `SKILL.md`, next to `termi-nous-agent.exe`, from version 0.1.28.

Agents look for skills in folders of their own, so copy the file there. Run the command for your agent in PowerShell. If Termi-nous isn't in `C:\Program Files\Termi-nous`, change that part.

**Claude Code:**

```powershell
Copy-Item 'C:\Program Files\Termi-nous\SKILL.md' (New-Item -ItemType Directory -Force "$HOME\.claude\skills\termi-nous")
```

**Codex, Gemini CLI, GitHub Copilot CLI, Antigravity, Cursor, OpenCode, Goose, Qwen Code and OpenClaw** all read one shared folder, so one copy does for all of them:

```powershell
Copy-Item 'C:\Program Files\Termi-nous\SKILL.md' (New-Item -ItemType Directory -Force "$HOME\.agents\skills\termi-nous")
```

| Agent | Folder for your own skills | What its makers say |
|---|---|---|
| Claude Code | `~/.claude/skills` | [Skills](https://code.claude.com/docs/en/skills) |
| Codex | `~/.agents/skills` | [Build skills](https://learn.chatgpt.com/docs/build-skills) |
| Gemini CLI | `~/.agents/skills` or `~/.gemini/skills` | [Agent Skills](https://geminicli.com/docs/cli/skills/) |
| GitHub Copilot CLI | `~/.agents/skills` or `~/.copilot/skills` | [Adding skills](https://docs.github.com/en/copilot/how-tos/copilot-cli/customize-copilot/add-skills) |
| Antigravity (app, IDE and CLI) | `~/.agents/skills` or `~/.gemini/config/skills` | [Agent skills](https://antigravity.google/docs/skills) |
| Cursor | `~/.agents/skills` or `~/.cursor/skills` | [Agent Skills](https://cursor.com/docs/skills) |
| OpenCode | `~/.agents/skills`, `~/.claude/skills` or `~/.config/opencode/skills` | [Agent Skills](https://opencode.ai/docs/skills) |
| Goose | `~/.agents/skills` or `~/.claude/skills` | [Using skills](https://github.com/block/goose/blob/main/documentation/docs/guides/context-engineering/using-skills.md) |
| Qwen Code | `~/.agents/skills` or `~/.qwen/skills` | [Agent Skills](https://github.com/QwenLM/qwen-code/blob/main/docs/users/features/skills.md) |
| OpenClaw | `~/.agents/skills` or `~/.openclaw/skills` | [Skills](https://docs.openclaw.ai/tools/skills) |
| Hermes | Its own, or `~/.agents/skills` once that is under `external_dirs` in its `config.yaml` | [Skills](https://hermes-agent.nousresearch.com/docs/user-guide/features/skills) |

`~` is your user folder, such as `C:\Users\you`. The file goes in a folder called `termi-nous` inside the one in the table, and keeps the name `SKILL.md`. Copy it to one of an agent's folders, not to each.

- **To check it,** start the agent anew and ask it *Which skills do you have?*, or use its own list: `/skills` in Claude Code and Codex, `gemini skills list`, or `/skills list` in GitHub Copilot CLI.
- **For another agent,** look for *skills* in its documentation. One that has none can still use Termi-nous: choose *Copy what to tell your agent*, as above.
- **After updating Termi-nous,** copy the file again.
- **To remove it,** delete the `termi-nous` folder you copied it to.

The skill lets nobody in: access still has to be on, and an agent still needs a code.

## Letting an agent in

1. The agent asks to connect, and Termi-nous shows a window with its name and a code, such as `K7QM-2XRA`.
2. If you asked for this, type the code to the agent, where you talk to it, or choose *Copy Code* and paste it there. If you didn't, choose *Don't Connect*.

The code works once, for two minutes. After three wrong tries it stops working.

*Copy Code* keeps the code out of the clipboard's history and off your other devices, but until it is used, **any program on this PC can read it from the clipboard, the agent too**. So choose it only when you want that agent in. Like *Allow*, only your own mouse, keyboard or touch can press it.

**Why you carry the code:** the agent can run programs as you, so a *Yes* button alone would be easier for it to get round. Termi-nous shows the code only to you, and only you can give it to the agent. The window is left out of screenshots and screen sharing, so **on a shared or remote screen it looks black or is missing**: read it on the PC itself. Screen readers can't read the code either.

## What it can do, and what it asks

Once in, an agent can read your sessions, open and close its own, and type into ordinary ones, without asking each time. Termi-nous asks you first when it wants to:

- type into a session marked PROD, or one running as administrator. You see exactly what would be typed;
- open a production session or an administrator shell;
- close a session it didn't open;
- change hosts, workspaces and most settings, or choose a command that types, saves, sends or deletes something.

Choose *Don't Allow*, *Allow Once*, or the third button, which allows everything of that kind until the agent disconnects, without asking again. Its name says what: *Allow All Typing Here Until It Disconnects*, for example, covers **any** command in that session, a restart or a deletion too, not only the one shown. To take it back, disconnect the agent.

No answer in a minute means no. Only your own mouse, keyboard or touch can allow something; a program that clicks the button can't, and neither can an on-screen keyboard or remote-control program.

An agent never gets your saved passwords. It can't open the Secret Vault or the password managers, remove a PROD mark, or turn agent access on. Text that looks like a password or key is replaced with `[REDACTED]`, but this goes by what it looks like, so don't show secrets in a session an agent reads.

## Seeing and stopping agents

While an agent is connected, the tab bar shows *AI agent:* and its name, and the notification area icon's tooltip names it too. Click the mark, or choose *AI Agent Access...*, to:

- disconnect one agent. It can't come back without a new code;
- disconnect all of them and turn access off.

What an agent has already started goes on running in its tab. An agent is also disconnected when Termi-nous closes, after an hour without doing anything, and after 12 hours.

## What this doesn't protect against

- **A harmful program running as you.** It could already read your files and change Termi-nous itself. The code and the questions are there to keep an agent honest, not to contain malware.
- **Servers you haven't marked.** Termi-nous asks before typing into sessions marked PROD. If an agent types `ssh` to a live server in an ordinary tab, it can't tell. Mark your live hosts as production.
- **What the agent does elsewhere.** Its own shell and files are outside Termi-nous. Set its permissions in the agent itself.

## How it works

Agents run `termi-nous-agent.exe`, next to `Termi-nous.exe`. It talks to Termi-nous over a named pipe that only your Windows account on this PC can open, and that doesn't exist while access is off. An agent that is let in gets a key, which Termi-nous keeps in memory only. What agents are told is in the [guide for AI agents](agent-guide.md).

The setting is `agentAccess` in `settings.json`, `false` unless you turn it on.
