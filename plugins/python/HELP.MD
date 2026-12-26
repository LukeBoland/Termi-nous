# Python: help

How to use each part of the Python plugin, what goes in its settings, and what it is good for. The [reference](../../docs/plugins/python.md) has the full details.

## What it's good for

- A quick `>>>` prompt for sums, dates, or trying a line of code.
- Checking how the same code behaves in each version you have.
- A conda environment's Python with its packages, without activating it first.
- Finding out which Pythons are installed on this PC, and where.

For a project's virtual environment, open a shell in the project and run its `Scripts\python.exe`.

## How to use each function

| To do this | Do this |
|---|---|
| Open a Python | Open the *Python* tab's menu and choose a version. The newest is first. |
| Find Pythons inside WSL | *Look for Python in WSL* in the menu or the command palette. It starts each distribution, so it can take a while. |
| See where each one is | **Settings > Python**. |
| Leave | `exit()`, or close the tab. |

A Python installed in Windows shows the next time you open the menu. One installed in WSL shows after you look again.

## Settings: correct and incorrect values

*Look for Python in WSL* writes `python.wsl` for you, so you rarely need to touch it. An entry that breaks a rule isn't used.

| Setting | Correct | Incorrect | Why |
|---|---|---|---|
| the distribution | `"Ubuntu"` | `"ubuntu 24.04"`, one that is no longer installed | As `wsl -l` shows it: letters, digits, `.`, `_` and `-`. |
| `version` | `"3.14.4"` | `"latest"` | The version's numbers. |
| `path` | `"/usr/bin/python3.14"` | `"~/bin/python3"`, `"C:\\Python314\\python.exe"`, `"/opt/my python/python3"` | A full Linux path, without spaces or `..`. |

```json
"python": { "wsl": { "Ubuntu": [ { "version": "3.14.4", "path": "/usr/bin/python3.14" } ] } }
```

## If something goes wrong

| What you see | What to do |
|---|---|
| *No Python found. ...* | Install one from <https://www.python.org/> or the Microsoft Store. |
| Your virtual environment isn't listed | They aren't looked for. Start it from a shell. |
| A Python you removed still shows | It was found in WSL. Look in WSL again. |
| A distribution didn't answer | Open a WSL session in it to see that it starts, then look again. |

*Open Error Log* in the command palette shows the reasons for recent failures, with their times.
