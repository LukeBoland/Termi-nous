// Markdown as CommonMark 0.31 specifies it, with GitHub's extensions (tables, task lists, strikethrough and links
// found in text) when asked for: the blocks and inlines of a document. No Windows code: the inspector draws what
// this gives, and the tests check it against the specification's examples through ToHtml.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace tn::inspect::md {

struct Inline {
    enum Kind { Text, SoftBreak, HardBreak, Code, Emphasis, Strong, Strikethrough, Link, Image, Html };
    Kind kind = Text;
    std::string text;        // Text, Code and Html: the characters, escapes and entities resolved (but not in Html)
    std::string url, title;  // Link and Image
    std::vector<Inline> children;
};

enum class Align { None, Left, Center, Right };

struct Block {
    enum Kind { Document, Quote, List, Item, Paragraph, Heading, CodeBlock, HtmlBlock, Rule, Table };
    Kind kind = Document;
    int level = 0;            // Heading: 1 to 6
    bool ordered = false;     // List
    bool tight = true;        // List
    int start = 1;            // List, when ordered
    char marker = 0;          // List: '-', '+' or '*', or '.' or ')' after the number
    int task = -1;            // Item: -1 not a task, 0 to do, 1 done
    bool fenced = false;      // CodeBlock
    std::string info;         // CodeBlock: the fence's info string (its first word is the language)
    std::string literal;      // CodeBlock and HtmlBlock: the text, ending in a line break
    std::vector<Inline> inlines;  // Paragraph and Heading
    std::vector<Block> children;  // Document, Quote, List (its items) and Item
    std::vector<Align> align;     // Table: for each column
    std::vector<std::vector<std::vector<Inline>>> rows;  // Table: the header row first, each as many cells as align
};

struct Options {
    bool gfm = true;  // tables, task list items, ~strikethrough~, and www., http(s):// and e-mail links in text
};

Block Parse(std::string_view text, const Options& options = {});

// As the reference implementations write it (for the tests, and for copying as HTML).
std::string ToHtml(const Block& document);
// The text of inlines with the formatting left out, as an image's alt text has it.
std::string PlainText(const std::vector<Inline>& inlines);
// The first word of a code block's info string, in lower case: its language.
std::string Language(const std::string& info);

}  // namespace tn::inspect::md
