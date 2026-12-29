#include "Rtf.h"

#include <algorithm>
#include <functional>
#include <vector>

namespace tn::inspect::rtf {
namespace {

constexpr int kMaxDepth = 12;      // nesting of lists and quotes drawn; deeper ones are drawn flat
constexpr int kMaxTableLevel = 3;  // tables inside tables (quotes and code blocks are one-cell tables)

uint32_t Decode(std::string_view s, size_t& i) {
    const auto b = [&](size_t k) { return static_cast<unsigned char>(s[k]); };
    const unsigned char c = b(i);
    if (c < 0x80) {
        ++i;
        return c;
    }
    if ((c & 0xE0) == 0xC0 && i + 1 < s.size() && (b(i + 1) & 0xC0) == 0x80) {
        const uint32_t cp = ((c & 0x1Fu) << 6) | (b(i + 1) & 0x3Fu);
        i += 2;
        return cp;
    }
    if ((c & 0xF0) == 0xE0 && i + 2 < s.size() && (b(i + 1) & 0xC0) == 0x80 && (b(i + 2) & 0xC0) == 0x80) {
        const uint32_t cp = ((c & 0x0Fu) << 12) | ((b(i + 1) & 0x3Fu) << 6) | (b(i + 2) & 0x3Fu);
        i += 3;
        return cp;
    }
    if ((c & 0xF8) == 0xF0 && i + 3 < s.size() && (b(i + 1) & 0xC0) == 0x80 && (b(i + 2) & 0xC0) == 0x80 && (b(i + 3) & 0xC0) == 0x80) {
        const uint32_t cp = ((c & 0x07u) << 18) | ((b(i + 1) & 0x3Fu) << 12) | ((b(i + 2) & 0x3Fu) << 6) | (b(i + 3) & 0x3Fu);
        i += 4;
        return cp;
    }
    ++i;
    return 0xFFFD;
}

void AppendU16(std::string& out, uint32_t unit) {
    out += "\\u";
    out += std::to_string(static_cast<int16_t>(static_cast<uint16_t>(unit)));
    out += '?';
}

std::string EscapeText(std::string_view s, const char* lineBreak) {
    std::string out;
    out.reserve(s.size() + s.size() / 8);
    for (size_t i = 0; i < s.size();) {
        const uint32_t cp = Decode(s, i);
        if (cp == '\\' || cp == '{' || cp == '}') {
            out += '\\';
            out += static_cast<char>(cp);
        } else if (cp == '\t') {
            out += "\\tab ";
        } else if (cp == '\n') {
            out += lineBreak;
        } else if (cp < 0x20 || cp == 0x7F) {
            // Control characters: left out.
        } else if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x10000) {
            AppendU16(out, cp);
        } else {
            const uint32_t v = cp - 0x10000;
            AppendU16(out, 0xD800 + (v >> 10));
            AppendU16(out, 0xDC00 + (v & 0x3FF));
        }
    }
    return out;
}

// A link's address in a field instruction: quotes and backslashes as %22 and %5C, and a space after it. (The control draws a
// link whose text is its address as an automatic link, in the text's colour; the space makes them differ. The panel
// trims it when the link is clicked.)
std::string FieldUrl(std::string_view url) {
    std::string code;
    for (char c : url) {
        if (c == '"') code += "%22";
        else if (c == '\\') code += "%5C";
        else if (static_cast<unsigned char>(c) >= 0x20) code += c;
    }
    return EscapeText(code + " ", " ");
}

class Writer {
public:
    explicit Writer(const Style& style) : st_(style) {}

    std::string Document(const std::string& body) {
        std::string head = "{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc1{\\fonttbl{\\f0\\fswiss\\fcharset0 " + st_.font +
                           ";}{\\f1\\fmodern\\fcharset0 " + st_.mono + ";}}{\\colortbl;";
        for (uint32_t c : colours_)
            head += "\\red" + std::to_string((c >> 16) & 0xFF) + "\\green" + std::to_string((c >> 8) & 0xFF) + "\\blue" +
                    std::to_string(c & 0xFF) + ";";
        head += "}\\viewkind4\n";
        return head + body + "}";
    }

    int Colour(uint32_t rgb) {
        rgb &= 0xFFFFFF;
        for (size_t i = 0; i < colours_.size(); ++i)
            if (colours_[i] == rgb) return static_cast<int>(i + 1);
        colours_.push_back(rgb);
        return static_cast<int>(colours_.size());
    }
    std::string Cf(uint32_t rgb) { return "\\cf" + std::to_string(Colour(rgb)); }

    std::string Code(std::string_view code, std::string_view language, const char* lineBreak) {
        std::string out;
        const std::vector<hl::Span> spans = st_.colourTokens ? hl::Highlight(code, language) : std::vector<hl::Span>{};
        size_t at = 0;
        for (const hl::Span& sp : spans) {
            if (sp.start > at) out += EscapeText(code.substr(at, sp.start - at), lineBreak);
            const uint32_t colour = st_.tokens[static_cast<size_t>(sp.token)];
            out += "{" + Cf(colour ? colour : st_.text);
            if (sp.token == hl::Token::Comment) out += "\\i";
            if (sp.token == hl::Token::Heading) out += "\\b";
            out += " " + EscapeText(code.substr(sp.start, sp.length), lineBreak) + "}";
            at = sp.start + sp.length;
        }
        if (at < code.size()) out += EscapeText(code.substr(at), lineBreak);
        return out;
    }

protected:
    const Style& st_;
    std::vector<uint32_t> colours_;
};

struct Area {
    int left = 0;      // twips from the left of the page or the cell
    int width = 7200;  // twips across
    uint32_t colour = 0;
    bool tight = false;
    int depth = 0;
    int listDepth = 0;
};

class MarkdownWriter : public Writer {
public:
    explicit MarkdownWriter(const Style& style) : Writer(style) {}

    std::string Run(const md::Block& doc) {
        Area a;
        a.width = std::max(1440, st_.width);
        a.colour = st_.text;
        Blocks(doc.children, a);
        if (out_.empty()) out_ = "\\pard\\plain\\f0\\fs" + std::to_string(st_.size) + " \\par\n";
        return Document(out_);
    }

private:
    std::string out_;
    int level_ = 0;     // the table level of the cell being written (0: not in a table)
    int textSize_ = 0;  // the size of the text being written, for code in it (0: the body's)

    std::string Pard() const {
        std::string s = "\\pard";
        if (level_ > 0) s += "\\intbl\\itap" + std::to_string(level_);
        return s;
    }
    std::string Plain(uint32_t colour, int size = 0) {
        return "\\plain\\f0\\fs" + std::to_string(size ? size : st_.size) + Cf(colour) + " ";
    }
    void Para(const std::string& props, const std::string& body) { out_ += Pard() + props + " " + body + "\\par\n"; }

    std::string Inlines(const std::vector<md::Inline>& inlines, const Area& a, int depth = 0) {
        std::string s;
        for (const md::Inline& in : inlines) {
            switch (in.kind) {
                case md::Inline::Text: s += EscapeText(in.text, " "); break;
                case md::Inline::SoftBreak: s += " "; break;
                case md::Inline::HardBreak: s += "\\line "; break;
                case md::Inline::Code:
                    s += "{\\f1\\fs" + std::to_string((textSize_ ? textSize_ : st_.size) - 1) + "\\highlight" + std::to_string(Colour(st_.inlineCodeBack)) +
                         " " + EscapeText(in.text, " ") + "}";
                    break;
                case md::Inline::Emphasis: s += "{\\i " + Children(in, a, depth) + "}"; break;
                case md::Inline::Strong: s += "{\\b " + Children(in, a, depth) + "}"; break;
                case md::Inline::Strikethrough: s += "{\\strike " + Children(in, a, depth) + "}"; break;
                case md::Inline::Link: {
                    std::string shown = Children(in, a, depth);
                    if (shown.empty()) shown = EscapeText(in.url, " ");
                    s += "{\\field{\\*\\fldinst{HYPERLINK \"" + FieldUrl(in.url) + "\"}}{\\fldrslt{" + Cf(st_.link) + "\\ul " +
                         shown + "}}}";
                    break;
                }
                case md::Inline::Image: {
                    const std::string alt = md::PlainText(in.children);
                    const std::string shown = EscapeText("[image: " + (alt.empty() ? in.url : alt) + "]", " ");
                    s += "{\\field{\\*\\fldinst{HYPERLINK \"" + FieldUrl(in.url) + "\"}}{\\fldrslt{" + Cf(st_.link) + "\\ul " +
                         shown + "}}}";
                    break;
                }
                case md::Inline::Html: {
                    std::string lower = in.text;
                    for (char& c : lower) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
                    if (lower.rfind("<br", 0) == 0) s += "\\line ";
                    else if (lower.rfind("<!--", 0) == 0) break;  // a comment isn't shown
                    else s += "{" + Cf(st_.dim) + " " + EscapeText(in.text, " ") + "}";
                    break;
                }
            }
        }
        return s;
    }
    std::string Children(const md::Inline& in, const Area& a, int depth) {
        if (depth > 32) return EscapeText(md::PlainText(in.children), " ");
        return Inlines(in.children, a, depth + 1);
    }

    std::string Borders(uint32_t top, uint32_t left, uint32_t bottom, uint32_t right, int width = 10, int leftWidth = 10,
                        int bottomWidth = 10) {
        auto side = [&](const char* s, uint32_t c, int w) {
            return std::string("\\clbrdr") + s + "\\brdrs\\brdrw" + std::to_string(w) + "\\brdrcf" + std::to_string(Colour(c));
        };
        return side("t", top, width) + side("l", left, leftWidth) + side("b", bottom, bottomWidth) + side("r", right, width);
    }

    // A one-cell table: content() writes the cell's paragraphs.
    void Box(const Area& a, int gap, const std::string& cellProps, const std::function<void(const Area&)>& content) {
        if (level_ >= kMaxTableLevel) {
            Area inner = a;
            inner.left += 360;
            inner.width -= 360;
            content(inner);
            return;
        }
        const int level = level_ + 1;
        const std::string row = "\\trowd\\trgaph" + std::to_string(gap) + "\\trleft" + std::to_string(a.left) + cellProps +
                                "\\cellx" + std::to_string(a.left + a.width);
        if (level == 1) out_ += row + "\n";
        level_ = level;
        Area inner = a;
        inner.left = 0;
        inner.width = std::max(720, a.width - 2 * gap);
        content(inner);
        EndCell(level);
        level_ = level - 1;
        if (level == 1) {
            out_ += "\\row\n";
            // A little space after it, and something between it and the next table.
            out_ += Pard() + "\\sa0\\sb0\\plain\\fs8 \\par\n";
        } else {
            out_ += "{\\*\\nesttableprops" + row + "\\nestrow}{\\nonesttables\\par}\n";
        }
    }
    void EndCell(int level) {
        const char* end = level == 1 ? "\\cell " : "\\nestcell ";
        const std::string par = "\\par\n";
        if (out_.size() >= par.size() && out_.compare(out_.size() - par.size(), par.size(), par) == 0) {
            out_.resize(out_.size() - par.size());
            out_ += end;
            out_ += "\n";
        } else {
            out_ += "\\pard\\intbl\\itap" + std::to_string(level) + " " + end + "\n";
        }
    }

    void CodeBox(const std::string& code, const std::string& language, const Area& a) {
        std::string text = code;
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
        const std::string cell = st_.shadeCode ? Borders(st_.codeBack, st_.codeBack, st_.codeBack, st_.codeBack) +
                                                     "\\clcbpat" + std::to_string(Colour(st_.codeBack))
                                               : Borders(st_.codeBorder, st_.codeBorder, st_.codeBorder, st_.codeBorder);
        Box(a, 140, cell, [&](const Area&) {
            std::string body = "\\plain\\f1\\fs" + std::to_string(st_.size - 1) + Cf(st_.text) + " ";
            body += text.empty() ? std::string(" ") : Code(text, language, "\\line ");
            Para("\\sb60\\sa60", body);
        });
    }

    void Rule(const Area& a, int sb = 0) {
        if (sb) out_ += Pard() + "\\sa0\\sb" + std::to_string(sb) + "\\plain\\fs4 \\par\n";
        Box(a, 0, Borders(st_.background, st_.background, st_.rule, st_.background, 10, 10, 20), [&](const Area&) {
            Para("\\sa0\\sb0", "\\plain\\fs4 ");
        });
    }

    void Table(const md::Block& t, const Area& a) {
        const size_t columns = t.align.size();
        if (columns == 0 || t.rows.empty()) return;
        if (level_ >= kMaxTableLevel) {
            for (const auto& row : t.rows) {
                std::string line;
                for (const auto& cell : row) line += (line.empty() ? "" : " | ") + Inlines(cell, a);
                Para("\\li" + std::to_string(a.left), Plain(a.colour) + line);
            }
            return;
        }
        // Column widths by the longest text in each, within reason.
        std::vector<double> weight(columns, 3.0);
        for (const auto& row : t.rows)
            for (size_t c = 0; c < columns && c < row.size(); ++c)
                weight[c] = std::max(weight[c], std::min(40.0, static_cast<double>(md::PlainText(row[c]).size())));
        double total = 0;
        for (double w : weight) total += w;
        std::vector<int> right(columns);
        int x = a.left;
        for (size_t c = 0; c < columns; ++c) {
            x += std::max(480, static_cast<int>(a.width * weight[c] / total));
            right[c] = c + 1 == columns ? std::max(x, a.left + a.width) : x;
        }
        if (right.back() > a.left + a.width) {
            // Too many columns for the width: equal shares, however narrow.
            for (size_t c = 0; c < columns; ++c) right[c] = a.left + static_cast<int>(a.width * (c + 1) / columns);
        }
        const int level = level_ + 1;
        for (size_t r = 0; r < t.rows.size(); ++r) {
            std::string row = "\\trowd\\trgaph90\\trleft" + std::to_string(a.left);
            for (size_t c = 0; c < columns; ++c) {
                row += Borders(st_.tableBorder, st_.tableBorder, st_.tableBorder, st_.tableBorder);
                if (r == 0) row += "\\clcbpat" + std::to_string(Colour(st_.headerBack));
                row += "\\cellx" + std::to_string(right[c]);
            }
            if (level == 1) out_ += row + "\n";
            const int saved = level_;
            level_ = level;
            for (size_t c = 0; c < columns; ++c) {
                const md::Align al = t.align[c];
                const char* q = al == md::Align::Center ? "\\qc" : al == md::Align::Right ? "\\qr" : "\\ql";
                std::string body = Plain(a.colour) + (r == 0 ? "\\b " : "");
                if (c < t.rows[r].size()) body += Inlines(t.rows[r][c], a);
                out_ += Pard() + q + "\\sb40\\sa40 " + body + (level == 1 ? "\\cell " : "\\nestcell ") + "\n";
            }
            level_ = saved;
            if (level == 1) out_ += "\\row\n";
            else out_ += "{\\*\\nesttableprops" + row + "\\nestrow}{\\nonesttables\\par}\n";
        }
        if (level == 1) out_ += Pard() + "\\sa0\\sb0\\plain\\fs8 \\par\n";
    }

    static std::string Bullet(int depth) {
        static const char* const kBullets[] = {"\xE2\x80\xA2", "\xE2\x97\xA6", "\xE2\x96\xAA"};  // • ◦ ▪
        return kBullets[depth % 3];
    }

    void Blocks(const std::vector<md::Block>& blocks, const Area& a) {
        for (size_t k = 0; k < blocks.size(); ++k) Block(blocks[k], a, k + 1 == blocks.size());
    }

    void Block(const md::Block& b, const Area& a, bool last) {
        const int after = a.tight ? 40 : 160;
        switch (b.kind) {
            case md::Block::Paragraph:
                Para("\\li" + std::to_string(a.left) + "\\sa" + std::to_string(last && level_ > 0 ? 0 : after),
                     Plain(a.colour) + Inlines(b.inlines, a));
                break;
            case md::Block::Heading: {
                static const double kScale[] = {1.0, 2.0, 1.5, 1.25, 1.0, 0.875, 0.85};
                const int level = std::clamp(b.level, 1, 6);
                const int size = static_cast<int>(st_.size * kScale[level] + 0.5);
                const uint32_t colour = level == 6 ? st_.dim : a.colour;
                textSize_ = size;
                Para("\\li" + std::to_string(a.left) + "\\sb" + std::to_string(level <= 2 ? 240 : 180) + "\\sa" +
                         std::to_string(level <= 2 ? 60 : 80) + "\\keepn",
                     Plain(colour, size) + "\\b " + Inlines(b.inlines, a));
                textSize_ = 0;
                if (level <= 2) Rule(a);
                break;
            }
            case md::Block::CodeBlock: CodeBox(b.literal, md::Language(b.info), a); break;
            case md::Block::HtmlBlock: {
                // A comment, or comments, aren't shown; other HTML is shown as code.
                std::string t = b.literal;
                while (!t.empty() && (t.back() == '\n' || t.back() == ' ')) t.pop_back();
                if (t.rfind("<!--", 0) == 0 && t.size() >= 7 && t.compare(t.size() - 3, 3, "-->") == 0) break;
                CodeBox(b.literal, "html", a);
                break;
            }
            case md::Block::Rule: Rule(a, 60); break;
            case md::Block::Quote: {
                if (a.depth >= kMaxDepth) {
                    Blocks(b.children, a);
                    break;
                }
                Box(a, 180, Borders(st_.background, st_.quoteBar, st_.background, st_.background, 10, 45, 10), [&](const Area& in) {
                    Area q = in;
                    q.colour = st_.dim;
                    q.tight = false;
                    q.depth = a.depth + 1;
                    q.listDepth = a.listDepth;
                    Blocks(b.children, q);
                });
                break;
            }
            case md::Block::List: List(b, a); break;
            case md::Block::Table: Table(b, a); break;
            default: break;
        }
    }

    void List(const md::Block& list, const Area& a) {
        const int hang = list.ordered ? 440 : 320;
        int number = list.start;
        for (size_t k = 0; k < list.children.size(); ++k) {
            const md::Block& item = list.children[k];
            std::string marker;
            if (item.task >= 0) marker = item.task ? "\xE2\x98\x91" : "\xE2\x98\x90";  // ☑ ☐
            else if (list.ordered) marker = std::to_string(number) + list.marker;
            else marker = Bullet(a.listDepth);
            ++number;
            Area in = a;
            const bool deep = a.depth >= kMaxDepth;
            in.left = deep ? a.left : a.left + hang;
            in.width = deep ? a.width : std::max(720, a.width - hang);
            in.tight = list.tight;
            in.depth = a.depth + 1;
            in.listDepth = a.listDepth + 1;
            const bool lastItem = k + 1 == list.children.size();
            const int after = list.tight ? (lastItem && !a.tight ? 160 : 40) : 160;
            const std::string props = "\\fi-" + std::to_string(hang) + "\\li" + std::to_string(in.left) + "\\tx" +
                                      std::to_string(in.left) + "\\sa" + std::to_string(after);
            const std::string lead = Plain(item.task == 1 ? st_.dim : a.colour) + EscapeText(marker, " ") + "\\tab ";
            size_t first = 0;
            if (!item.children.empty() && item.children[0].kind == md::Block::Paragraph) {
                Para(props, lead + Plain(a.colour) + Inlines(item.children[0].inlines, in));
                first = 1;
            } else {
                Para(props, lead);
            }
            for (size_t c = first; c < item.children.size(); ++c) Block(item.children[c], in, lastItem && c + 1 == item.children.size());
        }
    }
};

}  // namespace

Style ThemeStyle(const std::string& theme, uint32_t text, uint32_t dim, uint32_t background) {
    Style s;
    using T = hl::Token;
    auto set = [&](T t, uint32_t c) { s.tokens[static_cast<size_t>(t)] = c; };
    s.text = text;
    s.dim = dim;
    s.background = background;
    if (theme == "light") {
        s.link = 0x0969DA;
        s.codeBack = 0xF3F5F8;
        s.codeBorder = 0xD8DEE4;
        s.inlineCodeBack = 0xE8EBEF;
        s.rule = 0xD8DEE4;
        s.quoteBar = 0xD0D7DE;
        s.tableBorder = 0xD0D7DE;
        s.headerBack = 0xF3F5F8;
        s.shadeCode = true;
        set(T::Keyword, 0xCF222E);
        set(T::Type, 0x953800);
        set(T::Function, 0x8250DF);
        set(T::String, 0x0A3069);
        set(T::Number, 0x0550AE);
        set(T::Literal, 0x0550AE);
        set(T::Comment, 0x6E7781);
        set(T::Key, 0x0550AE);
        set(T::Variable, 0x953800);
        set(T::Meta, 0x8250DF);
        set(T::Tag, 0x116329);
        set(T::Attribute, 0x0550AE);
        set(T::Added, 0x116329);
        set(T::Removed, 0x82071E);
        set(T::Heading, 0x0550AE);
    } else if (theme == "highContrast") {
        // The system's colours only: text, and links underlined.
        s.link = text;
        s.codeBack = background;
        s.codeBorder = text;
        s.inlineCodeBack = background;
        s.rule = text;
        s.quoteBar = text;
        s.tableBorder = text;
        s.headerBack = background;
        s.colourTokens = false;
    } else {
        s.link = 0x61AFEF;
        s.codeBack = 0x1B1F27;
        s.codeBorder = 0x3A3F4B;
        s.inlineCodeBack = 0x2C313A;
        s.rule = 0x3A3F4B;
        s.quoteBar = 0x4B5263;
        s.tableBorder = 0x3A3F4B;
        s.headerBack = 0x23272F;
        s.shadeCode = false;
        set(T::Keyword, 0xC678DD);
        set(T::Type, 0xE5C07B);
        set(T::Function, 0x61AFEF);
        set(T::String, 0x98C379);
        set(T::Number, 0xD19A66);
        set(T::Literal, 0xD19A66);
        set(T::Comment, 0x7F848E);
        set(T::Key, 0xE06C75);
        set(T::Variable, 0xE06C75);
        set(T::Meta, 0x56B6C2);
        set(T::Tag, 0xE06C75);
        set(T::Attribute, 0xD19A66);
        set(T::Added, 0x98C379);
        set(T::Removed, 0xE06C75);
        set(T::Heading, 0x61AFEF);
    }
    return s;
}

std::string FromMarkdown(const md::Block& document, const Style& style) {
    MarkdownWriter w(style);
    return w.Run(document);
}

std::string FromCode(std::string_view code, std::string_view language, const Style& style) {
    Writer w(style);
    std::string text(code);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    std::string body = "\\pard\\plain\\f1\\fs" + std::to_string(style.size) + w.Cf(style.text) + " ";
    body += w.Code(text, language, "\\par\n");
    body += "\\par\n";
    return w.Document(body);
}

std::string Escape(std::string_view utf8) { return EscapeText(utf8, "\\line "); }

}  // namespace tn::inspect::rtf
