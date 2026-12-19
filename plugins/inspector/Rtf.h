// Rich text (RTF) for the Output Inspector's Text view, as the Windows rich edit control (msftedit) draws it:
// Markdown laid out as a document, and code with its syntax coloured. No Windows code.
//
// What the control can and can't draw decides the layout: code blocks, quotes, rules and tables are one-cell (or
// more) table rows, since it draws cell borders and shading but not paragraph borders or shading; and it draws text
// in a dark-shaded cell in its own light colour, so on dark themes code blocks are outlined, not filled.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "Highlight.h"
#include "Markdown.h"

namespace tn::inspect::rtf {

struct Style {
    // Colours as 0xRRGGBB.
    uint32_t text = 0xD6DAE1, dim = 0x8A93A3, background = 0x11141A, link = 0x61AFEF;
    uint32_t codeBack = 0x1B1F27, codeBorder = 0x3A3F4B, inlineCodeBack = 0x2A2F38;
    uint32_t rule = 0x3A3F4B, quoteBar = 0x4B5263, tableBorder = 0x3A3F4B, headerBack = 0x1E222A;
    bool shadeCode = false;  // fill code blocks (light themes) rather than outline them
    bool colourTokens = true;
    uint32_t tokens[static_cast<size_t>(hl::Token::Count)] = {};
    std::string font = "Segoe UI", mono = "Consolas";
    int size = 20;     // the body text, in half-points
    int width = 7200;  // twips across for text
};

// The colours for a theme: "dark", "light" or "highContrast" (with the system's window colours given).
Style ThemeStyle(const std::string& theme, uint32_t text, uint32_t dim, uint32_t background);

std::string FromMarkdown(const md::Block& document, const Style& style);
std::string FromCode(std::string_view code, std::string_view language, const Style& style);

// Text as RTF: \, { and } escaped, tabs and line breaks as control words, other characters as \u.
std::string Escape(std::string_view utf8);

}  // namespace tn::inspect::rtf
