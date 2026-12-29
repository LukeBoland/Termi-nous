#include "Markdown.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <utility>

// The block and inline parsing follow the CommonMark specification's appendix ("A parsing strategy") and the
// reference implementation's order of block starts and its handling of tabs. Nothing here uses <regex>: the text is
// terminal output, of any size and from anywhere, so the matching is hand-written and runs in linear time (or close
// to it) without recursion that grows with the text, except for nesting, which is capped.

namespace tn::inspect::md {
namespace {

constexpr size_t npos = std::string::npos;
constexpr int kMaxNesting = 64;        // block quotes and list items inside each other, and inline nesting
constexpr int kMaxLinkLabel = 999;     // characters in a link label, as the specification allows
constexpr int kMaxParens = 32;         // nested parentheses in a link destination

// --- Characters

uint32_t DecodeAt(std::string_view s, size_t i, size_t* length = nullptr) {
    const auto b = [&](size_t k) { return static_cast<unsigned char>(s[k]); };
    size_t n = 1;
    uint32_t cp = 0xFFFD;
    const unsigned char c = b(i);
    if (c < 0x80) {
        cp = c;
    } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size() && (b(i + 1) & 0xC0) == 0x80) {
        cp = ((c & 0x1Fu) << 6) | (b(i + 1) & 0x3Fu);
        n = 2;
    } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size() && (b(i + 1) & 0xC0) == 0x80 && (b(i + 2) & 0xC0) == 0x80) {
        cp = ((c & 0x0Fu) << 12) | ((b(i + 1) & 0x3Fu) << 6) | (b(i + 2) & 0x3Fu);
        n = 3;
    } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size() && (b(i + 1) & 0xC0) == 0x80 && (b(i + 2) & 0xC0) == 0x80 &&
               (b(i + 3) & 0xC0) == 0x80) {
        cp = ((c & 0x07u) << 18) | ((b(i + 1) & 0x3Fu) << 12) | ((b(i + 2) & 0x3Fu) << 6) | (b(i + 3) & 0x3Fu);
        n = 4;
    }
    if (length) *length = n;
    return cp;
}

uint32_t DecodeBefore(std::string_view s, size_t i) {
    size_t k = i;
    while (k > 0 && i - k < 4) {
        --k;
        if ((static_cast<unsigned char>(s[k]) & 0xC0) != 0x80) break;
    }
    return DecodeAt(s, k);
}

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

bool IsAsciiPunct(char c) { return c > 0 && std::strchr("!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", c) != nullptr; }
bool IsSpaceOrTab(char c) { return c == ' ' || c == '\t'; }
bool IsAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsAlnum(char c) { return IsAlpha(c) || IsDigit(c); }
bool IsHex(char c) { return IsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool IsUnicodeWhitespace(uint32_t c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r' || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x3000;
}

// Unicode's P (punctuation) and S (symbol) categories, which the specification counts as punctuation: ASCII exactly,
// the rest by the blocks that hold them.
bool IsUnicodePunct(uint32_t c) {
    if (c < 0x80) return IsAsciiPunct(static_cast<char>(c));
    if (c >= 0xA1 && c <= 0xBF)
        return !(c == 0xAA || c == 0xB2 || c == 0xB3 || c == 0xB5 || c == 0xB9 || c == 0xBA || (c >= 0xBC && c <= 0xBE));
    if (c == 0xD7 || c == 0xF7) return true;
    if (c >= 0x2010 && c <= 0x2027) return true;
    if (c >= 0x2030 && c <= 0x205E) return true;
    if (c >= 0x207A && c <= 0x207E) return true;
    if (c >= 0x208A && c <= 0x208E) return true;
    if (c >= 0x20A0 && c <= 0x20C0) return true;
    if (c >= 0x2100 && c <= 0x214F) return true;
    if (c >= 0x2190 && c <= 0x2BFF) return true;
    if (c >= 0x2E00 && c <= 0x2E7F) return true;
    if ((c >= 0x3001 && c <= 0x3003) || (c >= 0x3008 && c <= 0x3011) || (c >= 0x3014 && c <= 0x301F)) return true;
    if ((c >= 0xFE10 && c <= 0xFE19) || (c >= 0xFE30 && c <= 0xFE4F)) return true;
    if ((c >= 0xFF01 && c <= 0xFF0F) || (c >= 0xFF1A && c <= 0xFF20) || (c >= 0xFF3B && c <= 0xFF40) ||
        (c >= 0xFF5B && c <= 0xFF65))
        return true;
    if (c >= 0x1F000 && c <= 0x1FAFF) return true;
    return false;
}

// --- Entities: the HTML5 names terminal text is likely to hold, and those the specification's examples use.

const struct {
    const char* name;
    uint32_t a, b;
} kEntities[] = {
    {"AElig", 0xC6, 0},   {"Aacute", 0xC1, 0},  {"Agrave", 0xC0, 0}, {"Auml", 0xC4, 0},   {"Ccedil", 0xC7, 0},
    {"ClockwiseContourIntegral", 0x2232, 0},      {"Dcaron", 0x10E, 0}, {"DifferentialD", 0x2146, 0},
    {"Eacute", 0xC9, 0},  {"HilbertSpace", 0x210B, 0},                 {"Ntilde", 0xD1, 0}, {"Ouml", 0xD6, 0},
    {"Uuml", 0xDC, 0},    {"aacute", 0xE1, 0},  {"acirc", 0xE2, 0},  {"acute", 0xB4, 0},  {"aelig", 0xE6, 0},
    {"agrave", 0xE0, 0},  {"alpha", 0x3B1, 0},  {"amp", '&', 0},     {"apos", '\'', 0},   {"aring", 0xE5, 0},
    {"asymp", 0x2248, 0}, {"atilde", 0xE3, 0},  {"auml", 0xE4, 0},   {"beta", 0x3B2, 0},  {"brvbar", 0xA6, 0},
    {"bull", 0x2022, 0},  {"ccedil", 0xE7, 0},  {"cent", 0xA2, 0},   {"check", 0x2713, 0}, {"clubs", 0x2663, 0},
    {"copy", 0xA9, 0},    {"curren", 0xA4, 0},  {"dagger", 0x2020, 0}, {"darr", 0x2193, 0}, {"deg", 0xB0, 0},
    {"delta", 0x3B4, 0},  {"diams", 0x2666, 0}, {"divide", 0xF7, 0}, {"eacute", 0xE9, 0}, {"ecirc", 0xEA, 0},
    {"egrave", 0xE8, 0},  {"emsp", 0x2003, 0},  {"ensp", 0x2002, 0}, {"epsilon", 0x3B5, 0}, {"equiv", 0x2261, 0},
    {"euml", 0xEB, 0},    {"euro", 0x20AC, 0},  {"exist", 0x2203, 0}, {"forall", 0x2200, 0}, {"frac12", 0xBD, 0},
    {"frac14", 0xBC, 0},  {"frac34", 0xBE, 0},  {"gamma", 0x3B3, 0}, {"ge", 0x2265, 0},   {"gt", '>', 0},
    {"hArr", 0x21D4, 0},  {"harr", 0x2194, 0},  {"hearts", 0x2665, 0}, {"hellip", 0x2026, 0}, {"iacute", 0xED, 0},
    {"icirc", 0xEE, 0},   {"iexcl", 0xA1, 0},   {"infin", 0x221E, 0}, {"iquest", 0xBF, 0}, {"isin", 0x2208, 0},
    {"iuml", 0xEF, 0},    {"lArr", 0x21D0, 0},  {"lambda", 0x3BB, 0}, {"laquo", 0xAB, 0},  {"larr", 0x2190, 0},
    {"ldquo", 0x201C, 0}, {"le", 0x2264, 0},    {"lsaquo", 0x2039, 0}, {"lsquo", 0x2018, 0}, {"lt", '<', 0},
    {"macr", 0xAF, 0},    {"mdash", 0x2014, 0}, {"micro", 0xB5, 0},  {"middot", 0xB7, 0}, {"minus", 0x2212, 0},
    {"mu", 0x3BC, 0},     {"nabla", 0x2207, 0}, {"nbsp", 0xA0, 0},   {"ndash", 0x2013, 0}, {"ne", 0x2260, 0},
    {"ngE", 0x2267, 0x338}, {"not", 0xAC, 0},   {"ntilde", 0xF1, 0}, {"oacute", 0xF3, 0}, {"ocirc", 0xF4, 0},
    {"ograve", 0xF2, 0},  {"omega", 0x3C9, 0},  {"ordf", 0xAA, 0},   {"ordm", 0xBA, 0},   {"oslash", 0xF8, 0},
    {"otilde", 0xF5, 0},  {"ouml", 0xF6, 0},    {"para", 0xB6, 0},   {"part", 0x2202, 0}, {"permil", 0x2030, 0},
    {"phi", 0x3C6, 0},    {"pi", 0x3C0, 0},     {"plusmn", 0xB1, 0}, {"pound", 0xA3, 0},  {"prime", 0x2032, 0},
    {"prod", 0x220F, 0},  {"quot", '"', 0},     {"rArr", 0x21D2, 0}, {"raquo", 0xBB, 0},  {"rarr", 0x2192, 0},
    {"rdquo", 0x201D, 0}, {"reg", 0xAE, 0},     {"rsaquo", 0x203A, 0}, {"rsquo", 0x2019, 0}, {"sbquo", 0x201A, 0},
    {"sect", 0xA7, 0},    {"shy", 0xAD, 0},     {"sigma", 0x3C3, 0}, {"spades", 0x2660, 0}, {"sum", 0x2211, 0},
    {"sup1", 0xB9, 0},    {"sup2", 0xB2, 0},    {"sup3", 0xB3, 0},   {"szlig", 0xDF, 0},  {"theta", 0x3B8, 0},
    {"thinsp", 0x2009, 0}, {"times", 0xD7, 0},  {"trade", 0x2122, 0}, {"uacute", 0xFA, 0}, {"uarr", 0x2191, 0},
    {"ucirc", 0xFB, 0},   {"ugrave", 0xF9, 0},  {"uml", 0xA8, 0},    {"uuml", 0xFC, 0},   {"yen", 0xA5, 0},
    {"yuml", 0xFF, 0},    {"zwj", 0x200D, 0},   {"zwnj", 0x200C, 0},
};

// An entity or numeric character reference at s[pos] ('&'): its length, with the characters added to out; or 0.
size_t ReadEntity(std::string_view s, size_t pos, std::string& out) {
    size_t p = pos + 1;
    if (p < s.size() && s[p] == '#') {
        ++p;
        const bool hex = p < s.size() && (s[p] == 'x' || s[p] == 'X');
        if (hex) ++p;
        const size_t digits = p;
        uint32_t cp = 0;
        while (p < s.size() && (hex ? IsHex(s[p]) : IsDigit(s[p])) && p - digits < (hex ? 6u : 7u)) {
            const char c = s[p++];
            cp = cp * (hex ? 16 : 10) + static_cast<uint32_t>(IsDigit(c) ? c - '0' : Lower(c) - 'a' + 10);
        }
        if (p == digits || p >= s.size() || s[p] != ';') return 0;
        AppendUtf8(out, cp);
        return p + 1 - pos;
    }
    const size_t name = p;
    while (p < s.size() && IsAlnum(s[p]) && p - name < 32) ++p;
    if (p == name || p >= s.size() || s[p] != ';' || !IsAlpha(s[name])) return 0;
    const std::string_view n = s.substr(name, p - name);
    for (const auto& e : kEntities) {
        if (n == e.name) {
            AppendUtf8(out, e.a);
            if (e.b) AppendUtf8(out, e.b);
            return p + 1 - pos;
        }
    }
    return 0;
}

// Backslash escapes and entities resolved, as in link destinations, titles and info strings.
std::string Unescape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '\\' && i + 1 < s.size() && IsAsciiPunct(s[i + 1])) {
            out += s[i + 1];
            i += 2;
        } else if (s[i] == '&') {
            const size_t n = ReadEntity(s, i, out);
            if (n) {
                i += n;
            } else {
                out += '&';
                ++i;
            }
        } else {
            out += s[i++];
        }
    }
    return out;
}

std::string TrimSpaces(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r' || s[a] == '\f' || s[a] == '\v')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r' || s[b - 1] == '\f' || s[b - 1] == '\v')) --b;
    return std::string(s.substr(a, b - a));
}

bool IsBlankString(std::string_view s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; });
}

// A link label matched without regard to case or runs of white space (Unicode case folding, as far as the letters
// terminal text is likely to hold go: ASCII, Latin-1, Latin Extended-A, Greek and Cyrillic, and ß).
std::string NormalizeLabel(std::string_view label) {
    std::string out;
    bool space = false;
    for (size_t i = 0; i < label.size();) {
        size_t n = 1;
        uint32_t c = DecodeAt(label, i, &n);
        i += n;
        if (IsUnicodeWhitespace(c)) {
            space = !out.empty();
            continue;
        }
        if (space) out += ' ';
        space = false;
        if (c == 0xDF || c == 0x1E9E) {
            out += "ss";
            continue;
        }
        if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) c += 0x20;
        else if (c >= 0x100 && c <= 0x17F && c % 2 == 0 && c != 0x130 && c != 0x138) c += 1;
        else if ((c >= 0x391 && c <= 0x3A9)) c += 0x20;
        else if (c >= 0x410 && c <= 0x42F) c += 0x20;
        else if (c >= 0x400 && c <= 0x40F) c += 0x50;
        AppendUtf8(out, c);
    }
    return out;
}

struct Reference {
    std::string url, title;
};
using RefMap = std::map<std::string, Reference>;

// --- Link parts, shared by inline links and reference definitions

// Spaces and tabs, with at most one line break among them.
void SkipSpnl(std::string_view s, size_t& pos) {
    while (pos < s.size() && IsSpaceOrTab(s[pos])) ++pos;
    if (pos < s.size() && s[pos] == '\n') {
        ++pos;
        while (pos < s.size() && IsSpaceOrTab(s[pos])) ++pos;
    }
}

bool ParseDestination(std::string_view s, size_t& pos, std::string& dest) {
    if (pos < s.size() && s[pos] == '<') {
        size_t p = pos + 1;
        while (p < s.size()) {
            const char c = s[p];
            if (c == '\\' && p + 1 < s.size() && IsAsciiPunct(s[p + 1])) p += 2;
            else if (c == '>') break;
            else if (c == '<' || c == '\n') return false;
            else ++p;
        }
        if (p >= s.size()) return false;
        dest = Unescape(s.substr(pos + 1, p - pos - 1));
        pos = p + 1;
        return true;
    }
    size_t p = pos;
    int depth = 0;
    while (p < s.size()) {
        const char c = s[p];
        if (c == '\\' && p + 1 < s.size() && IsAsciiPunct(s[p + 1])) {
            p += 2;
        } else if (c == '(') {
            if (++depth > kMaxParens) return false;
            ++p;
        } else if (c == ')') {
            if (depth == 0) break;
            --depth;
            ++p;
        } else if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7F) {
            break;
        } else {
            ++p;
        }
    }
    if (p == pos && (p >= s.size() || s[p] != ')')) return false;
    if (depth != 0) return false;
    dest = Unescape(s.substr(pos, p - pos));
    pos = p;
    return true;
}

bool ParseTitle(std::string_view s, size_t& pos, std::string& title) {
    if (pos >= s.size()) return false;
    const char open = s[pos];
    const char close = open == '"' ? '"' : open == '\'' ? '\'' : open == '(' ? ')' : 0;
    if (!close) return false;
    size_t p = pos + 1;
    while (p < s.size()) {
        if (s[p] == '\\' && p + 1 < s.size() && IsAsciiPunct(s[p + 1])) p += 2;
        else if (s[p] == close) break;
        else if (open == '(' && s[p] == '(') return false;
        else ++p;
    }
    if (p >= s.size()) return false;
    title = Unescape(s.substr(pos + 1, p - pos - 1));
    pos = p + 1;
    return true;
}

// "[label]" at s[pos]: its length with the brackets, or 0.
size_t ParseLabel(std::string_view s, size_t pos) {
    if (pos >= s.size() || s[pos] != '[') return 0;
    size_t p = pos + 1;
    while (p < s.size()) {
        if (s[p] == '\\' && p + 1 < s.size()) p += 2;
        else if (s[p] == '[') return 0;
        else if (s[p] == ']') break;
        else ++p;
        if (p - pos - 1 > static_cast<size_t>(kMaxLinkLabel)) return 0;
    }
    if (p >= s.size()) return 0;
    return p + 1 - pos;
}

// A link reference definition at the start of s: its length (to the end of its line), added to refs; or 0.
size_t ParseReference(std::string_view s, RefMap& refs) {
    size_t pos = 0;
    const size_t n = ParseLabel(s, pos);
    if (n == 0) return 0;
    const std::string_view raw = s.substr(1, n - 2);
    pos += n;
    if (pos >= s.size() || s[pos] != ':') return 0;
    ++pos;
    SkipSpnl(s, pos);
    std::string dest, title;
    if (!ParseDestination(s, pos, dest)) return 0;
    const size_t beforeTitle = pos;
    SkipSpnl(s, pos);
    bool hasTitle = false;
    if (pos != beforeTitle) hasTitle = ParseTitle(s, pos, title);
    if (!hasTitle) {
        title.clear();
        pos = beforeTitle;
    }
    auto lineEnd = [&](size_t p) {
        while (p < s.size() && IsSpaceOrTab(s[p])) ++p;
        return p >= s.size() || s[p] == '\n' ? p : npos;
    };
    size_t end = lineEnd(pos);
    if (end == npos) {
        if (!hasTitle) return 0;
        title.clear();
        pos = beforeTitle;
        end = lineEnd(pos);
        if (end == npos) return 0;
    }
    if (end < s.size()) ++end;
    const std::string key = NormalizeLabel(raw);
    if (key.empty()) return 0;
    refs.emplace(key, Reference{dest, title});
    return end;
}

// Takes the link definitions off the start of a paragraph.
void TakeReferences(std::string& content, RefMap& refs) {
    size_t at = 0;
    while (at < content.size() && content[at] == '[') {
        const size_t used = ParseReference(std::string_view(content).substr(at), refs);
        if (!used) break;
        at += used;
    }
    content.erase(0, at);
}

// --- Raw HTML

size_t SkipHtmlSpace(std::string_view s, size_t p) {
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r' || s[p] == '\f')) ++p;
    return p;
}

// An open tag at s[pos] ('<'): its length, or 0.
size_t MatchOpenTag(std::string_view s, size_t pos) {
    size_t p = pos + 1;
    if (p >= s.size() || !IsAlpha(s[p])) return 0;
    while (p < s.size() && (IsAlnum(s[p]) || s[p] == '-')) ++p;
    for (;;) {
        const size_t q = SkipHtmlSpace(s, p);
        if (q < s.size() && (s[q] == '>' || s[q] == '/')) {
            p = q;
            break;
        }
        if (q == p) return 0;  // an attribute needs white space before it
        if (q >= s.size() || !(IsAlpha(s[q]) || s[q] == '_' || s[q] == ':')) return 0;
        p = q + 1;
        while (p < s.size() && (IsAlnum(s[p]) || s[p] == '_' || s[p] == ':' || s[p] == '.' || s[p] == '-')) ++p;
        // A value.
        const size_t e = SkipHtmlSpace(s, p);
        if (e < s.size() && s[e] == '=') {
            size_t v = SkipHtmlSpace(s, e + 1);
            if (v >= s.size()) return 0;
            if (s[v] == '"' || s[v] == '\'') {
                const size_t close = s.find(s[v], v + 1);
                if (close == npos) return 0;
                p = close + 1;
            } else {
                const size_t start = v;
                while (v < s.size() && static_cast<unsigned char>(s[v]) > 0x20 && !std::strchr("\"'=<>`", s[v])) ++v;
                if (v == start) return 0;
                p = v;
            }
        }
    }
    if (p < s.size() && s[p] == '/') ++p;
    if (p >= s.size() || s[p] != '>') return 0;
    return p + 1 - pos;
}

size_t MatchCloseTag(std::string_view s, size_t pos) {
    size_t p = pos + 2;
    if (pos + 1 >= s.size() || s[pos + 1] != '/' || p >= s.size() || !IsAlpha(s[p])) return 0;
    while (p < s.size() && (IsAlnum(s[p]) || s[p] == '-')) ++p;
    p = SkipHtmlSpace(s, p);
    if (p >= s.size() || s[p] != '>') return 0;
    return p + 1 - pos;
}

// Any raw HTML at s[pos] ('<'), as inline HTML: a tag, comment, processing instruction, declaration or CDATA.
size_t MatchHtmlInline(std::string_view s, size_t pos) {
    if (size_t n = MatchOpenTag(s, pos)) return n;
    if (size_t n = MatchCloseTag(s, pos)) return n;
    const std::string_view rest = s.substr(pos, 1 << 16);  // many that never end would each look through all the rest
    auto until = [&](size_t from, std::string_view end) -> size_t {
        const size_t at = rest.find(end, from);
        return at == npos ? 0 : at + end.size();
    };
    if (rest.rfind("<!--", 0) == 0) {
        if (rest.rfind("<!-->", 0) == 0) return 5;
        if (rest.rfind("<!--->", 0) == 0) return 6;
        return until(4, "-->");
    }
    if (rest.rfind("<?", 0) == 0) return until(2, "?>");
    if (rest.rfind("<![CDATA[", 0) == 0) return until(9, "]]>");
    if (rest.size() > 2 && rest[1] == '!' && IsAlpha(rest[2])) return until(2, ">");
    return 0;
}

bool StartsWithNoCase(std::string_view s, std::string_view prefix) {
    if (s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i)
        if (Lower(s[i]) != Lower(prefix[i])) return false;
    return true;
}

bool ContainsNoCase(std::string_view s, std::string_view what) {
    if (what.size() > s.size()) return false;
    for (size_t i = 0; i + what.size() <= s.size(); ++i)
        if (StartsWithNoCase(s.substr(i), what)) return true;
    return false;
}

// Which kind of HTML block (1 to 7) the line starting at s opens, or 0.
int HtmlBlockStart(std::string_view s, bool canInterruptParagraph) {
    if (s.empty() || s[0] != '<') return 0;
    auto tagEnds = [&](size_t at) { return at >= s.size() || s[at] == ' ' || s[at] == '\t' || s[at] == '>' || s[at] == '\n'; };
    for (const char* tag : {"script", "pre", "textarea", "style"}) {
        const size_t n = std::strlen(tag);
        if (StartsWithNoCase(s.substr(1), tag) && tagEnds(1 + n)) return 1;
    }
    if (s.rfind("<!--", 0) == 0) return 2;
    if (s.rfind("<?", 0) == 0) return 3;
    if (s.size() > 2 && s[1] == '!' && IsAlpha(s[2])) return 4;
    if (s.rfind("<![CDATA[", 0) == 0) return 5;
    static const char* const kBlockTags[] = {
        "address", "article", "aside", "base", "basefont", "blockquote", "body", "caption", "center", "col", "colgroup",
        "dd", "details", "dialog", "dir", "div", "dl", "dt", "fieldset", "figcaption", "figure", "footer", "form",
        "frame", "frameset", "h1", "h2", "h3", "h4", "h5", "h6", "head", "header", "hr", "html", "iframe", "legend",
        "li", "link", "main", "menu", "menuitem", "nav", "noframes", "ol", "optgroup", "option", "p", "param",
        "search", "section", "summary", "table", "tbody", "td", "tfoot", "th", "thead", "title", "tr", "track", "ul"};
    {
        size_t p = 1;
        if (p < s.size() && s[p] == '/') ++p;
        size_t e = p;
        while (e < s.size() && IsAlnum(s[e])) ++e;
        const std::string_view name = s.substr(p, e - p);
        for (const char* tag : kBlockTags) {
            if (name.size() == std::strlen(tag) && StartsWithNoCase(name, tag)) {
                if (tagEnds(e) || (e + 1 < s.size() && s[e] == '/' && s[e + 1] == '>')) return 6;
                break;
            }
        }
    }
    if (canInterruptParagraph) return 0;
    size_t n = MatchOpenTag(s, 0);
    if (!n) n = MatchCloseTag(s, 0);
    if (!n) return 0;
    // Nothing but white space after the tag, and the tag on one line.
    if (s.substr(0, n).find('\n') != npos) return 0;
    for (size_t p = n; p < s.size() && s[p] != '\n'; ++p)
        if (!IsSpaceOrTab(s[p]) && s[p] != '\r') return 0;
    return 7;
}

bool HtmlBlockEnds(int type, std::string_view line) {
    switch (type) {
        case 1: return ContainsNoCase(line, "</script>") || ContainsNoCase(line, "</pre>") || ContainsNoCase(line, "</textarea>") ||
                       ContainsNoCase(line, "</style>");
        case 2: return line.find("-->") != npos;
        case 3: return line.find("?>") != npos;
        case 4: return line.find('>') != npos;
        case 5: return line.find("]]>") != npos;
        default: return false;
    }
}

// --- Inlines

class InlineParser {
public:
    InlineParser(const RefMap& refs, const Options& options) : refs_(refs), options_(options) {}

    std::vector<Inline> Parse(std::string_view subject) {
        s_ = subject;
        pos_ = 0;
        nodes_.clear();
        delims_.clear();
        brackets_.clear();
        lastDelim_ = lastBracket_ = -1;
        runs_.clear();
        runsFound_ = false;
        root_ = NewNode(Inline::Strong);
        while (pos_ < s_.size()) Step();
        ProcessEmphasis(-1);
        std::vector<Inline> out = Build(root_, 0);
        if (options_.gfm) Autolink(out);
        return out;
    }

private:
    struct Node {
        Inline::Kind kind = Inline::Text;
        std::string text, url, title;
        int parent = -1, first = -1, last = -1, prev = -1, next = -1;
    };
    struct Delim {
        int node;
        char ch;
        int count, original;
        bool canOpen, canClose;
        int prev, next;
    };
    struct Bracket {
        int node;
        int prev;
        int prevDelim;
        size_t index;  // where the text after "[" starts
        bool image, active, bracketAfter;
    };

    const RefMap& refs_;
    const Options& options_;
    std::string_view s_;
    size_t pos_ = 0;
    std::vector<Node> nodes_;
    std::vector<Delim> delims_;
    std::vector<Bracket> brackets_;
    int lastDelim_ = -1, lastBracket_ = -1, root_ = -1;
    std::map<size_t, std::vector<size_t>> runs_;  // where each run of backticks starts, by its length
    bool runsFound_ = false;

    int NewNode(Inline::Kind kind, std::string text = {}) {
        Node n;
        n.kind = kind;
        n.text = std::move(text);
        nodes_.push_back(std::move(n));
        return static_cast<int>(nodes_.size() - 1);
    }
    void Unlink(int n) {
        Node& x = nodes_[n];
        if (x.prev != -1) nodes_[x.prev].next = x.next;
        else if (x.parent != -1) nodes_[x.parent].first = x.next;
        if (x.next != -1) nodes_[x.next].prev = x.prev;
        else if (x.parent != -1) nodes_[x.parent].last = x.prev;
        x.parent = x.prev = x.next = -1;
    }
    void Append(int parent, int child) {
        Unlink(child);
        Node& c = nodes_[child];
        c.parent = parent;
        c.prev = nodes_[parent].last;
        if (c.prev != -1) nodes_[c.prev].next = child;
        else nodes_[parent].first = child;
        nodes_[parent].last = child;
    }
    void InsertAfter(int at, int n) {
        Unlink(n);
        Node& x = nodes_[n];
        const int parent = nodes_[at].parent, next = nodes_[at].next;
        x.parent = parent;
        x.prev = at;
        x.next = next;
        nodes_[at].next = n;
        if (next != -1) nodes_[next].prev = n;
        else if (parent != -1) nodes_[parent].last = n;
    }
    int AddText(std::string text) {
        const int n = NewNode(Inline::Text, std::move(text));
        Append(root_, n);
        return n;
    }
    void Add(Inline::Kind kind, std::string text = {}) { Append(root_, NewNode(kind, std::move(text))); }

    void Step() {
        const char c = s_[pos_];
        switch (c) {
            case '\n': Newline(); return;
            case '\\': Backslash(); return;
            case '`': Backticks(); return;
            case '*':
            case '_': Delimiters(c); return;
            case '~':
                if (options_.gfm) {
                    Delimiters(c);
                    return;
                }
                break;
            case '[':
                ++pos_;
                PushBracket(AddText("["), false);
                return;
            case '!':
                if (pos_ + 1 < s_.size() && s_[pos_ + 1] == '[') {
                    pos_ += 2;
                    PushBracket(AddText("!["), true);
                    return;
                }
                break;
            case ']': CloseBracket(); return;
            case '<':
                if (Angle()) return;
                break;
            case '&': {
                std::string out;
                if (const size_t n = ReadEntity(s_, pos_, out)) {
                    AddText(out);
                    pos_ += n;
                    return;
                }
                break;
            }
            default: break;
        }
        // Text, to the next character that may mean something.
        size_t end = pos_ + 1;
        while (end < s_.size() && !std::strchr("\n\\`*_~[]!<&", s_[end])) ++end;
        AddText(std::string(s_.substr(pos_, end - pos_)));
        pos_ = end;
    }

    void Newline() {
        ++pos_;
        const int last = nodes_[root_].last;
        if (last != -1 && nodes_[last].kind == Inline::Text && !nodes_[last].text.empty() && nodes_[last].text.back() == ' ') {
            std::string& t = nodes_[last].text;
            size_t spaces = 0;
            while (spaces < t.size() && t[t.size() - 1 - spaces] == ' ') ++spaces;
            t.resize(t.size() - spaces);
            Add(spaces >= 2 ? Inline::HardBreak : Inline::SoftBreak);
        } else {
            Add(Inline::SoftBreak);
        }
        while (pos_ < s_.size() && s_[pos_] == ' ') ++pos_;
    }

    void Backslash() {
        ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '\n') {
            ++pos_;
            Add(Inline::HardBreak);
            while (pos_ < s_.size() && s_[pos_] == ' ') ++pos_;
        } else if (pos_ < s_.size() && IsAsciiPunct(s_[pos_])) {
            AddText(std::string(1, s_[pos_]));
            ++pos_;
        } else {
            AddText("\\");
        }
    }

    void Backticks() {
        if (!runsFound_) {
            for (size_t i = 0; i < s_.size();) {
                if (s_[i] != '`') {
                    ++i;
                    continue;
                }
                size_t j = i;
                while (j < s_.size() && s_[j] == '`') ++j;
                runs_[j - i].push_back(i);
                i = j;
            }
            runsFound_ = true;
        }
        const size_t start = pos_;
        while (pos_ < s_.size() && s_[pos_] == '`') ++pos_;
        const size_t count = pos_ - start;
        // The first run after this one with as many backticks.
        const auto found = runs_.find(count);
        if (found != runs_.end()) {
            const auto it = std::lower_bound(found->second.begin(), found->second.end(), pos_);
            if (it != found->second.end()) {
                std::string code(s_.substr(pos_, *it - pos_));
                std::replace(code.begin(), code.end(), '\n', ' ');
                if (code.size() >= 2 && code.front() == ' ' && code.back() == ' ' && code.find_first_not_of(' ') != npos)
                    code = code.substr(1, code.size() - 2);
                Add(Inline::Code, std::move(code));
                pos_ = *it + count;
                return;
            }
        }
        AddText(std::string(count, '`'));
    }

    void Delimiters(char c) {
        const size_t start = pos_;
        while (pos_ < s_.size() && s_[pos_] == c) ++pos_;
        const int count = static_cast<int>(pos_ - start);
        const uint32_t before = start == 0 ? '\n' : DecodeBefore(s_, start);
        const uint32_t after = pos_ >= s_.size() ? '\n' : DecodeAt(s_, pos_);
        const bool afterSpace = IsUnicodeWhitespace(after), afterPunct = IsUnicodePunct(after);
        const bool beforeSpace = IsUnicodeWhitespace(before), beforePunct = IsUnicodePunct(before);
        const bool left = !afterSpace && (!afterPunct || beforeSpace || beforePunct);
        const bool right = !beforeSpace && (!beforePunct || afterSpace || afterPunct);
        bool canOpen = left, canClose = right;
        if (c == '_') {
            canOpen = left && (!right || beforePunct);
            canClose = right && (!left || afterPunct);
        }
        if (c == '~' && count > 2) canOpen = canClose = false;
        const int node = AddText(std::string(static_cast<size_t>(count), c));
        if (!canOpen && !canClose) return;
        delims_.push_back(Delim{node, c, count, count, canOpen, canClose, lastDelim_, -1});
        const int index = static_cast<int>(delims_.size() - 1);
        if (lastDelim_ != -1) delims_[lastDelim_].next = index;
        lastDelim_ = index;
    }

    void RemoveDelim(int d) {
        Delim& x = delims_[d];
        if (x.prev != -1) delims_[x.prev].next = x.next;
        if (x.next != -1) delims_[x.next].prev = x.prev;
        else lastDelim_ = x.prev;
    }

    void ProcessEmphasis(int bottom) {
        int openersBottom[3][2][3];
        for (auto& a : openersBottom)
            for (auto& b : a)
                for (int& c : b) c = bottom;
        int closer = lastDelim_;
        while (closer != -1 && delims_[closer].prev != bottom) closer = delims_[closer].prev;
        while (closer != -1) {
            if (!delims_[closer].canClose) {
                closer = delims_[closer].next;
                continue;
            }
            const char ch = delims_[closer].ch;
            const int which = ch == '*' ? 0 : ch == '_' ? 1 : 2;
            int& openerBottom = openersBottom[which][delims_[closer].canOpen ? 1 : 0][delims_[closer].original % 3];
            int opener = delims_[closer].prev;
            bool found = false;
            while (opener != -1 && opener != bottom && opener != openerBottom) {
                const Delim& o = delims_[opener];
                const Delim& cl = delims_[closer];
                if (o.ch == ch && o.canOpen) {
                    if (ch == '~') {
                        if (o.count == cl.count) {
                            found = true;
                            break;
                        }
                    } else {
                        const bool oddMatch = (cl.canOpen || o.canClose) && cl.original % 3 != 0 && (o.original + cl.original) % 3 == 0;
                        if (!oddMatch) {
                            found = true;
                            break;
                        }
                    }
                }
                opener = o.prev;
            }
            const int oldCloser = closer;
            if (found) {
                const int use = ch == '~' ? delims_[closer].count : (delims_[closer].count >= 2 && delims_[opener].count >= 2 ? 2 : 1);
                delims_[opener].count -= use;
                delims_[closer].count -= use;
                const int openNode = delims_[opener].node, closeNode = delims_[closer].node;
                nodes_[openNode].text.resize(static_cast<size_t>(delims_[opener].count));
                nodes_[closeNode].text.resize(static_cast<size_t>(delims_[closer].count));
                const int wrap = NewNode(ch == '~' ? Inline::Strikethrough : use == 1 ? Inline::Emphasis : Inline::Strong);
                for (int n = nodes_[openNode].next; n != -1 && n != closeNode;) {
                    const int next = nodes_[n].next;
                    Append(wrap, n);
                    n = next;
                }
                InsertAfter(openNode, wrap);
                while (delims_[closer].prev != opener) RemoveDelim(delims_[closer].prev);
                if (delims_[opener].count == 0) {
                    Unlink(openNode);
                    RemoveDelim(opener);
                }
                if (delims_[closer].count == 0) {
                    Unlink(closeNode);
                    const int next = delims_[closer].next;
                    RemoveDelim(closer);
                    closer = next;
                }
            } else {
                closer = delims_[closer].next;
                openerBottom = delims_[oldCloser].prev;
                if (!delims_[oldCloser].canOpen) RemoveDelim(oldCloser);
            }
        }
        while (lastDelim_ != -1 && lastDelim_ != bottom) RemoveDelim(lastDelim_);
    }

    void PushBracket(int node, bool image) {
        if (lastBracket_ != -1) brackets_[lastBracket_].bracketAfter = true;
        brackets_.push_back(Bracket{node, lastBracket_, lastDelim_, pos_, image, true, false});
        lastBracket_ = static_cast<int>(brackets_.size() - 1);
    }

    void CloseBracket() {
        const size_t start = pos_;
        ++pos_;
        if (lastBracket_ == -1) {
            AddText("]");
            return;
        }
        const Bracket opener = brackets_[lastBracket_];
        if (!opener.active) {
            AddText("]");
            lastBracket_ = opener.prev;
            return;
        }
        const size_t save = pos_;
        bool matched = false;
        std::string dest, title;
        if (pos_ < s_.size() && s_[pos_] == '(') {
            ++pos_;
            SkipSpnl(s_, pos_);
            if (ParseDestination(s_, pos_, dest)) {
                const size_t beforeTitle = pos_;
                SkipSpnl(s_, pos_);
                if (pos_ != beforeTitle && !ParseTitle(s_, pos_, title)) title.clear();
                SkipSpnl(s_, pos_);
                if (pos_ < s_.size() && s_[pos_] == ')') {
                    ++pos_;
                    matched = true;
                }
            }
            if (!matched) {
                pos_ = save;
                dest.clear();
                title.clear();
            }
        }
        if (!matched) {
            const size_t beforeLabel = pos_;
            const size_t n = ParseLabel(s_, pos_);
            std::string label;
            if (n > 2) label = std::string(s_.substr(beforeLabel + 1, n - 2));
            else if (!opener.bracketAfter) label = std::string(s_.substr(opener.index, start - opener.index));
            if (n == 0) pos_ = save;
            else pos_ = beforeLabel + n;
            if (!label.empty() && label.size() <= static_cast<size_t>(kMaxLinkLabel)) {
                const auto it = refs_.find(NormalizeLabel(label));
                if (it != refs_.end()) {
                    dest = it->second.url;
                    title = it->second.title;
                    matched = true;
                }
            }
            if (!matched) pos_ = save;
        }
        if (!matched) {
            lastBracket_ = opener.prev;
            pos_ = start + 1;
            AddText("]");
            return;
        }
        const int link = NewNode(opener.image ? Inline::Image : Inline::Link);
        nodes_[link].url = dest;
        nodes_[link].title = title;
        for (int n = nodes_[opener.node].next; n != -1;) {
            const int next = nodes_[n].next;
            Append(link, n);
            n = next;
        }
        Append(root_, link);
        ProcessEmphasis(opener.prevDelim);
        lastBracket_ = opener.prev;
        Unlink(opener.node);
        if (!opener.image)
            for (int b = lastBracket_; b != -1; b = brackets_[b].prev)
                if (!brackets_[b].image) brackets_[b].active = false;
    }

    // An autolink or raw HTML at '<'.
    bool Angle() {
        const std::string_view rest = s_.substr(pos_ + 1);
        // <scheme:...>
        size_t p = 0;
        if (p < rest.size() && IsAlpha(rest[p])) {
            ++p;
            while (p < rest.size() && p <= 32 && (IsAlnum(rest[p]) || rest[p] == '+' || rest[p] == '.' || rest[p] == '-')) ++p;
            if (p >= 2 && p <= 32 && p < rest.size() && rest[p] == ':') {
                size_t e = p + 1;
                while (e < rest.size() && rest[e] != '>' && rest[e] != '<' && static_cast<unsigned char>(rest[e]) > 0x20) ++e;
                if (e < rest.size() && rest[e] == '>') {
                    const std::string uri(rest.substr(0, e));
                    const int link = NewNode(Inline::Link);
                    nodes_[link].url = uri;
                    Append(link, NewNode(Inline::Text, uri));
                    Append(root_, link);
                    pos_ += e + 2;
                    return true;
                }
            }
        }
        // <user@example.com>
        {
            size_t e = 0;
            while (e < rest.size() && (IsAlnum(rest[e]) || std::strchr(".!#$%&'*+/=?^_`{|}~-", rest[e]))) ++e;
            if (e > 0 && e < rest.size() && rest[e] == '@') {
                size_t d = e + 1;
                bool ok = true;
                int labels = 0;
                for (;;) {
                    const size_t label = d;
                    if (d >= rest.size() || !IsAlnum(rest[d])) {
                        ok = false;
                        break;
                    }
                    while (d < rest.size() && (IsAlnum(rest[d]) || rest[d] == '-') && d - label < 63) ++d;
                    if (rest[d - 1] == '-') {
                        ok = false;
                        break;
                    }
                    ++labels;
                    if (d < rest.size() && rest[d] == '.') {
                        ++d;
                        continue;
                    }
                    break;
                }
                if (ok && labels > 0 && d < rest.size() && rest[d] == '>') {
                    const std::string mail(rest.substr(0, d));
                    const int link = NewNode(Inline::Link);
                    nodes_[link].url = "mailto:" + mail;
                    Append(link, NewNode(Inline::Text, mail));
                    Append(root_, link);
                    pos_ += d + 2;
                    return true;
                }
            }
        }
        if (const size_t n = MatchHtmlInline(s_, pos_)) {
            Add(Inline::Html, std::string(s_.substr(pos_, n)));
            pos_ += n;
            return true;
        }
        return false;
    }

    std::vector<Inline> Build(int parent, int depth) {
        std::vector<Inline> out;
        for (int n = nodes_[parent].first; n != -1; n = nodes_[n].next) {
            const Node& x = nodes_[n];
            if (x.kind == Inline::Text) {
                if (x.text.empty()) continue;
                if (!out.empty() && out.back().kind == Inline::Text) {
                    out.back().text += x.text;
                    continue;
                }
            }
            Inline i;
            i.kind = x.kind;
            i.text = x.text;
            i.url = x.url;
            i.title = x.title;
            if (x.first != -1) {
                if (depth < kMaxNesting) {
                    i.children = Build(n, depth + 1);
                } else {
                    Inline t;
                    t.text = "...";
                    i.children.push_back(std::move(t));
                }
            }
            out.push_back(std::move(i));
        }
        return out;
    }

    // GitHub's links in text: www.x.y, http(s)://x.y and user@x.y, outside links.
    static void Autolink(std::vector<Inline>& inlines) {
        for (size_t k = 0; k < inlines.size(); ++k) {
            Inline& in = inlines[k];
            if (in.kind == Inline::Link || in.kind == Inline::Image) continue;
            if (in.kind != Inline::Text) {
                Autolink(in.children);
                continue;
            }
            std::vector<Inline> parts;
            if (!SplitLinks(in.text, parts)) continue;
            inlines.erase(inlines.begin() + static_cast<std::ptrdiff_t>(k));
            inlines.insert(inlines.begin() + static_cast<std::ptrdiff_t>(k), parts.begin(), parts.end());
            k += parts.size() - 1;
        }
    }

    static size_t DomainEnd(std::string_view s, size_t p, bool needDot) {
        const size_t start = p;
        int dots = 0;
        size_t lastDot = npos, prevDot = npos;
        while (p < s.size() && (IsAlnum(s[p]) || s[p] == '-' || s[p] == '_' || s[p] == '.' || static_cast<unsigned char>(s[p]) >= 0x80)) {
            if (s[p] == '.') {
                ++dots;
                prevDot = lastDot;
                lastDot = p;
            }
            ++p;
        }
        if (p == start) return npos;
        if (needDot && dots == 0) return npos;
        // No underscore in the last two labels.
        const size_t check = prevDot == npos ? start : prevDot;
        for (size_t i = check; i < p; ++i)
            if (s[i] == '_') return npos;
        return p;
    }

    static size_t TrimLinkEnd(std::string_view s, size_t start, size_t end) {
        for (;;) {
            if (end <= start) return end;
            const char c = s[end - 1];
            if (std::strchr("?!.,:*_~'\"", c)) {
                --end;
            } else if (c == ')') {
                size_t open = 0, close = 0;
                for (size_t i = start; i < end; ++i) {
                    if (s[i] == '(') ++open;
                    else if (s[i] == ')') ++close;
                }
                if (close > open) --end;
                else return end;
            } else if (c == ';') {
                size_t a = end - 1;
                while (a > start && IsAlnum(s[a - 1])) --a;
                if (a > start && s[a - 1] == '&' && a < end - 1) end = a - 1;
                else return end;
            } else {
                return end;
            }
        }
    }

    static bool SplitLinks(const std::string& text, std::vector<Inline>& parts) {
        const std::string_view s(text);
        size_t from = 0;
        bool any = false;
        auto boundary = [&](size_t at) { return at == 0 || std::strchr(" \t\n*_~(", s[at - 1]) != nullptr; };
        auto emit = [&](size_t a, size_t b, std::string url) {
            if (a > from) {
                Inline t;
                t.text = std::string(s.substr(from, a - from));
                parts.push_back(std::move(t));
            }
            Inline link;
            link.kind = Inline::Link;
            link.url = std::move(url);
            Inline t;
            t.text = std::string(s.substr(a, b - a));
            link.children.push_back(std::move(t));
            parts.push_back(std::move(link));
            from = b;
            any = true;
        };
        for (size_t i = 0; i < s.size();) {
            size_t schemeEnd = 0;
            bool www = false;
            if (boundary(i) && StartsWithNoCase(s.substr(i), "www.")) {
                www = true;
                schemeEnd = i;
            } else if (boundary(i) && StartsWithNoCase(s.substr(i), "https://")) {
                schemeEnd = i + 8;
            } else if (boundary(i) && StartsWithNoCase(s.substr(i), "http://")) {
                schemeEnd = i + 7;
            }
            if (www || schemeEnd) {
                const size_t domain = DomainEnd(s, schemeEnd, true);
                if (domain != npos) {
                    size_t end = domain;
                    while (end < s.size() && !IsSpaceOrTab(s[end]) && s[end] != '\n' && s[end] != '<') ++end;
                    end = TrimLinkEnd(s, i, end);
                    if (end > (www ? i + 4 : schemeEnd)) {
                        const std::string shown(s.substr(i, end - i));
                        emit(i, end, www ? "http://" + shown : shown);
                        i = end;
                        continue;
                    }
                }
            }
            if (s[i] == '@' && i > from) {
                size_t a = i;
                while (a > from && (IsAlnum(s[a - 1]) || std::strchr(".+-_", s[a - 1]))) --a;
                if (a < i && boundary(a)) {
                    const size_t domain = DomainEnd(s, i + 1, true);
                    if (domain != npos) {
                        size_t end = domain;
                        while (end > i + 1 && s[end - 1] == '.') --end;
                        if (end > i + 1 && s[end - 1] != '-' && s[end - 1] != '_' && s.substr(i + 1, end - i - 1).find('.') != npos) {
                            emit(a, end, "mailto:" + std::string(s.substr(a, end - a)));
                            i = end;
                            continue;
                        }
                    }
                }
            }
            ++i;
        }
        if (!any) return false;
        if (from < s.size()) {
            Inline t;
            t.text = std::string(s.substr(from));
            parts.push_back(std::move(t));
        }
        return true;
    }
};

// --- Blocks

struct BNode {
    Block::Kind kind = Block::Document;
    int parent = -1;
    std::vector<int> children;
    bool open = true;
    int startLine = 0, endLine = 0;
    std::string content;
    // Lists and items
    bool ordered = false;
    char bullet = 0, delimiter = 0;
    int start = 1, markerOffset = 0, padding = 0;
    bool tight = true;
    int task = -1;
    // Code and HTML
    bool fenced = false;
    char fenceChar = 0;
    int fenceLength = 0, fenceOffset = 0, htmlType = 0;
    std::string info;
    int level = 0;
    // Tables
    std::vector<Align> align;
};

class BlockParser {
public:
    explicit BlockParser(const Options& options) : options_(options) {}

    Block Parse(std::string_view text) {
        nodes_.clear();
        nodes_.push_back(BNode{});
        tip_ = oldTip_ = lastMatched_ = 0;
        lineNumber_ = 0;
        // Lines, split at \n, \r\n and \r; NUL becomes U+FFFD.
        size_t i = 0;
        while (i < text.size()) {
            size_t e = i;
            while (e < text.size() && text[e] != '\n' && text[e] != '\r') ++e;
            std::string line(text.substr(i, e - i));
            if (line.find('\0') != npos) {
                std::string fixed;
                for (char c : line) {
                    if (c == '\0') fixed += "\xEF\xBF\xBD";
                    else fixed += c;
                }
                line = std::move(fixed);
            }
            Incorporate(line);
            if (e < text.size() && text[e] == '\r' && e + 1 < text.size() && text[e + 1] == '\n') ++e;
            i = e + 1;
        }
        while (tip_ != -1) Finalize(tip_, lineNumber_);
        InlineParser inl(refs_, options_);
        return Convert(0, inl, 0);
    }

private:
    const Options& options_;
    std::vector<BNode> nodes_;
    RefMap refs_;
    int tip_ = 0, oldTip_ = 0, lastMatched_ = 0;
    int lineNumber_ = 0;
    bool allClosed_ = true;
    std::string line_;
    size_t offset_ = 0, nextNonspace_ = 0;
    int column_ = 0, nextNonspaceColumn_ = 0, indent_ = 0;
    bool indented_ = false, blank_ = false, partialTab_ = false;
    bool lineUsed_ = false;  // the line was a table's delimiter row

    static bool CanContain(Block::Kind parent, Block::Kind child) {
        switch (parent) {
            case Block::Document:
            case Block::Quote:
            case Block::Item: return child != Block::Item;
            case Block::List: return child == Block::Item;
            default: return false;
        }
    }
    static bool AcceptsLines(Block::Kind k) {
        return k == Block::Paragraph || k == Block::CodeBlock || k == Block::HtmlBlock || k == Block::Table;
    }
    int LastChild(int n) const { return nodes_[n].children.empty() ? -1 : nodes_[n].children.back(); }
    char Peek(size_t at) const { return at < line_.size() ? line_[at] : '\0'; }

    void FindNextNonspace() {
        size_t i = offset_;
        int cols = column_;
        char c = 0;
        while (i < line_.size()) {
            c = line_[i];
            if (c == ' ') {
                ++i;
                ++cols;
            } else if (c == '\t') {
                ++i;
                cols += 4 - (cols % 4);
            } else {
                break;
            }
        }
        blank_ = i >= line_.size();
        nextNonspace_ = i;
        nextNonspaceColumn_ = cols;
        indent_ = nextNonspaceColumn_ - column_;
        indented_ = indent_ >= 4;
    }
    void AdvanceNextNonspace() {
        offset_ = nextNonspace_;
        column_ = nextNonspaceColumn_;
        partialTab_ = false;
    }
    void AdvanceOffset(int count, bool columns) {
        while (count > 0 && offset_ < line_.size()) {
            const char c = line_[offset_];
            if (c == '\t') {
                const int toTab = 4 - (column_ % 4);
                if (columns) {
                    partialTab_ = toTab > count;
                    const int advance = toTab > count ? count : toTab;
                    column_ += advance;
                    offset_ += partialTab_ ? 0 : 1;
                    count -= advance;
                } else {
                    partialTab_ = false;
                    column_ += toTab;
                    offset_ += 1;
                    count -= 1;
                }
            } else {
                partialTab_ = false;
                ++offset_;
                ++column_;
                --count;
            }
        }
    }
    void AddLine() {
        if (partialTab_) {
            ++offset_;
            const int toTab = 4 - (column_ % 4);
            nodes_[tip_].content.append(static_cast<size_t>(toTab), ' ');
        }
        if (offset_ < line_.size()) nodes_[tip_].content.append(line_, offset_, npos);
        nodes_[tip_].content += '\n';
    }
    int AddChild(Block::Kind kind) {
        while (!CanContain(nodes_[tip_].kind, kind)) Finalize(tip_, lineNumber_ - 1);
        BNode n;
        n.kind = kind;
        n.parent = tip_;
        n.startLine = lineNumber_;
        nodes_.push_back(std::move(n));
        const int index = static_cast<int>(nodes_.size() - 1);
        nodes_[tip_].children.push_back(index);
        tip_ = index;
        return index;
    }
    void CloseUnmatched() {
        if (allClosed_) return;
        while (oldTip_ != lastMatched_) {
            const int parent = nodes_[oldTip_].parent;
            Finalize(oldTip_, lineNumber_ - 1);
            oldTip_ = parent;
        }
        allClosed_ = true;
    }
    int Depth(int n) const {
        int d = 0;
        while (n > 0) {
            n = nodes_[n].parent;
            ++d;
        }
        return d;
    }

    // 0: matched; 1: not matched; 2: the line is used up (a closing fence).
    int Continue(int n) {
        BNode& b = nodes_[n];
        switch (b.kind) {
            case Block::Quote:
                if (!indented_ && Peek(nextNonspace_) == '>') {
                    AdvanceNextNonspace();
                    AdvanceOffset(1, false);
                    if (IsSpaceOrTab(Peek(offset_))) AdvanceOffset(1, true);
                    return 0;
                }
                return 1;
            case Block::Item:
                if (blank_) {
                    if (b.children.empty()) return 1;
                    AdvanceNextNonspace();
                } else if (indent_ >= b.markerOffset + b.padding) {
                    AdvanceOffset(b.markerOffset + b.padding, true);
                } else {
                    return 1;
                }
                return 0;
            case Block::Heading:
            case Block::Rule: return 1;
            case Block::CodeBlock:
                if (b.fenced) {
                    if (indent_ <= 3 && Peek(nextNonspace_) == b.fenceChar) {
                        size_t p = nextNonspace_;
                        while (p < line_.size() && line_[p] == b.fenceChar) ++p;
                        const size_t length = p - nextNonspace_;
                        while (p < line_.size() && IsSpaceOrTab(line_[p])) ++p;
                        if (static_cast<int>(length) >= b.fenceLength && p >= line_.size()) {
                            Finalize(n, lineNumber_);
                            return 2;
                        }
                    }
                    int i = b.fenceOffset;
                    while (i > 0 && IsSpaceOrTab(Peek(offset_))) {
                        AdvanceOffset(1, true);
                        --i;
                    }
                } else {
                    if (indent_ >= 4) AdvanceOffset(4, true);
                    else if (blank_) AdvanceNextNonspace();
                    else return 1;
                }
                return 0;
            case Block::HtmlBlock: return blank_ && (b.htmlType == 6 || b.htmlType == 7) ? 1 : 0;
            case Block::Paragraph:
            case Block::Table: return blank_ ? 1 : 0;
            default: return 0;
        }
    }

    struct ListData {
        bool ordered = false;
        char bullet = 0, delimiter = 0;
        int start = 1, markerOffset = 0, padding = 0;
    };

    bool ParseListMarker(int container, ListData& data) {
        if (indent_ >= 4) return false;
        const std::string_view rest = std::string_view(line_).substr(nextNonspace_);
        data = ListData{};
        data.markerOffset = indent_;
        size_t markerLength = 0;
        if (!rest.empty() && (rest[0] == '*' || rest[0] == '+' || rest[0] == '-')) {
            data.bullet = rest[0];
            markerLength = 1;
        } else {
            size_t d = 0;
            while (d < rest.size() && d < 9 && IsDigit(rest[d])) ++d;
            if (d == 0 || d >= rest.size() || (rest[d] != '.' && rest[d] != ')')) return false;
            const int start = std::atoi(std::string(rest.substr(0, d)).c_str());
            if (nodes_[container].kind == Block::Paragraph && start != 1) return false;
            data.ordered = true;
            data.start = start;
            data.delimiter = rest[d];
            markerLength = d + 1;
        }
        const char next = markerLength < rest.size() ? rest[markerLength] : '\0';
        if (!(next == '\0' || next == ' ' || next == '\t')) return false;
        if (nodes_[container].kind == Block::Paragraph && IsBlankString(rest.substr(markerLength))) return false;
        AdvanceNextNonspace();
        AdvanceOffset(static_cast<int>(markerLength), true);
        const int spacesStartCol = column_;
        const size_t spacesStartOffset = offset_;
        do {
            AdvanceOffset(1, true);
        } while (column_ - spacesStartCol < 5 && IsSpaceOrTab(Peek(offset_)));
        const bool blankItem = offset_ >= line_.size();
        const int spacesAfter = column_ - spacesStartCol;
        if (spacesAfter >= 5 || spacesAfter < 1 || blankItem) {
            data.padding = static_cast<int>(markerLength) + 1;
            column_ = spacesStartCol;
            offset_ = spacesStartOffset;
            partialTab_ = false;
            if (IsSpaceOrTab(Peek(offset_))) AdvanceOffset(1, true);
        } else {
            data.padding = static_cast<int>(markerLength) + spacesAfter;
        }
        return true;
    }

    static bool IsTableDelimiterCell(const std::string& c) {
        if (c.empty()) return false;
        size_t a = 0, b = c.size();
        if (c[a] == ':') ++a;
        if (b > a && c[b - 1] == ':') --b;
        if (a >= b) return false;
        for (size_t i = a; i < b; ++i)
            if (c[i] != '-') return false;
        return true;
    }

    static std::vector<std::string> SplitRow(std::string_view line) {
        std::string t = TrimSpaces(line);
        if (!t.empty() && t[0] == '|') t.erase(0, 1);
        if (!t.empty() && t.back() == '|' && !(t.size() >= 2 && t[t.size() - 2] == '\\')) t.pop_back();
        std::vector<std::string> cells;
        std::string cell;
        for (size_t i = 0; i < t.size(); ++i) {
            if (t[i] == '\\' && i + 1 < t.size() && t[i + 1] == '|') {
                cell += '|';
                ++i;
            } else if (t[i] == '|') {
                cells.push_back(TrimSpaces(cell));
                cell.clear();
            } else {
                cell += t[i];
            }
        }
        cells.push_back(TrimSpaces(cell));
        return cells;
    }

    // 0: no start here; 1: a container started (look for more); 2: a leaf started.
    int TryStarts(int& container) {
        const std::string_view rest = std::string_view(line_).substr(nextNonspace_);
        const char c = Peek(nextNonspace_);
        // Block quote
        if (!indented_ && c == '>') {
            if (Depth(container) >= kMaxNesting) return 0;
            AdvanceNextNonspace();
            AdvanceOffset(1, false);
            if (IsSpaceOrTab(Peek(offset_))) AdvanceOffset(1, true);
            CloseUnmatched();
            container = AddChild(Block::Quote);
            return 1;
        }
        // ATX heading
        if (!indented_ && c == '#') {
            size_t level = 0;
            while (level < rest.size() && rest[level] == '#') ++level;
            if (level <= 6 && (level == rest.size() || IsSpaceOrTab(rest[level]))) {
                AdvanceNextNonspace();
                AdvanceOffset(static_cast<int>(level), false);
                CloseUnmatched();
                container = AddChild(Block::Heading);
                nodes_[container].level = static_cast<int>(level);
                std::string text = line_.substr(std::min(offset_, line_.size()));
                // A closing run of #s, after white space (or the whole text).
                std::string trimmed = text;
                while (!trimmed.empty() && IsSpaceOrTab(trimmed.back())) trimmed.pop_back();
                size_t hashes = trimmed.size();
                while (hashes > 0 && trimmed[hashes - 1] == '#') --hashes;
                if (hashes < trimmed.size() && (hashes == 0 || IsSpaceOrTab(trimmed[hashes - 1]))) trimmed.resize(hashes);
                nodes_[container].content = TrimSpaces(trimmed);
                AdvanceOffset(static_cast<int>(line_.size() - offset_), false);
                return 2;
            }
        }
        // Fenced code
        if (!indented_ && (c == '`' || c == '~')) {
            size_t n = 0;
            while (n < rest.size() && rest[n] == c) ++n;
            if (n >= 3 && !(c == '`' && rest.substr(n).find('`') != npos)) {
                CloseUnmatched();
                container = AddChild(Block::CodeBlock);
                BNode& b = nodes_[container];
                b.fenced = true;
                b.fenceLength = static_cast<int>(n);
                b.fenceChar = c;
                b.fenceOffset = indent_;
                AdvanceNextNonspace();
                AdvanceOffset(static_cast<int>(n), false);
                return 2;
            }
        }
        // HTML block
        if (!indented_ && c == '<') {
            const bool paragraph = nodes_[container].kind == Block::Paragraph ||
                                   (!allClosed_ && !blank_ && nodes_[tip_].kind == Block::Paragraph);
            if (const int type = HtmlBlockStart(rest, paragraph)) {
                CloseUnmatched();
                container = AddChild(Block::HtmlBlock);
                nodes_[container].htmlType = type;
                return 2;
            }
        }
        // Setext heading underline
        if (!indented_ && nodes_[container].kind == Block::Paragraph && (c == '=' || c == '-')) {
            size_t n = 0;
            while (n < rest.size() && rest[n] == c) ++n;
            size_t p = n;
            while (p < rest.size() && IsSpaceOrTab(rest[p])) ++p;
            if (p == rest.size()) {
                CloseUnmatched();
                BNode& para = nodes_[container];
                TakeReferences(para.content, refs_);
                if (!IsBlankString(nodes_[container].content)) {
                    nodes_[container].kind = Block::Heading;
                    nodes_[container].level = c == '=' ? 1 : 2;
                    AdvanceOffset(static_cast<int>(line_.size() - offset_), false);
                    return 2;
                }
            }
        }
        // A table: the paragraph's last line is the header, this line its delimiter row.
        if (options_.gfm && !indented_ && nodes_[container].kind == Block::Paragraph && container == tip_ &&
            (c == '|' || c == ':' || c == '-')) {
            const std::vector<std::string> delims = SplitRow(rest);
            if (std::all_of(delims.begin(), delims.end(), IsTableDelimiterCell)) {
                std::string& content = nodes_[container].content;
                const size_t lastBreak = content.size() >= 2 ? content.rfind('\n', content.size() - 2) : npos;
                const size_t headerStart = lastBreak == npos ? 0 : lastBreak + 1;
                const std::string header = content.substr(headerStart, content.size() - headerStart - 1);
                const bool pipe = rest.find('|') != npos || header.find('|') != npos;
                if (pipe && SplitRow(header).size() == delims.size()) {
                    std::vector<Align> align;
                    for (const std::string& d : delims) {
                        const bool l = d.front() == ':', r = d.back() == ':';
                        align.push_back(l && r ? Align::Center : r ? Align::Right : l ? Align::Left : Align::None);
                    }
                    int table;
                    if (headerStart > 0) {
                        content.resize(headerStart);
                        Finalize(container, lineNumber_ - 2);
                        table = AddChild(Block::Table);
                        nodes_[table].startLine = lineNumber_ - 1;
                    } else {
                        table = container;
                        nodes_[table].kind = Block::Table;
                    }
                    nodes_[table].content = header + "\n";
                    nodes_[table].align = std::move(align);
                    container = table;
                    lineUsed_ = true;
                    return 2;
                }
            }
        }
        // Thematic break
        if (!indented_ && (c == '*' || c == '_' || c == '-')) {
            int count = 0;
            bool only = true;
            for (char x : rest) {
                if (x == c) ++count;
                else if (!IsSpaceOrTab(x)) {
                    only = false;
                    break;
                }
            }
            if (only && count >= 3) {
                CloseUnmatched();
                container = AddChild(Block::Rule);
                AdvanceOffset(static_cast<int>(line_.size() - offset_), false);
                return 2;
            }
        }
        // List item
        if (!indented_ || nodes_[container].kind == Block::List) {
            ListData data;
            if (Depth(container) < kMaxNesting && ParseListMarker(container, data)) {
                CloseUnmatched();
                const BNode& t = nodes_[tip_];
                const bool same = t.kind == Block::List && t.ordered == data.ordered && t.bullet == data.bullet &&
                                  t.delimiter == data.delimiter;
                if (!same) {
                    container = AddChild(Block::List);
                    BNode& list = nodes_[container];
                    list.ordered = data.ordered;
                    list.bullet = data.bullet;
                    list.delimiter = data.delimiter;
                    list.start = data.start;
                }
                container = AddChild(Block::Item);
                BNode& item = nodes_[container];
                item.ordered = data.ordered;
                item.bullet = data.bullet;
                item.delimiter = data.delimiter;
                item.markerOffset = data.markerOffset;
                item.padding = data.padding;
                return 1;
            }
        }
        // Indented code
        if (indented_ && nodes_[tip_].kind != Block::Paragraph && !blank_) {
            AdvanceOffset(4, true);
            CloseUnmatched();
            container = AddChild(Block::CodeBlock);
            return 2;
        }
        return 0;
    }

    void Incorporate(const std::string& line) {
        line_ = line;
        offset_ = 0;
        column_ = 0;
        blank_ = false;
        partialTab_ = false;
        ++lineNumber_;
        oldTip_ = tip_;
        lineUsed_ = false;
        int container = 0;
        for (int last; (last = LastChild(container)) != -1 && nodes_[last].open;) {
            container = last;
            FindNextNonspace();
            const int r = Continue(container);
            if (r == 2) return;
            if (r == 1) {
                container = nodes_[container].parent;
                break;
            }
        }
        allClosed_ = container == oldTip_;
        lastMatched_ = container;
        bool matchedLeaf = nodes_[container].kind != Block::Paragraph && nodes_[container].kind != Block::Table &&
                           AcceptsLines(nodes_[container].kind);
        while (!matchedLeaf) {
            FindNextNonspace();
            const char c = Peek(nextNonspace_);
            if (!indented_ && !std::strchr("#`~*+_=<>-0123456789|:", c ? c : ' ')) {
                AdvanceNextNonspace();
                break;
            }
            const int r = TryStarts(container);
            if (r == 1) continue;
            if (r == 2) {
                matchedLeaf = true;
                break;
            }
            AdvanceNextNonspace();
            break;
        }
        if (lineUsed_) return;
        if (!allClosed_ && !blank_ && nodes_[tip_].kind == Block::Paragraph) {
            AddLine();  // lazy continuation
            return;
        }
        CloseUnmatched();
        const Block::Kind kind = nodes_[container].kind;
        if (AcceptsLines(kind)) {
            AddLine();
            if (kind == Block::HtmlBlock && nodes_[container].htmlType >= 1 && nodes_[container].htmlType <= 5 &&
                HtmlBlockEnds(nodes_[container].htmlType, std::string_view(line_).substr(std::min(offset_, line_.size()))))
                Finalize(container, lineNumber_);
        } else if (offset_ < line_.size() && !blank_) {
            AddChild(Block::Paragraph);
            AdvanceNextNonspace();
            AddLine();
        }
    }

    bool EndsWithBlankLine(int n, int next) const { return next != -1 && nodes_[n].endLine != nodes_[next].startLine - 1; }

    void Finalize(int n, int line) {
        if (n == -1) return;
        const int above = nodes_[n].parent;
        BNode& b = nodes_[n];
        b.open = false;
        b.endLine = line;
        switch (b.kind) {
            case Block::Paragraph: {
                TakeReferences(b.content, refs_);
                if (IsBlankString(b.content) && above != -1) {
                    auto& siblings = nodes_[above].children;
                    siblings.erase(std::remove(siblings.begin(), siblings.end(), n), siblings.end());
                }
                break;
            }
            case Block::CodeBlock:
                if (b.fenced) {
                    const size_t lineEnd = b.content.find('\n');
                    b.info = Unescape(TrimSpaces(b.content.substr(0, lineEnd)));
                    b.content = lineEnd == npos ? std::string() : b.content.substr(lineEnd + 1);
                } else {
                    // Blank lines at the end are dropped.
                    size_t p = b.content.size();
                    while (p > 0) {
                        size_t q = p;
                        while (q > 0 && b.content[q - 1] == ' ') --q;
                        if (q > 0 && b.content[q - 1] == '\n') p = q - 1;
                        else break;
                    }
                    if (p < b.content.size()) b.content = b.content.substr(0, p) + "\n";
                }
                break;
            case Block::HtmlBlock: {
                size_t end = b.content.size();
                while (end > 0) {
                    size_t q = end;
                    while (q > 0 && b.content[q - 1] == ' ') --q;
                    if (q > 0 && b.content[q - 1] == '\n') end = q - 1;
                    else break;
                }
                b.content.resize(end);
                break;
            }
            case Block::Item:
                b.endLine = b.children.empty() ? b.startLine : nodes_[b.children.back()].endLine;
                break;
            case Block::List: {
                const std::vector<int> items = b.children;
                bool tight = true;
                for (size_t i = 0; i < items.size() && tight; ++i) {
                    const int next = i + 1 < items.size() ? items[i + 1] : -1;
                    if (EndsWithBlankLine(items[i], next)) tight = false;
                    const std::vector<int>& sub = nodes_[items[i]].children;
                    for (size_t k = 0; k < sub.size() && tight; ++k)
                        if (EndsWithBlankLine(sub[k], k + 1 < sub.size() ? sub[k + 1] : -1)) tight = false;
                }
                nodes_[n].tight = tight;
                if (!items.empty()) nodes_[n].endLine = nodes_[items.back()].endLine;
                break;
            }
            default: break;
        }
        tip_ = above;
    }

    Block Convert(int n, InlineParser& inl, int depth) {
        const BNode& b = nodes_[n];
        Block out;
        out.kind = b.kind;
        switch (b.kind) {
            case Block::Paragraph: out.inlines = inl.Parse(TrimSpaces(b.content)); break;
            case Block::Heading:
                out.level = b.level;
                out.inlines = inl.Parse(TrimSpaces(b.content));
                break;
            case Block::CodeBlock:
                out.fenced = b.fenced;
                out.info = b.info;
                out.literal = b.content;
                break;
            case Block::HtmlBlock: out.literal = b.content; break;
            case Block::List:
                out.ordered = b.ordered;
                out.tight = b.tight;
                out.start = b.start;
                out.marker = b.ordered ? b.delimiter : b.bullet;
                break;
            case Block::Table: {
                out.align = b.align;
                size_t from = 0;
                while (from < b.content.size()) {
                    size_t e = b.content.find('\n', from);
                    if (e == npos) e = b.content.size();
                    std::vector<std::string> cells = SplitRow(std::string_view(b.content).substr(from, e - from));
                    cells.resize(out.align.size());
                    std::vector<std::vector<Inline>> row;
                    for (const std::string& cell : cells) row.push_back(inl.Parse(cell));
                    out.rows.push_back(std::move(row));
                    from = e + 1;
                }
                break;
            }
            default: break;
        }
        if (depth < kMaxNesting + 4) {
            for (int c : b.children) {
                Block child = Convert(c, inl, depth + 1);
                out.children.push_back(std::move(child));
            }
        }
        // A task list item: "[ ]" or "[x]" starting its first paragraph.
        if (options_.gfm && out.kind == Block::Item && !out.children.empty() && out.children[0].kind == Block::Paragraph) {
            std::vector<Inline>& first = out.children[0].inlines;
            if (!first.empty() && first[0].kind == Inline::Text) {
                std::string& t = first[0].text;
                if (t.size() > 3 && t[0] == '[' && (t[1] == ' ' || t[1] == 'x' || t[1] == 'X') && t[2] == ']' && IsSpaceOrTab(t[3])) {
                    out.task = t[1] == ' ' ? 0 : 1;
                    t.erase(0, 4);
                    if (t.empty()) first.erase(first.begin());
                }
            }
        }
        return out;
    }
};

// --- HTML

std::string Escape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

// As the reference implementations percent-encode link destinations.
std::string NormalizeUrl(std::string_view s) {
    static const char* const kHex = "0123456789ABCDEF";
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == '%' && i + 2 < s.size() && IsHex(s[i + 1]) && IsHex(s[i + 2])) {
            out += s.substr(i, 3);
            i += 2;
        } else if (IsAlnum(static_cast<char>(c)) || std::strchr(";/?:@&=+$,-_.!~*'()#", static_cast<char>(c))) {
            if (c == '&') out += "&amp;";
            else if (c == '\'') out += "'";
            else out += static_cast<char>(c);
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        }
    }
    return out;
}

void InlinesHtml(const std::vector<Inline>& inlines, std::string& out) {
    for (const Inline& i : inlines) {
        switch (i.kind) {
            case Inline::Text: out += Escape(i.text); break;
            case Inline::SoftBreak: out += '\n'; break;
            case Inline::HardBreak: out += "<br />\n"; break;
            case Inline::Code: out += "<code>" + Escape(i.text) + "</code>"; break;
            case Inline::Html: out += i.text; break;
            case Inline::Emphasis:
                out += "<em>";
                InlinesHtml(i.children, out);
                out += "</em>";
                break;
            case Inline::Strong:
                out += "<strong>";
                InlinesHtml(i.children, out);
                out += "</strong>";
                break;
            case Inline::Strikethrough:
                out += "<del>";
                InlinesHtml(i.children, out);
                out += "</del>";
                break;
            case Inline::Link:
                out += "<a href=\"" + NormalizeUrl(i.url) + "\"";
                if (!i.title.empty()) out += " title=\"" + Escape(i.title) + "\"";
                out += ">";
                InlinesHtml(i.children, out);
                out += "</a>";
                break;
            case Inline::Image:
                out += "<img src=\"" + NormalizeUrl(i.url) + "\" alt=\"" + Escape(PlainText(i.children)) + "\"";
                if (!i.title.empty()) out += " title=\"" + Escape(i.title) + "\"";
                out += " />";
                break;
        }
    }
}

void Cr(std::string& out) {
    if (!out.empty() && out.back() != '\n') out += '\n';
}

void BlockHtml(const Block& b, std::string& out, bool tight) {
    switch (b.kind) {
        case Block::Document:
            for (const Block& c : b.children) BlockHtml(c, out, false);
            break;
        case Block::Paragraph:
            if (tight) {
                InlinesHtml(b.inlines, out);
            } else {
                Cr(out);
                out += "<p>";
                InlinesHtml(b.inlines, out);
                out += "</p>";
                Cr(out);
            }
            break;
        case Block::Heading: {
            const std::string level = std::to_string(b.level);
            Cr(out);
            out += "<h" + level + ">";
            InlinesHtml(b.inlines, out);
            out += "</h" + level + ">";
            Cr(out);
            break;
        }
        case Block::CodeBlock: {
            Cr(out);
            out += "<pre><code";
            const std::string word = b.info.substr(0, b.info.find_first_of(" \t"));
            if (!word.empty()) out += " class=\"language-" + Escape(word) + "\"";
            out += ">" + Escape(b.literal) + "</code></pre>";
            Cr(out);
            break;
        }
        case Block::HtmlBlock:
            Cr(out);
            out += b.literal;
            Cr(out);
            break;
        case Block::Rule:
            Cr(out);
            out += "<hr />";
            Cr(out);
            break;
        case Block::Quote:
            Cr(out);
            out += "<blockquote>";
            Cr(out);
            for (const Block& c : b.children) BlockHtml(c, out, false);
            Cr(out);
            out += "</blockquote>";
            Cr(out);
            break;
        case Block::List:
            Cr(out);
            if (b.ordered) out += b.start != 1 ? "<ol start=\"" + std::to_string(b.start) + "\">" : std::string("<ol>");
            else out += "<ul>";
            Cr(out);
            for (const Block& item : b.children) {
                out += "<li>";
                if (item.task >= 0) out += item.task ? "<input checked=\"\" disabled=\"\" type=\"checkbox\" /> " : "<input disabled=\"\" type=\"checkbox\" /> ";
                for (const Block& c : item.children) BlockHtml(c, out, b.tight);
                out += "</li>";
                Cr(out);
            }
            out += b.ordered ? "</ol>" : "</ul>";
            Cr(out);
            break;
        case Block::Table: {
            Cr(out);
            out += "<table>\n";
            for (size_t r = 0; r < b.rows.size(); ++r) {
                if (r == 0) out += "<thead>\n";
                if (r == 1) out += "<tbody>\n";
                out += "<tr>\n";
                for (size_t c = 0; c < b.rows[r].size(); ++c) {
                    const char* tag = r == 0 ? "th" : "td";
                    out += std::string("<") + tag;
                    const Align a = c < b.align.size() ? b.align[c] : Align::None;
                    if (a != Align::None) out += std::string(" align=\"") + (a == Align::Left ? "left" : a == Align::Center ? "center" : "right") + "\"";
                    out += ">";
                    InlinesHtml(b.rows[r][c], out);
                    out += std::string("</") + tag + ">\n";
                }
                out += "</tr>\n";
                if (r == 0) out += "</thead>\n";
            }
            if (b.rows.size() > 1) out += "</tbody>\n";
            out += "</table>\n";
            break;
        }
        case Block::Item:
            for (const Block& c : b.children) BlockHtml(c, out, tight);
            break;
    }
}

}  // namespace

Block Parse(std::string_view text, const Options& options) {
    BlockParser parser(options);
    return parser.Parse(text);
}

std::string ToHtml(const Block& document) {
    std::string out;
    BlockHtml(document, out, false);
    return out;
}

std::string PlainText(const std::vector<Inline>& inlines) {
    std::string out;
    for (const Inline& i : inlines) {
        switch (i.kind) {
            case Inline::Text:
            case Inline::Code: out += i.text; break;
            case Inline::SoftBreak:
            case Inline::HardBreak: out += '\n'; break;
            case Inline::Html: break;
            default: out += PlainText(i.children);
        }
    }
    return out;
}

std::string Language(const std::string& info) {
    std::string word = info.substr(0, info.find_first_of(" \t{"));
    for (char& c : word) c = Lower(c);
    return word;
}

}  // namespace tn::inspect::md
