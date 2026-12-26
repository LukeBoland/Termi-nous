# Everything Search: help

How to use the Everything Search plugin, what to type in its setting, and what it is good for. The [reference](../../docs/plugins/everything.md) has the full details.

## What it's good for

- Finding any file on every drive as you type, by part of its name.
- Putting a long path into a command without typing it.
- Going to a file's folder, or opening a session there.

You need [Everything](https://www.voidtools.com/) installed and running. Without it, *Find Files* still works, with Windows Search and the current folder.

## How to use each function

| To do this | Do this |
|---|---|
| Start Everything | *Start Everything* in the command palette. |
| Use Windows Search instead | *Disable Everything Search* on its page in Settings. *Enable Everything Search* puts it back. |
| Search | `Ctrl+Shift+J`, then type part of a name. |
| Put a path into the terminal | Choose the result, *Insert path*. It is quoted for the shell in use. |
| Do something else with it | *Open*, *Show in folder*, *Copy path*, *New session there*, and in an SSH session *Upload to SFTP*. |

### What to type in the search box

| Correct | Finds | Incorrect | Why |
|---|---|---|---|
| `report 2026` | names with both words, in any order | `report AND 2026` | A space already means *and*. |
| `"annual report"` | the words together | `'annual report'` | Double quotes. |
| `ext:log` | files ending in `.log` | `ext: log` | No space after the colon. |
| `ext:jpg;png` | either ending | `ext:jpg,png` | A semicolon between them. |
| `folder:src` | folders only | | |
| `path:projects *.sln` | part of the whole path, and a pattern | | |
| `size:>100mb` | big files | `size > 100 mb` | One word, without spaces. |
| `report !draft` | names without *draft* | `report -draft` | An exclamation mark leaves out. |

At most 200 results are shown. Type more to narrow them down.

## Settings: correct and incorrect values

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| `everything.useEverything` | `true`, `false` | `"false"`, `0` | Without quotes. Anything that isn't `true` or `false` counts as `true`. |

```json
"everything": { "useEverything": false }
```

Set it to `false` to keep using Windows Search even while Everything runs.

## If something goes wrong

| What you see | What to do |
|---|---|
| *Search provider: Windows Search* though Everything is installed | It isn't running, or `useEverything` is `false`. |
| *Start Everything* can't find it | It is installed somewhere other than Program Files. Start it yourself: searching works all the same. |
| A new file isn't found | Its drive isn't in Everything's index. Add it in Everything's own options. |
| Everything 1.5 alpha runs, but isn't used | It runs under an instance name of its own, which the plugin doesn't look for. Use Everything 1.4, or run 1.5 without an instance name. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
