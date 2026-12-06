// Markdown as models write it in a chat, read into blocks and inline spans for the assistant's panel to show:
// headings, paragraphs, lists, quotes, code blocks, rules and tables; bold, italic, struck-out, code and links. Not
// the whole of CommonMark: what is left over is shown as it was written.
#pragma once

#include <string>
#include <vector>

namespace tn::ai {

struct MdSpan {
    std::string text;  // a line break within a paragraph is '\n'
    bool bold = false, italic = false, strike = false, code = false;
    std::string link;  // where a link goes
};

struct MdBlock {
    enum Kind { Paragraph, Heading, Bullet, Numbered, Quote, Code, Rule, Table };
    Kind kind = Paragraph;
    int level = 0;                   // a heading's (1 to 6), or how deep a list item is (0 at the top)
    std::string number;              // a numbered item's, as written ("3")
    std::vector<MdSpan> spans;       // the text, except in code blocks, rules and tables
    std::string language;            // a code block's, in lower case ("" if none was given)
    std::string code;                // a code block's lines, joined with '\n'
    bool closed = true;              // a code block's closing fence has come (not when an answer is still arriving)
    std::vector<std::vector<std::string>> rows;  // a table's cells, as plain text: the header first
};

std::vector<MdBlock> ParseMarkdown(const std::string& text);
std::vector<MdSpan> ParseInline(const std::string& text);

// What a code block holds for typing at a prompt, or nothing: a block in a shell's language (or one line with no
// language), closed, with prompts written in front of its lines taken off (and the output lines between them left out).
std::string CommandInBlock(const MdBlock& block);

}  // namespace tn::ai
