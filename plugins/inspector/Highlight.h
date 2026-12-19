// Syntax highlighting for code shown in the Output Inspector: the spans of a text that are keywords, strings,
// comments and so on, by language. A lexer, not a parser: it reads a line or a few at a time and is never confused
// for long by code it doesn't follow. No Windows code.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace tn::inspect::hl {

enum class Token : uint8_t {
    Plain,
    Keyword,
    Type,
    Function,
    String,
    Number,
    Literal,    // true, false, null, None, nil
    Comment,
    Key,        // JSON and YAML keys, INI and TOML keys, CSS properties
    Variable,   // $x in shells and PowerShell, @x in Ruby
    Meta,       // preprocessor lines, decorators and annotations, macros
    Tag,        // XML and HTML element names
    Attribute,  // XML and HTML attribute names, PowerShell -Parameters
    Added,      // diff
    Removed,    // diff
    Heading,    // INI sections, diff hunk headers, Markdown headings
    Count
};

struct Span {
    size_t start = 0, length = 0;
    Token token = Token::Plain;
};

// The spans of code that aren't plain, in order, not overlapping. A language this doesn't know gives none.
std::vector<Span> Highlight(std::string_view code, std::string_view language);
// Whether Highlight knows the language (its name as a code fence gives it: "cpp", "ps1", "yml"...).
bool Knows(std::string_view language);

}  // namespace tn::inspect::hl
