// Reading structured text out of terminal output: JSON (also JSON Lines, and JSON with a prompt or other text around
// it), YAML (the block and flow forms programs print), delimited tables (CSV, TSV, semicolons, pipes) and tables lined
// up in columns with spaces (as docker ps, kubectl get and PowerShell's Format-Table print them).
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace tn::inspect {

struct Node {
    enum Kind { Object, Array, String, Number, Bool, Null };
    Kind kind = Null;
    std::string key;    // its name in the object holding it; "" in an array or at the top
    std::string value;  // a scalar's text (a string's without quotes or escapes)
    std::vector<Node> children;

    bool IsContainer() const { return kind == Object || kind == Array; }
};

struct Table {
    std::vector<std::string> header;
    std::vector<std::vector<std::string>> rows;  // each as long as the header
};

enum class Format { None, Json, JsonLines, Yaml, Delimited, Columns, Markdown, Dump };

struct Parsed {
    Format format = Format::None;
    Node tree;       // JSON, JSON Lines (an array of them) and YAML
    Table table;     // delimited and column tables; also an array of objects, for its table view
    bool hasTable = false;
    std::string tablePath;  // where the table view's list is, when it isn't the whole thing (such as ".items")
    char delimiter = 0;     // for Format::Delimited
    size_t skippedBefore = 0, skippedAfter = 0;  // lines of other text around the JSON found
    std::string fence;  // read from inside one fenced code block: its language, or "code"
    std::string source;  // the text read as the format (without other text around it, or the fence)
    std::string language;  // a variable dump's: "python", "js" or "php"
};

// Strict JSON. `consumed` is where the value ends (after it, only whitespace is checked by ParseJson's callers).
bool ParseJsonValue(std::string_view text, size_t& pos, Node& out, std::string* error);
bool ParseJson(std::string_view text, Node& out, std::string* error = nullptr);
// The YAML programs print: block mappings and sequences, flow [...] and {...}, plain, quoted and block (| >)
// scalars, comments, a leading "---". Anchors and tags are dropped; aliases are kept as text. Several documents
// become an array of them.
bool ParseYaml(std::string_view text, Node& out, std::string* error = nullptr);
// Delimited by `delimiter`, with "quoted" fields (which may hold the delimiter, "" and line breaks). The first row is
// the header. Fails unless there are at least two columns and every row (but blank ones) has the header's count.
bool ParseDelimited(std::string_view text, char delimiter, Table& out);
// Columns lined up under a header whose names are separated by at least two spaces (or one, where the columns line up
// throughout). A line of dashes under the header (PowerShell's) is skipped.
bool ParseColumns(std::string_view text, Table& out);
// Markdown as an outline: a section for each heading (keyed by its text) holding what follows it, at its level;
// paragraphs, lists (nested by indentation), code blocks (keyed "code" or "code (language)"), quotes and tables (lists
// of rows, each keyed by the header). `signs` counts what only Markdown has: headings, code fences, tables.
struct MarkdownSigns {
    int headings = 0, fences = 0, tables = 0, blocks = 0;
};
bool ParseMarkdown(std::string_view text, Node& out, MarkdownSigns* signs = nullptr);
// An array of objects as a table: a column for each key, in the order first seen.
bool TableFromArray(const Node& array, Table& out);

// A variable dump: Python's repr, Node's console.log (util.inspect), or PHP's print_r, var_dump or var_export.
// One value that JSON doesn't read, with something only those write (None, undefined, unquoted keys, =>...).
bool ReadDump(std::string_view text, std::string& language);
// A dump laid out: each bracket that doesn't fit in 72 columns opens a line per item, indented by two spaces.
std::string PrettyDump(std::string_view text, const std::string& language);

// What the text is, trying JSON, JSON Lines, variable dumps, delimited tables, YAML and then column tables, or
// `forced` only.
Parsed Detect(std::string_view text, Format forced = Format::None);

// jq's path to a node from the top: ".items[2].name", with ."odd key" where needed.
std::string PathStep(const Node& parent, size_t index);
// A node as JSON: compact, or indented by `indent` spaces.
std::string ToJson(const Node& node, int indent = 2);
// JSON indented by two spaces (JSON Lines: each line's value, one after another), or a dump laid out; "" for
// other formats.
std::string Pretty(const Parsed& parsed);
// A scalar's text, or a container as JSON.
std::string ValueText(const Node& node);
// One line for a tree: "name: "web"", "count: 3", "spec {4}", "items [12]", "[0] {3}".
std::string Label(const Node& node, const std::string& name);
const char* FormatName(Format f);

// Whether a cell or label matches a filter: case-insensitively, for ASCII letters.
bool Contains(std::string_view haystack, std::string_view needle);
// Numbers compare as numbers, everything else as text (case-insensitively).
int CompareCells(const std::string& a, const std::string& b);

}  // namespace tn::inspect
