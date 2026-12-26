# Output Inspector: help

How to use each part of the Output Inspector plugin, what it reads and doesn't, and what it is good for. The [reference](../../docs/plugins/inspector.md) has the full details.

## What it's good for

- Reading what `kubectl get -o json`, `curl`, `aws`, `az` or `docker inspect` prints, as a tree you can open and close.
- Copying one value, or the path to it, out of a big answer.
- Turning column output such as `docker ps` or `Get-Process` into a table you can filter and copy to a spreadsheet.
- Reading an AI agent's Markdown answer laid out, with its code coloured.

## How to use each function

| To do this | Do this |
|---|---|
| Inspect the last output | `Ctrl+Shift+I`. It takes the selection, or the last command's output, or the screen. |
| Inspect only part of it | Select that part first. |
| Choose what it reads | The first list: *Selection*, *Last command's output*, *Screen* or *Whole session*. |
| Choose how it reads it | The second list, when *Any format* guesses wrong. |
| Change the view | The third list: *Tree*, *Table* or *Text*. |
| Find something | Type in *Filter*. |
| Copy | `Ctrl+C` for what is selected, or right-click for more. |
| Read again after new output | *Refresh* (`Alt+R`). |
| Close it | `Esc`, or *Close the Output Inspector* in the command palette. |

## What it reads, and what it doesn't

| Format | Correct | Incorrect | Why |
|---|---|---|---|
| JSON | `{"a": 1}` | `{"a": 1,}`, `{"a": 1} // note` | Strict JSON: no comma at the end, and no comments. |
| JSON Lines | one object on each line, two or more | an object spread over lines, next to others | Each line is read by itself. |
| YAML | a list or mapping of two entries or more | a single `key: value` line | Choose *YAML* in the second list to read just one. |
| CSV | a header row, and the same number of fields in every row | a row with one field missing | A field that holds the delimiter goes in double quotes. |
| Columns | columns lined up under their headers | a column without a header | Each one needs a name. |
| Markdown | headings, lists, code blocks | one plain paragraph | Choose *Markdown* to read any text as Markdown. |

## Settings

It has none in `settings.json`: it follows Termi-nous's theme. Its shortcuts can be changed:

| Correct | Incorrect | Why |
|---|---|---|
| `"keybindings": { "inspector.inspect": "ctrl+alt+i" }` | `{ "inspect": "ctrl+alt+i" }` | The name includes the plugin's: `inspector.inspect`, `inspector.close`. |

## If something goes wrong

| What you see | What to do |
|---|---|
| *Nothing in ... reads as JSON, YAML, ...* | Select just the data, without the prompt, or choose the format yourself. |
| Only the end of a long answer | The rest has scrolled away. Choose *Whole session*, or run the command again. |
| It reads the screen, not the command's output | The shell doesn't mark its commands. Turn on shell integration (see [Shell integration](../../docs/using.md#shell-integration-and-folding-output)). |
| Long lines come out broken | The program cut them to the window's width. Ask it for JSON, or widen the window. |
| *There is no session to inspect.* | Open one first. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
