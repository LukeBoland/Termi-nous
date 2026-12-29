# Output Inspector

The Output Inspector reads structured text out of the session you are in and shows it in a panel on the right of the window. It understands JSON (also JSON Lines), YAML, CSV and other delimited text, tables lined up in columns (as `docker ps`, `kubectl get` and PowerShell's `Format-Table` print them), and Markdown. You see it as a tree that opens a level at a time, as a table you can sort, or as text: Markdown laid out as the CommonMark specification says (with GitHub's tables, task lists and strikethrough), and code coloured by its language. There is a filter, and you can copy values, jq paths, JSON, rows, text and HTML.

New to it? Its [help](../../plugins/inspector/HELP.MD) says how to do each thing, which values to give its settings and which not to, and what it is good for.

It is the plugin `inspector.dll`, listed as *Output Inspector* in **Settings > Plugins**. It adds two commands to the command palette, the shortcut `Ctrl+Shift+I`, and a page of its own in Settings. It has no tab, no sessions and no settings of its own in `settings.json`.

## Requirements

- Termi-nous with `inspector.dll` in its `plugins` folder, loaded (ticked in **Settings > Plugins**).
- A session open in the window. With none, it says *There is no session to inspect.*
- To read *Last command's output*, a shell that marks its commands (OSC 133 shell integration). Without it, the inspector reads the screen instead.

Nothing else needs to be installed.

## Using it

Press `Ctrl+Shift+I` (or choose *Inspect Output (JSON, YAML, CSV)* in the command palette, or *Inspect Active Output* on its Settings page). The panel opens beside the terminal, reads the session, and shows what it found. The keyboard goes to the tree or the table.

### What it reads

The first list at the top of the panel chooses the text:

| Choice | What it reads |
|---|---|
| *Automatic* | What is selected; or else the last command's output, where the shell marks its commands; or else the screen. If nothing on the screen reads as anything, it tries the whole session (scrollback and screen) too. |
| *Selection* | What is selected in the session. |
| *Last command's output* | The output of the last command, where the shell marks its commands (OSC 133). |
| *Screen* | What is on the screen. |
| *Whole session* | The scrollback and the screen. |

Each time the panel opens with `Ctrl+Shift+I`, the list goes back to *Automatic* and the filter is emptied. Choosing another source reads again at once. The status line at the bottom says which text was read, such as *from the last command's output*.

### What it understands

The second list chooses the format. *Any format* (the default) tries them in this order and takes the first that fits:

First, if the text is one fenced code block and nothing else (a line such as ```` ```yaml ````, the code, and ```` ``` ````, as AI agents print files), what is inside the block is read instead: as the fence's language says (`yaml`/`yml`, `json`/`jsonc`, `jsonl`/`ndjson`, `csv`/`tsv`), else as whatever it reads as by the order below. The closing fence may be missing, for a selection that stops short of it. The status line then says, for example, *(inside a yaml code block)*. If the code inside doesn't read, the block is read as Markdown. Two or more blocks are left to the order below.

1. **JSON:** strict JSON. If the whole text isn't JSON, it looks for the biggest object or array that starts a line, so a prompt and command before it, or text after it, are left out. If every non-blank line is an object or array of its own (two or more), it reads as **JSON Lines**: an array of them.
2. **Variable dumps:** one value as Python prints it (`repr`, `print(d)`: `{'a': 1, 'b': None}`), as Node prints it (`console.log`, `util.inspect`: `{ a: 1, b: undefined }`, `Map(2) { ... }`, `[Object]`), or as PHP's `print_r` (`Array ( [a] => 1 )`), `var_dump` (`array(1) { ["a"]=> int(1) }`) or `var_export` (`array ( 'a' => 1, )`) print it. It must be brackets from start to end, with at most a short name before them (such as `Map(2)` or `object(Foo)#1 (2)`) on the same line, and something JSON doesn't have: `None`/`True`/`False` or single-quoted strings (Python); `undefined`, unquoted keys, `[Object]` or spaces inside the brackets (Node); `Array (`, `array(`, `object(` or `=>` keys (PHP). Up to three lines before and after it (a prompt and the command) are left out, even when the dump is one line. It shows in the *Text* view, coloured as its language; the status line says which, such as *Variable dump (Python)*.
3. **CSV and other delimited text:** commas, tabs, semicolons or pipes, with `"quoted"` fields (which may hold the delimiter, `""` and line breaks). The first row is the header. It needs at least two columns and two rows, and every row (except blank ones) must have the header's number of fields. Where more than one delimiter fits, the one giving the most columns wins. A Markdown table (`| a | b |` with a `|---|---|` line) reads this way too. Spaces around fields are trimmed, except in tab-separated text.
4. **Markdown**, when it clearly is Markdown: at least two headings, code fences or tables between them, and at least three blocks.
5. **YAML:** block mappings and sequences, flow `[...]` and `{...}`, plain, quoted and block (`|`, `>`) scalars, comments, a leading `---`, and several documents (which become a list of them). Anchors (`&a`) and tags (`!t`) are dropped; aliases (`*a`) are kept as text. To count as YAML it must be a mapping or list with at least two entries, or one entry that holds more; a single `key: value` line isn't enough.
6. **Markdown**, more loosely: one heading, code fence or table, and at least two blocks; or a code fence on its own.
7. **Columns:** a header and rows lined up under it, with columns separated by two or more spaces, or by single spaces where every line has a space in the same place. PowerShell's line of dashes under the header is skipped. Every column needs a name in the header.

For all formats but JSON and Markdown, if the whole text doesn't read, up to three lines are dropped from the start (a prompt and the command) and up to three from the end (the next prompt), six in all, and it tries again. For Markdown, a last line ending in `>`, `$`, `#` or `%` (a prompt) is left out. When text around what was found is left out, the status line says *(other text around it left out)*.

Choose *JSON*, *YAML*, *CSV*, *Columns*, *Markdown* or *Variable dump* in the second list to read that format only. Asked for by name, YAML accepts a mapping or list of one, and Markdown accepts any text with at least one block. A single fenced code block asked for as *Markdown* shows as one `code (yaml)` block; asked for as any other format, its inside is read as that format. Markdown with a heading at the top and only `key: value` lines under it reads as YAML under *Any format* (YAML takes `#` as a comment); choose *Markdown* to read it as Markdown.

**How Markdown is shown:** in the *Text* view (where it opens), laid out; see [The text view](#the-text-view). In the *Tree* view, as an outline. Each heading (`#` to `######`, or a line underlined with `===` or `---`) becomes a section, keyed by its text, holding what follows it at its level. Inside a section: paragraphs (key `paragraph`), lists (key `list`; `-`, `*`, `+`, `1.` and `1)` items, nested by indentation, an item with items under it becoming a list headed by its own text), fenced code blocks (key `code`, or `code (python)` with the fence's language), quotes (key `quote`) and tables (key `table`: a list of rows, each keyed by the header). Horizontal rules are skipped.

If nothing reads, the status line says *Nothing in the screen reads as JSON, YAML, CSV, columns, Markdown or a variable dump.* (naming the text it read).

### The tree

JSON, JSON Lines, YAML and Markdown are shown as a tree. Each line reads like `name: "web"`, `count: 3`, `spec {4}` (an object with four keys), `items [12]` (a list of twelve) or `[0] {3}`. Strings are in quotes; line breaks and tabs in them show as `\n`, `\r` and `\t`; a value longer than 300 characters is cut with `...`.

The tree starts with the first level shown, and each item of it opened when there are 30 or fewer. A branch's children are added when you first open it. A level with more than 20,000 items shows the first 20,000 and a line *... N more*.

The status line says the format and how many keys or items are at the top, such as *JSON: 3 keys, from the screen*.

### The text view

The third list's *Text* shows the text itself. Markdown opens in it; JSON and YAML open in the tree, CSV and columns in the table, and *Text* is the last choice in the list for each of them.

**Markdown** is laid out as [CommonMark 0.31.2](https://spec.commonmark.org/0.31.2/) says, with GitHub's extensions:

- headings in six sizes, with a line under the first two levels;
- **bold**, *italic*, ~~strikethrough~~ (GitHub), `inline code` on a shaded background, and hard line breaks;
- fenced and indented code blocks in a box, coloured by the fence's language (see below);
- bullet lists (`•`, then `◦` and `▪` as they nest), numbered lists from their first number, and task lists (`☑` and `☐`, GitHub);
- quotes with a bar on their left, nested quotes inside them;
- tables (GitHub), with the header shaded and each column aligned as its `:---`, `:---:` or `---:` says;
- horizontal rules;
- links: `[text](url)`, `<url>`, reference links (`[text][ref]` with `[ref]: url` anywhere in the text) and, as GitHub does, addresses written in the text (`https://...`, `www.`). Hovering over one shows its address in the status line; clicking it opens it in your browser. Only `http`, `https` and `mailto` links open: anything else says so in a banner;
- images as a link with the image's description, `[image: alt]`; they aren't downloaded or shown;
- HTML: `<br>` breaks the line and comments are hidden; other tags show as dim text, and HTML blocks as a code box. HTML is never run;
- backslash escapes and entities (`&copy;`, `&#169;`) as the specification says.

Long lines wrap to the panel's width, and the text is laid out again when the panel's size changes.

**Code** is coloured: keywords, types, functions, strings, numbers, `true`/`false`/`null`, comments, keys, variables, and added and removed lines of a diff. It uses colours like those of One Dark in the dark theme and GitHub's in the light one; the high contrast theme shows code in the theme's text colour only. The language comes from a code block's fence (```` ```python ````), or from the format for text read as JSON, YAML or CSV. Code doesn't wrap. These names are understood, case ignored:

| Language | Names |
|---|---|
| C, C++, C#, Java, Kotlin | `c`, `h`, `cpp`, `c++`, `cc`, `cxx`, `hpp`, `cuda`, `cs`, `csharp`, `c#`, `java`, `kotlin`, `kt` |
| JavaScript, TypeScript | `js`, `javascript`, `jsx`, `mjs`, `node`, `ts`, `typescript`, `tsx` |
| Python, Ruby, Lua, PHP, Go, Rust, Swift | `python`, `py`, `ruby`, `rb`, `lua`, `php`, `go`, `golang`, `rust`, `rs`, `swift` |
| Shells | `powershell`, `ps1`, `pwsh`, `ps`, `bash`, `sh`, `shell`, `zsh`, `fish`, `console`, `bat`, `cmd`, `batch` |
| SQL | `sql`, `mysql`, `postgres`, `postgresql`, `pgsql`, `tsql`, `plsql`, `sqlite` |
| Build files | `dockerfile`, `docker`, `containerfile`, `makefile`, `make`, `hcl`, `terraform`, `tf` |
| JSON | `json`, `jsonc`, `json5`, `jsonl`, `ndjson`, `geojson` |
| YAML | `yaml`, `yml` |
| Diff | `diff`, `patch`, `udiff` |
| XML and HTML | `xml`, `html`, `htm`, `xhtml`, `svg`, `xaml`, `csproj`, `vcxproj`, `props`, `plist`, `vue`, and others |
| INI and TOML | `ini`, `cfg`, `conf`, `properties`, `editorconfig`, `gitconfig`, `env`, `toml`, `reg` |
| CSS | `css`, `scss`, `less`, `sass` |
| Markdown | `markdown`, `md`, `mdx` |
| CSV | `csv`, `tsv` |

A block with another name, or none, is shown in the code font without colours.

**The font** is the panel's for Markdown, and Cascadia Mono for code (Consolas where Windows has no Cascadia Mono), at the size of Termi-nous's font, between 9 and 16 points.

### The table

CSV and column tables are always shown as a table. For JSON, YAML and Markdown, the third list (*Tree* or *Table*) switches between the tree and a table when there is one to show:

- a list of objects at the top, with a column for each key in the order first seen (up to 200 columns);
- or else the first list of objects one level down inside an object, such as kubectl's `{"items": [...]}`;
- in Markdown, the first table in any section, up to eight levels down.

The status line then says where the table is, such as *JSON .items: 12 rows, 4 columns*. The third list is greyed out when the format has only one view.

Click a column's heading to sort by it, and again to sort the other way. Cells that are numbers compare as numbers; everything else as text, ignoring case. Columns can be dragged to another place by their headings. A cell shows at most its first 1,000 characters, with line breaks as spaces. Column widths fit the heading and the first 100 rows, between 48 and 320 pixels (at 100% scaling).

For CSV the status line says *CSV* whichever delimiter was found (tabs, semicolons or pipes too).

### The filter

Type in the *Filter* box. A moment after you stop typing (200 ms), only what matches is kept. Matching ignores case (for the letters A to Z).

- **In the tree:** the items whose line (key and value) contains the text, and the branches that lead to them, opened. At most 5,000 items are shown.
- **In the table:** the rows with any cell containing the text. The status line adds *(N shown)*.
- **In the text:** every place the text appears is marked in yellow, and the status line says how many there are, such as *Markdown: 2 matches*. At most 2,000 are marked (*over 2,000 matches*). The first one is scrolled into view.

### Copying

In the tree:

- `Ctrl+C` copies the selected item's value: a string's text, a number or `true`/`false`/`null` as written, or a branch as compact JSON.
- Right-click an item for *Copy value*, *Copy path (jq)* (its path as jq writes it, such as `.items[1].name`, or `."odd key"` where a key isn't a plain word; `.` for the top), and *Copy as JSON* (the item as JSON indented by two spaces).

In the table:

- `Ctrl+A` selects every row shown.
- `Ctrl+C` copies the selected rows, cells separated by tabs, one row a line.
- Right-click for *Copy rows* (the same) and *Copy rows as CSV* (commas, with fields quoted where they hold a comma, a quote or a line break).

Rows are copied in the order shown (sorted, if sorted), with their cells in the original column order, even if columns were dragged.

In the text:

- Select with the mouse or `Shift` and the arrows; `Ctrl+C` copies what is selected, and `Ctrl+A` selects it all.
- Right-click (or press `Shift+F10` or the menu key, for the menu at the caret) for *Copy*, *Select all*, *Copy as HTML* (Markdown only: the text turned into HTML as the CommonMark specification writes it, to paste into a page or a mail) and *Copy Markdown* (the Markdown as it was read), or *Copy all text* for other formats (the code as it was read).

For JSON, JSON Lines and variable dumps the text menu also has *Pretty-print*. JSON shows indented by two spaces, one value or item a line (each JSON Lines value on its own), with keys in their order and numbers as written. A variable dump is laid out as Python's `pprint` does: brackets that fit in 72 columns stay on one line; others put each item (between commas, or each PHP `[key] =>`) on a line of its own, indented by two spaces. Strings and the dump's own words are kept as they are; only spaces and line breaks between them change. Choose it again to see the text as it was read. It stays on for other JSON and dumps until Termi-nous closes. *Copy all text* still copies the text as it was read; select all and copy for the indented text.

### Closing and reading again

*Refresh* (or `Alt+R`) reads the text again. `Esc`, the close button (`✕`) or *Close the Output Inspector* in the command palette puts the panel away and gives the keyboard back to the terminal. `Tab` moves between the panel's controls. The mouse wheel scrolls the tree or table under the pointer.

The panel shares the right of the window with other side panels, such as the SSH plugin's remote files sidebar: the latest one opened is shown, and closing it brings back the one under it. The panel is 45% of the window's width, at most 640 pixels at 100% scaling, set when it opens. It follows Termi-nous's theme: dark, light or high contrast.

## Windows and dialogs

The inspector has one window: the side panel *Output Inspector*. From top to bottom:

| Control | What it does |
|---|---|
| First list | Which text to read: *Automatic*, *Selection*, *Last command's output*, *Screen*, *Whole session*. |
| Second list | Which format: *Any format*, *JSON*, *YAML*, *CSV*, *Columns*, *Markdown*, *Variable dump*. |
| Third list | The view: *Tree* (JSON, YAML, Markdown), *Table* (where there is a table to show) and *Text*. |
| *Refresh* | Reads the text again. |
| `✕` | Closes the panel. |
| *Filter* | Keeps only what matches. |
| Tree, table or text | What was found. Right-click for the copy menu. |
| Status line | The format, its size, which text it came from, whether it was read from inside a code block, and whether text around it was left out. |

There are no dialogs. The right-click menus are listed under [Copying](#copying).

## Commands and shortcuts

| Command (command palette) | Default shortcut | What it does |
|---|---|---|
| *Inspect Output (JSON, YAML, CSV)* | `Ctrl+Shift+I` | Opens the panel and reads the session in use (source back to *Automatic*, filter emptied). |
| *Close the Output Inspector* | none | Closes the panel. |

The shortcut can be changed in `keybindings` in `settings.json`, as `inspector.inspect` (and `inspector.close`). You can also do it under **Settings > Shortcuts**.

Inside the panel:

| Key | Where | What it does |
|---|---|---|
| `Ctrl+C` | Tree | Copies the selected value (a branch as compact JSON). |
| `Ctrl+C` | Table | Copies the selected rows, tab-separated. |
| `Ctrl+A` | Table | Selects every row shown. |
| `Ctrl+C`, `Ctrl+A` | Text | Copies what is selected; selects it all. |
| Arrows, `Page Up`, `Page Down`, `Home`, `End` | Text | Move through the text; with `Shift`, select. |
| `Alt+R` | Panel | *Refresh*. |
| `Esc` | Panel | Closes the panel. |
| `Tab`, `Shift+Tab` | Panel | Moves between the controls. |
| Arrows, `+`, `-`, `*` | Tree | Move, open and close branches, as in any Windows tree. |

## Settings

The Output Inspector has no key in `settings.json`. It follows Termi-nous's `theme` (`dark`, `light` or `highContrast`), and changes when that does.

### Its page in Settings

The *Output Inspector* page shows:

| Row | Value |
|---|---|
| *Panel state* | *Open* or *Closed* |
| *Supported formats* | *JSON, YAML, CSV, TSV, Markdown, aligned column tables* |
| *Views* | *Tree, table, and text (Markdown laid out, code coloured)* |
| *Shortcut* | *Ctrl+Shift+I (Inspect Output)* |

and one button, *Inspect Active Output*, which does the same as `Ctrl+Shift+I`.

## Files and programs

The Output Inspector reads no files and writes no files. It reads the session's text through Termi-nous, and writes to the clipboard only when you copy. The text view uses Windows's rich edit control (`msftedit.dll`). Clicking a link opens it with Windows's default program for `http`, `https` or `mailto` (your browser or mail program).

## Security

- **What it reads:** the text of the session in use, only when you open the panel, press *Refresh* or change the source or format. It reads what the session holds even in privacy mode (which hides only the screen). Nothing leaves your PC: the text is read in memory, and is kept only until the panel reads again or the plugin unloads.
- **Untrusted text:** session output can come from anywhere, so the readers are written to be safe against any text: JSON and YAML nesting stops at 256 levels, JSON is looked for at no more than 2,000 places in a text, lines are not dropped from texts of more than 50,000 lines, and the tree, filter, cells and labels are capped (see [Limitations](#limitations)). The readers are fuzzed (see [For developers](#for-developers)).
- **Clipboard:** only what you copy is put there.
- **Links and HTML:** Markdown can come from anywhere, so a link only opens when you click it, and only `http`, `https` and `mailto` links do (not `file:`, `javascript:` or programs). Images aren't fetched, and HTML is shown as text, never run. The rich text shown is written by the inspector itself, with every character of the session's text escaped, so the text can't add its own formatting or objects.

## Unloading

Untick *Output Inspector* in **Settings > Plugins** to unload it at once. If the panel is open, it is closed (the side panel under it, if any, comes back), and the panel, its fonts and its window class are destroyed. Its commands and Settings page go. Tick it again to load it; the panel opens empty the next time you press `Ctrl+Shift+I`.

## Troubleshooting

The reasons for failures are also written to `%APPDATA%\Termi-nous\errors.log`: *Open Error Log* in the command palette (see [Error log](../passwords-and-logs.md#error-log)).

| What you see | What it means | What to do |
|---|---|---|
| Banner *There is no session to inspect.* | No session is open in the window. | Open a session first. |
| *Nothing in the selection reads as JSON, YAML, CSV, columns, Markdown or a variable dump.* (or *the last command's output*, *the screen*, *the whole session*) | The text didn't fit any format, or there was no such text (nothing selected, no marked command output). | Select just the output and choose *Selection*; or choose the format in the second list; or try *Whole session*. |
| It reads the wrong part, or YAML where you wanted Markdown | *Any format* takes the first format that fits. | Choose the format in the second list, or select exactly the output. |
| *Last command's output* never finds anything | The shell doesn't mark its commands (OSC 133). | Set up shell integration, or use *Selection* or *Screen*. |
| Code in the text view has no colours | The block's language isn't one the inspector knows, or it has none; or the theme is high contrast. | Add the language after the fence (```` ```python ````). |
| A link does nothing but show a banner | Only `http`, `https` and `mailto` links open. | Copy the address from the status line or the text. |
| A line *... N more* in the tree | A level has more than 20,000 items. | Use the filter to find the items. |
| The table has fewer rows than you expect | The filter is hiding some: the status line says *(N shown)*. | Empty the filter. |
| A table of columns splits or joins columns wrongly | Column tables are found from where every line has a space. | Choose *CSV* if it is delimited, or copy the output into a tool that writes JSON (such as `--output json`). |

## Limitations

- **Sizes:** at most 20,000 items shown in one level of the tree (the rest summed up as *... N more*); at most 5,000 items shown while filtering; at most 200 columns in a table made from a list of objects; cells show their first 1,000 characters, tree lines their first 300; the filter reads up to 511 characters; nesting deeper than 256 levels doesn't read.
- **YAML** is the YAML programs print, not all of it: anchors and tags are dropped, aliases stay as text, and complex keys (`? key`) aren't read.
- **Markdown** in the *Tree* view is an outline: emphasis, links and inline code stay as text; HTML blocks and indented (unfenced) code blocks read as paragraphs. The *Text* view lays it all out.
- **The text view:** HTML is shown as text, not drawn; images show as a link, not the picture; footnotes, math and other extensions beyond GitHub's tables, task lists, strikethrough and links in text are shown as written. Tables are nested at most three deep (quotes and code boxes count); deeper ones show flat. Code over 4 MB isn't coloured. In the dark theme a code block is outlined, not shaded, as Windows's rich edit control drops text colours on dark shading.
- **Colouring** follows the words of each language, not a full parser: code that only a compiler would tell apart (such as a type and a function with the same name) may be coloured the same.
- **Filter** case-folding is for the letters A to Z only.
- **The status line says *CSV*** for tab-, semicolon- and pipe-delimited text too.
- **The panel's width** is set when it opens (45% of the window, at most 640 pixels at 100% scaling); it can't be dragged wider.
- **Copying rows** keeps the original column order, even after columns are dragged to another place.
- **Not yet tested** (from [remaining_tests.MD](../../remaining_tests.MD)): Markdown from a real tool (an AI agent's answer, `gh` or `glow` output); clicking an `http`, `https` or `mailto` link in the text.

## For developers

### Source files

| File | Its job |
|---|---|
| [InspectorPlugin.cpp](../../plugins/inspector/InspectorPlugin.cpp) | The plugin: its `TnPlugin` table (`inspector`, API version from [../../include/TermiNousPlugin.h](../../include/TermiNousPlugin.h)), the side panel (`MakePanel`, `Layout`, `ApplyTheme`), reading the session (`Refresh`, through the host's `GetSessionText` with `TN_TEXT_*`), the tree (`FillTree`, `AddChildren` when a branch opens, `AddMatching` for the filter), the owner-data table (`FillTable`, `LVN_GETDISPINFOW`), the copy menu (`ShowMenu`, `PathOf`, `RowsText`), the text view (`FillText`, `MarkMatches`, `LinkAt`, `OpenLink`, `ShowTextMenu`), the commands, and the Settings page (`GetSettingsTab`, `RunSettingsAction`). The panel is shown with the host's `SetSidePanel` (id `inspector`) and registered with `AddDialog` for `Tab` and `Esc`. |
| [Markdown.h](../../plugins/inspector/Markdown.h), [Markdown.cpp](../../plugins/inspector/Markdown.cpp) | The CommonMark parser, with no Windows code: `md::Parse` gives a tree of `Block` and `Inline` (with GitHub's extensions when `Options::gfm`), `ToHtml` writes it as the specification's HTML, `PlainText` and `Language`. Built like commonmark.js: blocks first, line by line, then inlines with a delimiter stack. Nesting stops at 64 levels and backtick runs are indexed, so no text takes long. |
| [Highlight.h](../../plugins/inspector/Highlight.h), [Highlight.cpp](../../plugins/inspector/Highlight.cpp) | `hl::Highlight(code, language)` gives coloured spans (`Span`, `Token`); `Knows(language)`. A lexer driven by a table of each language's words, comments, strings and numbers, and lexers of their own for JSON, YAML, diff, XML, INI, CSS, Markdown and CSV. |
| [Rtf.h](../../plugins/inspector/Rtf.h), [Rtf.cpp](../../plugins/inspector/Rtf.cpp) | `rtf::FromMarkdown` and `rtf::FromCode` write the rich text the text view shows, in a `Style` from `ThemeStyle` (dark, light or high contrast). Code boxes, quotes and rules are one-cell tables, as the rich edit control draws no paragraph borders. |
| [Structured.h](../../plugins/inspector/Structured.h), [Structured.cpp](../../plugins/inspector/Structured.cpp) | The readers, with no Windows code: `ParseJson`/`ParseJsonValue`, `ParseYaml` (the `Yaml` class), `ParseDelimited`, `ParseColumns`, `ParseMarkdown` (with `MarkdownSigns`), `TableFromArray`, and `Detect`, which picks the format (the order and fall-backs above). Also `PathStep` (jq paths), `ToJson`, `ValueText`, `Label`, `FormatName`, `Contains` and `CompareCells`. |
| [inspector.vcxproj](../../plugins/inspector/inspector.vcxproj) | Builds `inspector.dll`. |

Plugin helpers come from [../PluginKit.h](../../plugins/PluginKit.h) (`plugin::Host`, `plugin::Banner`, `plugin::ProvideSettingsTab`).

### Tests

- **Unit tests:** `TestInspector` in [../../tests/core_tests.cpp](../../tests/core_tests.cpp): JSON (key order, escapes and surrogate pairs, numbers, eight kinds of bad JSON, compact and indented output); YAML (mappings, sequences level with their key, flow, scalars of each kind, block scalars, comments); delimited tables (quotes, commas and line breaks in them, Markdown pipes); column tables (`docker ps`, PowerShell's dashes); which format a text is, with a prompt and command before and the next prompt after; Markdown (headings `#` and underlined, paragraphs, nested lists, fenced code with a `#` in it, quotes, tables with an escaped `\|`, told apart from YAML, the prompt left out); one fenced code block (YAML inside it by its language, with and without the closing fence, asked for as YAML and as Markdown, JSON in a fence with no language, plain text in a fence, two blocks, a whole answer with headings); jq paths, labels and comparing cells. `TestInspectorText`: GitHub's tables, task lists, strikethrough and links in text, and the same text with them off; deep nesting and long runs of `*` and backticks finishing in time; code languages and colours for JSON, YAML, C++, PowerShell, Python, bash, diff, HTML and TOML; the rich text's escaping, parts and balanced braces in each theme; the source text kept for the text view.
- **CommonMark specification:** `markdown_spec` ([../../tests/markdown_spec.cpp](../../tests/markdown_spec.cpp)) is run by hand, and puts every example of the specification's `spec.json` through `Parse` and `ToHtml`: `markdown_spec spec.json [-v] [section]`. All 652 examples of CommonMark 0.31.2 pass. `markdown_spec --rtf file.md [dark|light] [width] [language]` writes the rich text for a file, to look at.
- **Fuzz targets** in [../../tests/fuzz_targets.h](../../tests/fuzz_targets.h), run by `robustness_tests` and [../../tests/run_fuzz.py](../../tests/run_fuzz.py): `structured` (`ParseJson`, `ParseYaml`, `ParseDelimited` with `,` and tab, `ParseColumns`, `Detect`) and `markdown` (which includes `ParseMarkdown`, `md::Parse` with and without GitHub's extensions, `ToHtml` and `FromMarkdown`) and `highlight` (`Highlight` in 17 languages, checking each span is in order and inside the text, and `FromCode`).
- **Live tests:** [../../tests/live_inspector_text_test.py](../../tests/live_inspector_text_test.py) types a Markdown file and a JSON file in Command Prompt and checks the text view in the dark and light themes: Markdown opens in it laid out, with no `**`, fences or table lines left, code blocks, lists and a task; the filter's count, and scrolling to a match at the end of a long document; Tree and back; JSON in the tree, then as text. [../../tests/live_inspector_text_more_test.py](../../tests/live_inspector_text_more_test.py) checks the mouse over a link (its address in the status line), a click on a `file:` link (a banner, nothing opened), each item of the right-click menu on the clipboard (and the menu from the keyboard), a long README and every plugin README together (490 KB, laid out in under a second), the filter over them, the window made smaller and back, and the high contrast theme. Web links aren't clicked, so no browser opens. [../../tests/live_inspector_more_test.py](../../tests/live_inspector_more_test.py) checks the other formats, the sources, large outputs and copying rows; [../../tests/live_inspector_panel_test.py](../../tests/live_inspector_panel_test.py) lists, the wheel, `Tab` and unloading with the panel open; [../../tests/live_inspector_fence_test.py](../../tests/live_inspector_fence_test.py) text inside one code block; and [../../tests/live_inspector_pretty_test.py](../../tests/live_inspector_pretty_test.py) *Pretty-print*. Before it, the inspector was tested by hand in the running program, with real keys, mouse and clipboard, as `progress.MD` (kept locally, not in the repository) records: JSON with the prompt around it (tree and `.items` table), the filter, `Esc` and `Ctrl+Shift+I` again, YAML, CSV with a quoted comma, a PowerShell `Format-Table`, the message when nothing reads, Markdown release notes (with its table), `Ctrl+C` on a value and a branch, *Copy path (jq)*, *Copy as JSON*, sorting both ways, and `Ctrl+A`, `Ctrl+C` on rows.

## License

Copyright © 2026 Luke Boland. The Output Inspector plugin has a license of its own, separate from Termi-nous': the [GNU General Public License v3.0 or later](../../plugins/inspector/LICENSE) (`GPL-3.0-or-later`). Code it shares with Termi-nous and other plugins is under [Termi-nous' license](../../LICENSE), which is the same one.

## See also

- [AI Assistant](assistant.md): explains output in words
- [Containers](containers.md): whose lists read well as tables
- [Shell integration](../using.md#shell-integration-and-folding-output): needed to read just the last command's output
- [Plugins](../plugins.md): all of them, and turning them on and off
- [Plugin API](../plugin-api.md): how a plugin like this one is written
