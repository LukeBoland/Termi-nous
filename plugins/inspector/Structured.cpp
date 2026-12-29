#include "Structured.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <utility>

namespace tn::inspect {

namespace {

constexpr int kMaxDepth = 256;
constexpr size_t npos = std::string::npos;

bool Fail(std::string* error, const std::string& message) {
    if (error && error->empty()) *error = message;
    return false;
}

std::string Trim(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return std::string(s.substr(a, b - a));
}

// Lines without their line breaks (CRLF or LF).
std::vector<std::string_view> SplitLines(std::string_view text) {
    std::vector<std::string_view> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == npos) end = text.size();
        std::string_view line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.push_back(line);
        if (end == text.size()) break;
        start = end + 1;
    }
    return lines;
}

bool IsBlank(std::string_view s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
}

void AppendUtf8(std::string& s, uint32_t cp) {
    if (cp < 0x80) {
        s += static_cast<char>(cp);
    } else if (cp < 0x800) {
        s += static_cast<char>(0xC0 | (cp >> 6));
        s += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        s += static_cast<char>(0xE0 | (cp >> 12));
        s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        s += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        s += static_cast<char>(0xF0 | (cp >> 18));
        s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        s += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

bool Hex(std::string_view t, size_t& p, int digits, uint32_t& v) {
    if (p + static_cast<size_t>(digits) > t.size()) return false;
    v = 0;
    for (int i = 0; i < digits; ++i) {
        const char c = t[p + static_cast<size_t>(i)];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
        else return false;
    }
    p += static_cast<size_t>(digits);
    return true;
}

// --- JSON

void SkipSpace(std::string_view t, size_t& p) {
    while (p < t.size() && (t[p] == ' ' || t[p] == '\t' || t[p] == '\n' || t[p] == '\r')) ++p;
}

// A double-quoted string, from the quote at p. `yaml` allows YAML's extra escapes.
bool ParseQuoted(std::string_view t, size_t& p, std::string& out, std::string* error, bool yaml = false) {
    ++p;
    while (p < t.size()) {
        const char c = t[p++];
        if (c == '"') return true;
        if (!yaml && static_cast<unsigned char>(c) < 0x20) return Fail(error, "a control character in a string");
        if (c != '\\') {
            out += c;
            continue;
        }
        if (p >= t.size()) break;
        const char x = t[p++];
        uint32_t cp = 0;
        switch (x) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u':
                if (!Hex(t, p, 4, cp)) return Fail(error, "a bad \\u escape");
                if (cp >= 0xD800 && cp < 0xDC00 && p + 6 <= t.size() && t[p] == '\\' && t[p + 1] == 'u') {
                    size_t q = p + 2;
                    uint32_t low = 0;
                    if (Hex(t, q, 4, low) && low >= 0xDC00 && low < 0xE000) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                        p = q;
                    }
                }
                AppendUtf8(out, cp);
                break;
            default:
                if (yaml && x == 'x' && Hex(t, p, 2, cp)) AppendUtf8(out, cp);
                else if (yaml && x == 'e') out += '\x1b';
                else if (yaml && x == '0') out += '\0';
                else if (yaml && x == ' ') out += ' ';
                else return Fail(error, std::string("a bad escape \\") + x);
        }
    }
    return Fail(error, "a string that doesn't end");
}

bool IsJsonNumber(std::string_view s) {
    size_t p = 0;
    if (p < s.size() && s[p] == '-') ++p;
    if (p >= s.size() || !std::isdigit(static_cast<unsigned char>(s[p]))) return false;
    if (s[p] == '0') ++p;
    else while (p < s.size() && std::isdigit(static_cast<unsigned char>(s[p]))) ++p;
    if (p < s.size() && s[p] == '.') {
        ++p;
        if (p >= s.size() || !std::isdigit(static_cast<unsigned char>(s[p]))) return false;
        while (p < s.size() && std::isdigit(static_cast<unsigned char>(s[p]))) ++p;
    }
    if (p < s.size() && (s[p] == 'e' || s[p] == 'E')) {
        ++p;
        if (p < s.size() && (s[p] == '+' || s[p] == '-')) ++p;
        if (p >= s.size() || !std::isdigit(static_cast<unsigned char>(s[p]))) return false;
        while (p < s.size() && std::isdigit(static_cast<unsigned char>(s[p]))) ++p;
    }
    return p == s.size();
}

bool JsonValue(std::string_view t, size_t& p, Node& out, std::string* error, int depth) {
    if (depth > kMaxDepth) return Fail(error, "nested too deeply");
    SkipSpace(t, p);
    if (p >= t.size()) return Fail(error, "the text ends where a value should be");
    const char c = t[p];
    if (c == '{' || c == '[') {
        const bool object = c == '{';
        const char close = object ? '}' : ']';
        out.kind = object ? Node::Object : Node::Array;
        ++p;
        SkipSpace(t, p);
        if (p < t.size() && t[p] == close) {
            ++p;
            return true;
        }
        for (;;) {
            Node child;
            SkipSpace(t, p);
            if (object) {
                if (p >= t.size() || t[p] != '"') return Fail(error, "a key should be here");
                if (!ParseQuoted(t, p, child.key, error)) return false;
                SkipSpace(t, p);
                if (p >= t.size() || t[p] != ':') return Fail(error, "a ':' should follow the key");
                ++p;
            }
            if (!JsonValue(t, p, child, error, depth + 1)) return false;
            out.children.push_back(std::move(child));
            SkipSpace(t, p);
            if (p < t.size() && t[p] == ',') {
                ++p;
                continue;
            }
            if (p < t.size() && t[p] == close) {
                ++p;
                return true;
            }
            return Fail(error, std::string("a ',' or '") + close + "' should be here");
        }
    }
    if (c == '"') {
        out.kind = Node::String;
        return ParseQuoted(t, p, out.value, error);
    }
    for (const auto& [word, kind] : {std::pair<const char*, Node::Kind>{"true", Node::Bool}, {"false", Node::Bool},
                                     {"null", Node::Null}}) {
        const size_t n = std::char_traits<char>::length(word);
        if (t.substr(p, n) == word) {
            out.kind = kind;
            out.value = word;
            p += n;
            return true;
        }
    }
    size_t end = p;
    while (end < t.size() && (std::isdigit(static_cast<unsigned char>(t[end])) || t[end] == '-' || t[end] == '+' ||
                              t[end] == '.' || t[end] == 'e' || t[end] == 'E'))
        ++end;
    if (end > p && IsJsonNumber(t.substr(p, end - p))) {
        out.kind = Node::Number;
        out.value = std::string(t.substr(p, end - p));
        p = end;
        return true;
    }
    return Fail(error, "this isn't a JSON value");
}

// --- YAML

struct YLine {
    int indent = 0;
    std::string text;  // after the indentation, without a comment or trailing spaces
    std::string raw;   // the whole line, for block scalars
    bool blank = false;
};

std::string StripComment(const std::string& s) {
    char quote = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) {
            if (c == '\\' && quote == '"') ++i;
            else if (c == quote) quote = 0;
        } else if ((c == '"' || c == '\'') && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '[' || s[i - 1] == '{' ||
                                               s[i - 1] == ',' || s[i - 1] == ':' || s[i - 1] == '-')) {
            quote = c;
        } else if (c == '#' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t')) {
            return Trim(s.substr(0, i));
        }
    }
    return Trim(s);
}

bool IsSeqItem(const std::string& t) { return t == "-" || (t.size() >= 2 && t[0] == '-' && t[1] == ' '); }

// Where the ':' that ends a mapping key is, or npos.
size_t KeyEnd(const std::string& t) {
    if (t.empty() || t[0] == '[' || t[0] == '{' || IsSeqItem(t)) return npos;
    size_t p = 0;
    if (t[0] == '"' || t[0] == '\'') {
        const char q = t[0];
        for (p = 1; p < t.size(); ++p) {
            if (q == '"' && t[p] == '\\') {
                ++p;
                continue;
            }
            if (t[p] == q) {
                if (q == '\'' && p + 1 < t.size() && t[p + 1] == '\'') {
                    ++p;
                    continue;
                }
                break;
            }
        }
        if (p >= t.size()) return npos;
        ++p;
        while (p < t.size() && t[p] == ' ') ++p;
        return p < t.size() && t[p] == ':' && (p + 1 == t.size() || t[p + 1] == ' ') ? p : npos;
    }
    for (p = 0; p < t.size(); ++p)
        if (t[p] == ':' && (p + 1 == t.size() || t[p + 1] == ' ')) return p;
    return npos;
}

bool IsYamlNumber(const std::string& s) {
    if (s.empty()) return false;
    if (IsJsonNumber(s)) return true;
    std::string t = s;
    if (t[0] == '+') t.erase(0, 1);
    if (t == ".inf" || t == "-.inf" || t == ".nan" || t == ".Inf" || t == "-.Inf" || t == ".NaN") return true;
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'o')) {
        const bool hex = t[1] == 'x';
        return std::all_of(t.begin() + 2, t.end(), [&](char c) {
            return hex ? std::isxdigit(static_cast<unsigned char>(c)) != 0 : (c >= '0' && c <= '7');
        });
    }
    // Leading zeros, and a dot without digits after it.
    char* end = nullptr;
    (void)std::strtod(t.c_str(), &end);
    return end && *end == '\0' && std::any_of(t.begin(), t.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }) &&
           t.find_first_not_of("0123456789.-eE") == npos;
}

// Drops anchors (&a) and tags (!t) in front of a value.
std::string StripProperties(std::string s) {
    while (!s.empty() && (s[0] == '&' || s[0] == '!')) {
        const size_t space = s.find(' ');
        s = space == npos ? std::string() : Trim(s.substr(space));
    }
    return s;
}

class Yaml {
public:
    Yaml(std::vector<YLine> lines, std::string* error) : lines_(std::move(lines)), error_(error) {}

    bool Document(Node& out) {
        SkipBlank();
        if (i_ >= lines_.size()) {
            out.kind = Node::Null;
            return true;
        }
        if (!Block(0, out)) return false;
        SkipBlank();
        if (i_ < lines_.size()) return Fail(error_, "a line out of place: " + lines_[i_].text);
        return true;
    }

private:
    void SkipBlank() {
        while (i_ < lines_.size() && lines_[i_].blank) ++i_;
    }

    bool Block(int minIndent, Node& out) {
        if (++depth_ > kMaxDepth) return Fail(error_, "nested too deeply");
        SkipBlank();
        bool ok = true;
        if (i_ >= lines_.size() || lines_[i_].indent < minIndent) {
            out.kind = Node::Null;
        } else {
            const int indent = lines_[i_].indent;
            const std::string& t = lines_[i_].text;
            if (IsSeqItem(t)) ok = Sequence(indent, out);
            else if (KeyEnd(t) != npos) ok = Mapping(indent, out);
            else {
                const std::string first = t;
                ++i_;
                ok = Value(first, indent - 1, out, false);
            }
        }
        --depth_;
        return ok;
    }

    bool Mapping(int indent, Node& out) {
        out.kind = Node::Object;
        for (;;) {
            SkipBlank();
            if (i_ >= lines_.size() || lines_[i_].indent < indent) return true;
            if (lines_[i_].indent > indent) return Fail(error_, "indented more than the mapping: " + lines_[i_].text);
            const std::string t = lines_[i_].text;
            const size_t k = KeyEnd(t);
            if (k == npos) {
                if (IsSeqItem(t)) return true;  // the parent's sequence, after a key with no value of its own
                return Fail(error_, "not a key: value line: " + t);
            }
            Node child;
            const std::string key = Scalar(StripProperties(Trim(t.substr(0, k)))).value;
            const std::string rest = Trim(t.substr(k + 1));
            ++i_;
            if (!Value(rest, indent, child, true)) return false;
            child.key = key;
            out.children.push_back(std::move(child));
        }
    }

    bool Sequence(int indent, Node& out) {
        out.kind = Node::Array;
        for (;;) {
            SkipBlank();
            if (i_ >= lines_.size() || lines_[i_].indent != indent || !IsSeqItem(lines_[i_].text)) return true;
            const std::string t = lines_[i_].text;
            size_t start = 1;
            while (start < t.size() && t[start] == ' ') ++start;
            const std::string rest = start < t.size() ? t.substr(start) : std::string();
            ++i_;
            Node item;
            const std::string bare = StripProperties(rest);
            if (!bare.empty() && (IsSeqItem(bare) || KeyEnd(bare) != npos)) {
                // "- key: value" or "- - x": the rest is a line of its own, where it stands.
                YLine inner;
                inner.indent = indent + static_cast<int>(start) + static_cast<int>(rest.size() - bare.size());
                inner.text = bare;
                inner.raw = std::string(static_cast<size_t>(inner.indent), ' ') + bare;
                lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(i_), inner);
                if (!Block(inner.indent, item)) return false;
            } else if (!Value(rest, indent, item, false)) {
                return false;
            }
            out.children.push_back(std::move(item));
        }
    }

    // What follows a key's ':' or a sequence's '-', at `indent`: a nested block, a block scalar, a flow collection or
    // a scalar (which plain may go on over more indented lines).
    bool Value(std::string rest, int indent, Node& out, bool sequenceMayAlign) {
        rest = StripProperties(rest);
        if (rest.empty()) {
            SkipBlank();
            if (i_ < lines_.size() && lines_[i_].indent > indent) return Block(indent + 1, out);
            if (sequenceMayAlign && i_ < lines_.size() && lines_[i_].indent == indent && IsSeqItem(lines_[i_].text))
                return Sequence(indent, out);
            out.kind = Node::Null;
            return true;
        }
        if (rest[0] == '|' || rest[0] == '>') return BlockScalar(rest, indent, out);
        if (rest[0] == '[' || rest[0] == '{') {
            std::string flow = rest;
            while (!Balanced(flow) && i_ < lines_.size() && (lines_[i_].blank || lines_[i_].indent > indent)) {
                if (!lines_[i_].blank) flow += " " + lines_[i_].text;
                ++i_;
            }
            size_t p = 0;
            if (!Flow(flow, p, out, 0)) return false;
            SkipSpace(flow, p);
            return p == flow.size() || Fail(error_, "text after a flow collection: " + flow.substr(p));
        }
        std::string s = rest;
        if (s[0] == '"' || s[0] == '\'') {
            while (!QuoteClosed(s) && i_ < lines_.size()) s += " " + Trim(lines_[i_++].raw);
        } else {
            while (i_ < lines_.size() && !lines_[i_].blank && lines_[i_].indent > indent && KeyEnd(lines_[i_].text) == npos &&
                   !IsSeqItem(lines_[i_].text))
                s += " " + lines_[i_++].text;
        }
        out = Scalar(s);
        return true;
    }

    bool BlockScalar(const std::string& header, int indent, Node& out) {
        const bool folded = header[0] == '>';
        char chomp = 0;
        int explicitIndent = 0;
        for (size_t k = 1; k < header.size(); ++k) {
            if (header[k] == '-' || header[k] == '+') chomp = header[k];
            else if (std::isdigit(static_cast<unsigned char>(header[k]))) explicitIndent = header[k] - '0';
        }
        std::vector<std::string> body;
        int content = explicitIndent ? indent + explicitIndent : -1;
        while (i_ < lines_.size()) {
            const std::string& raw = lines_[i_].raw;
            if (IsBlank(raw)) {
                body.emplace_back();
                ++i_;
                continue;
            }
            int lead = 0;
            while (lead < static_cast<int>(raw.size()) && raw[static_cast<size_t>(lead)] == ' ') ++lead;
            if (lead <= indent) break;
            if (content < 0) content = lead;
            if (lead < content) break;
            body.push_back(raw.substr(static_cast<size_t>(content)));
            ++i_;
        }
        size_t trailing = 0;
        while (trailing < body.size() && body[body.size() - 1 - trailing].empty()) ++trailing;
        body.resize(body.size() - trailing);
        std::string text;
        for (size_t k = 0; k < body.size(); ++k) {
            if (k > 0) {
                const bool join = folded && !body[k].empty() && !body[k - 1].empty() && body[k][0] != ' ';
                text += join ? " " : "\n";
            }
            text += body[k];
        }
        if (chomp != '-' && !body.empty()) text += '\n';
        if (chomp == '+') text += std::string(trailing, '\n');
        out.kind = Node::String;
        out.value = text;
        return true;
    }

    static bool QuoteClosed(const std::string& s) {
        const char q = s[0];
        for (size_t k = 1; k < s.size(); ++k) {
            if (q == '"' && s[k] == '\\') {
                ++k;
                continue;
            }
            if (s[k] == q) {
                if (q == '\'' && k + 1 < s.size() && s[k + 1] == '\'') {
                    ++k;
                    continue;
                }
                return true;
            }
        }
        return false;
    }

    static bool Balanced(const std::string& s) {
        int depth = 0;
        char quote = 0;
        for (size_t k = 0; k < s.size(); ++k) {
            const char c = s[k];
            if (quote) {
                if (c == '\\' && quote == '"') ++k;
                else if (c == quote) quote = 0;
            } else if (c == '"' || c == '\'') quote = c;
            else if (c == '[' || c == '{') ++depth;
            else if (c == ']' || c == '}') --depth;
        }
        return depth <= 0;
    }

    // [a, b] and {k: v}: like JSON, but with plain scalars and keys.
    bool Flow(const std::string& s, size_t& p, Node& out, int depth) {
        if (depth > kMaxDepth) return Fail(error_, "nested too deeply");
        SkipSpace(s, p);
        if (p >= s.size()) return Fail(error_, "a flow collection that doesn't end");
        const char c = s[p];
        if (c == '[' || c == '{') {
            const bool object = c == '{';
            const char close = object ? '}' : ']';
            out.kind = object ? Node::Object : Node::Array;
            ++p;
            for (;;) {
                SkipSpace(s, p);
                if (p < s.size() && s[p] == close) {
                    ++p;
                    return true;
                }
                Node child;
                if (object) {
                    Node key;
                    if (!FlowScalar(s, p, key, true)) return false;
                    SkipSpace(s, p);
                    if (p < s.size() && s[p] == ':') {
                        ++p;
                        if (!Flow(s, p, child, depth + 1)) return false;
                    } else {
                        child.kind = Node::Null;
                    }
                    child.key = key.value;
                } else if (!Flow(s, p, child, depth + 1)) {
                    return false;
                }
                out.children.push_back(std::move(child));
                SkipSpace(s, p);
                if (p < s.size() && s[p] == ',') {
                    ++p;
                    continue;
                }
                if (p < s.size() && s[p] == close) {
                    ++p;
                    return true;
                }
                return Fail(error_, std::string("a ',' or '") + close + "' should be here");
            }
        }
        return FlowScalar(s, p, out, false);
    }

    bool FlowScalar(const std::string& s, size_t& p, Node& out, bool key) {
        SkipSpace(s, p);
        if (p < s.size() && (s[p] == '"' || s[p] == '\'')) {
            const size_t start = p;
            if (s[p] == '"') {
                out.kind = Node::String;
                out.value.clear();
                return ParseQuoted(s, p, out.value, error_, true);
            }
            ++p;
            while (p < s.size()) {
                if (s[p] == '\'') {
                    if (p + 1 < s.size() && s[p + 1] == '\'') {
                        p += 2;
                        continue;
                    }
                    ++p;
                    out = Scalar(s.substr(start, p - start));
                    return true;
                }
                ++p;
            }
            return Fail(error_, "a string that doesn't end");
        }
        const size_t start = p;
        while (p < s.size() && s[p] != ',' && s[p] != ']' && s[p] != '}' &&
               !(key && s[p] == ':' && (p + 1 == s.size() || s[p + 1] == ' ')))
            ++p;
        out = Scalar(StripProperties(Trim(s.substr(start, p - start))));
        return true;
    }

public:
    static Node Scalar(const std::string& s) {
        Node n;
        n.kind = Node::String;
        if (s.size() >= 2 && s[0] == '"' && s.back() == '"') {
            size_t p = 0;
            std::string value;
            if (ParseQuoted(s, p, value, nullptr, true) && p == s.size()) {
                n.value = value;
                return n;
            }
        }
        if (s.size() >= 2 && s[0] == '\'' && s.back() == '\'') {
            for (size_t k = 1; k + 1 < s.size(); ++k) {
                n.value += s[k];
                if (s[k] == '\'' && s[k + 1] == '\'') ++k;
            }
            return n;
        }
        if (s.empty() || s == "~" || s == "null" || s == "Null" || s == "NULL") {
            n.kind = Node::Null;
            n.value = "null";
        } else if (s == "true" || s == "True" || s == "TRUE" || s == "false" || s == "False" || s == "FALSE") {
            n.kind = Node::Bool;
            n.value = (s[0] == 't' || s[0] == 'T') ? "true" : "false";
        } else if (IsYamlNumber(s)) {
            n.kind = Node::Number;
            n.value = s;
        } else {
            n.value = s;
        }
        return n;
    }

private:
    std::vector<YLine> lines_;
    size_t i_ = 0;
    int depth_ = 0;
    std::string* error_;
};

// --- Tables

std::vector<std::vector<std::string>> Records(std::string_view text, char delimiter) {
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> row;
    std::string field;
    bool quoted = false, any = false;
    auto endField = [&] {
        row.push_back(delimiter == '\t' ? field : Trim(field));
        field.clear();
    };
    for (size_t p = 0; p < text.size(); ++p) {
        const char c = text[p];
        if (quoted) {
            if (c == '"') {
                if (p + 1 < text.size() && text[p + 1] == '"') {
                    field += '"';
                    ++p;
                } else {
                    quoted = false;
                }
            } else {
                field += c;
            }
            continue;
        }
        if (c == '"' && field.find_first_not_of(" \t\r\n") == npos) {  // not Trim: that copies a long field at each quote
            field.clear();
            quoted = true;
            any = true;
        } else if (c == delimiter) {
            endField();
            any = true;
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && p + 1 < text.size() && text[p + 1] == '\n') ++p;
            if (any || !field.empty()) {
                endField();
                rows.push_back(std::move(row));
            }
            row.clear();
            field.clear();
            any = false;
        } else {
            field += c;
            if (c != ' ') any = true;
        }
    }
    if (any || !field.empty()) {
        endField();
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string Lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

void JsonString(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    static const char hex[] = "0123456789abcdef";
                    out += "\\u00";
                    out += hex[c >> 4];
                    out += hex[c & 15];
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
}

void WriteJson(std::string& out, const Node& n, int indent, int level) {
    auto newline = [&](int l) {
        if (indent <= 0) return;
        out += '\n';
        out += std::string(static_cast<size_t>(indent * l), ' ');
    };
    switch (n.kind) {
        case Node::Object:
        case Node::Array: {
            const bool object = n.kind == Node::Object;
            out += object ? '{' : '[';
            if (n.children.empty()) {
                out += object ? '}' : ']';
                return;
            }
            for (size_t k = 0; k < n.children.size(); ++k) {
                if (k) out += ',';
                newline(level + 1);
                if (object) {
                    JsonString(out, n.children[k].key);
                    out += indent > 0 ? ": " : ":";
                }
                WriteJson(out, n.children[k], indent, level + 1);
            }
            newline(level);
            out += object ? '}' : ']';
            return;
        }
        case Node::String: JsonString(out, n.value); return;
        case Node::Null: out += "null"; return;
        default: out += n.value; return;
    }
}

}  // namespace

// --- Public

bool ParseJsonValue(std::string_view text, size_t& pos, Node& out, std::string* error) {
    out = Node();
    return JsonValue(text, pos, out, error, 0);
}

bool ParseJson(std::string_view text, Node& out, std::string* error) {
    size_t p = 0;
    if (!ParseJsonValue(text, p, out, error)) return false;
    SkipSpace(text, p);
    return p == text.size() || Fail(error, "text after the JSON");
}

bool ParseYaml(std::string_view text, Node& out, std::string* error) {
    // Documents, split at "---" and "...".
    std::vector<std::vector<YLine>> docs(1);
    for (std::string_view raw : SplitLines(text)) {
        std::string line(raw);
        for (char& c : line)
            if (c == '\t') c = ' ';
        if (line.rfind("---", 0) == 0 && (line.size() == 3 || line[3] == ' ')) {
            if (!docs.back().empty()) docs.emplace_back();
            line = line.size() > 4 ? line.substr(4) : std::string();
            if (Trim(line).empty()) continue;
        }
        if (line == "...") {
            docs.emplace_back();
            continue;
        }
        if (line.rfind('%', 0) == 0 && docs.back().empty()) continue;  // %YAML directives
        YLine y;
        y.raw = line;
        while (y.indent < static_cast<int>(line.size()) && line[static_cast<size_t>(y.indent)] == ' ') ++y.indent;
        y.text = StripComment(line.substr(static_cast<size_t>(y.indent)));
        y.blank = y.text.empty();
        docs.back().push_back(std::move(y));
    }
    std::vector<Node> parsed;
    for (auto& d : docs) {
        if (std::all_of(d.begin(), d.end(), [](const YLine& l) { return l.blank; })) continue;
        Node n;
        Yaml y(std::move(d), error);
        if (!y.Document(n)) return false;
        parsed.push_back(std::move(n));
    }
    if (parsed.empty()) return Fail(error, "there is nothing in it");
    if (parsed.size() == 1) {
        out = std::move(parsed.front());
    } else {
        out = Node();
        out.kind = Node::Array;
        out.children = std::move(parsed);
    }
    return true;
}

bool ParseDelimited(std::string_view text, char delimiter, Table& out) {
    auto rows = Records(text, delimiter);
    // A Markdown table: "| a | b |" with a "|---|---|" line.
    if (delimiter == '|' && !rows.empty() &&
        std::all_of(rows.begin(), rows.end(), [](const auto& r) { return r.size() >= 2 && r.front().empty() && r.back().empty(); })) {
        for (auto& r : rows) {
            r.erase(r.begin());
            r.pop_back();
        }
        rows.erase(std::remove_if(rows.begin(), rows.end(),
                                  [](const auto& r) {
                                      return std::all_of(r.begin(), r.end(), [](const std::string& f) {
                                          return !f.empty() && f.find_first_not_of("-: ") == npos;
                                      });
                                  }),
                   rows.end());
    }
    if (rows.size() < 2 || rows.front().size() < 2) return false;
    const size_t columns = rows.front().size();
    for (const auto& r : rows)
        if (r.size() != columns) return false;
    out.header = rows.front();
    out.rows.assign(rows.begin() + 1, rows.end());
    return true;
}

bool ParseColumns(std::string_view text, Table& out) {
    std::vector<std::string_view> lines;
    for (std::string_view l : SplitLines(text))
        if (!IsBlank(l)) lines.push_back(l);
    if (lines.size() < 2) return false;
    // PowerShell underlines its header with dashes, one group a column, a space apart.
    const std::string_view second = lines[1];
    const bool dashes = second.find_first_not_of("- ") == npos && second.find('-') != npos;
    size_t width = 0;
    for (std::string_view l : lines) width = std::max(width, l.size());
    // A column break is where every line has a space: two or more wide, or under a gap between dashes. Values may
    // stick out past their header either way (PowerShell puts numbers to the right).
    std::vector<bool> blank(width, true);
    for (std::string_view l : lines)
        for (size_t k = 0; k < l.size(); ++k)
            if (l[k] != ' ') blank[k] = false;
    std::vector<bool> gap(width, false);
    for (size_t k = 0; k < width;) {
        if (!blank[k]) {
            ++k;
            continue;
        }
        size_t e = k;
        while (e < width && blank[e]) ++e;
        if (e - k >= 2 || dashes)
            for (size_t g = k; g < e; ++g) gap[g] = true;
        k = e;
    }
    std::vector<std::pair<size_t, size_t>> columns;
    for (size_t k = 0; k < width;) {
        if (gap[k]) {
            ++k;
            continue;
        }
        size_t e = k;
        while (e < width && !gap[e]) ++e;
        columns.push_back({k, e});
        k = e;
    }
    if (columns.size() < 2) return false;
    auto cut = [&](std::string_view line) {
        std::vector<std::string> fields;
        for (const auto& [a, b] : columns)
            fields.push_back(a < line.size() ? Trim(line.substr(a, std::min(b, line.size()) - a)) : std::string());
        return fields;
    };
    out = Table();
    out.header = cut(lines[0]);
    // Each column needs a name: otherwise this is just text with spaces in it.
    if (std::any_of(out.header.begin(), out.header.end(), [](const std::string& h) { return h.empty(); })) return false;
    for (size_t k = dashes ? 2 : 1; k < lines.size(); ++k) out.rows.push_back(cut(lines[k]));
    return !out.rows.empty();
}

bool ParseMarkdown(std::string_view text, Node& out, MarkdownSigns* signs) {
    MarkdownSigns found;
    out = Node();
    out.kind = Node::Object;
    const auto lines = SplitLines(text);
    // Where blocks go: the innermost section open, by heading level.
    std::vector<std::pair<int, Node*>> sections{{0, &out}};
    auto add = [&](Node n) {
        ++found.blocks;
        sections.back().second->children.push_back(std::move(n));
        return &sections.back().second->children.back();
    };
    auto scalar = [](const std::string& key, const std::string& value) {
        Node n;
        n.kind = Node::String;
        n.key = key;
        n.value = value;
        return n;
    };
    auto indentOf = [](std::string_view l) {
        size_t i = 0;
        while (i < l.size() && (l[i] == ' ' || l[i] == '\t')) ++i;
        return i;
    };
    // "- x", "* x", "+ x", "1. x", "1) x": where the text starts, or npos.
    auto listItem = [&](std::string_view l) -> size_t {
        size_t i = indentOf(l);
        if (i < l.size() && (l[i] == '-' || l[i] == '*' || l[i] == '+')) {
            if (i + 1 < l.size() && l[i + 1] == ' ') return i + 2;
            return npos;
        }
        size_t d = i;
        while (d < l.size() && std::isdigit(static_cast<unsigned char>(l[d]))) ++d;
        if (d > i && d < l.size() && (l[d] == '.' || l[d] == ')') && d + 1 < l.size() && l[d + 1] == ' ') return d + 2;
        return npos;
    };
    auto isRule = [](std::string_view l) {
        const std::string t = Trim(l);
        if (t.size() < 3) return false;
        const char c = t[0];
        if (c != '-' && c != '*' && c != '_') return false;
        return std::all_of(t.begin(), t.end(), [&](char x) { return x == c || x == ' '; });
    };
    auto tableSeparator = [](std::string_view l) {
        const std::string t = Trim(l);
        return t.find('-') != npos && t.find('|') != npos && t.find_first_not_of("|-: ") == npos;
    };
    auto cells = [](std::string_view l) {
        std::string t = Trim(l);
        if (!t.empty() && t.front() == '|') t.erase(0, 1);
        if (!t.empty() && t.back() == '|') t.pop_back();
        std::vector<std::string> out;
        std::string cell;
        for (size_t i = 0; i < t.size(); ++i) {
            if (t[i] == '\\' && i + 1 < t.size() && t[i + 1] == '|') {
                cell += '|';
                ++i;
            } else if (t[i] == '|') {
                out.push_back(Trim(cell));
                cell.clear();
            } else {
                cell += t[i];
            }
        }
        out.push_back(Trim(cell));
        return out;
    };
    std::string paragraph;
    auto endParagraph = [&] {
        if (!paragraph.empty()) add(scalar("paragraph", paragraph));
        paragraph.clear();
    };
    for (size_t k = 0; k < lines.size(); ++k) {
        const std::string_view line = lines[k];
        const std::string t = Trim(line);
        if (t.empty()) {
            endParagraph();
            continue;
        }
        // A fenced code block.
        if (t.rfind("```", 0) == 0 || t.rfind("~~~", 0) == 0) {
            endParagraph();
            ++found.fences;
            const std::string fence = t.substr(0, 3), language = Trim(t.substr(3));
            std::string code;
            ++k;
            for (; k < lines.size() && Trim(lines[k]).rfind(fence, 0) != 0; ++k) {
                if (!code.empty()) code += '\n';
                code += std::string(lines[k]);
            }
            add(scalar(language.empty() ? "code" : "code (" + language + ")", code));
            continue;
        }
        // A heading: "# Title", or a line underlined with === or ---.
        int level = 0;
        std::string title;
        if (t[0] == '#') {
            while (level < static_cast<int>(t.size()) && t[static_cast<size_t>(level)] == '#') ++level;
            if (level <= 6 && (static_cast<size_t>(level) == t.size() || t[static_cast<size_t>(level)] == ' ')) {
                title = Trim(t.substr(static_cast<size_t>(level)));
                while (!title.empty() && title.back() == '#') title.pop_back();
                title = Trim(title);
            } else {
                level = 0;
            }
        } else if (paragraph.empty() && k + 1 < lines.size() && listItem(line) == npos) {
            const std::string under = Trim(lines[k + 1]);
            if (under.size() >= 2 && (under.find_first_not_of('=') == npos || under.find_first_not_of('-') == npos)) {
                level = under[0] == '=' ? 1 : 2;
                title = t;
                ++k;
            }
        }
        if (level > 0) {
            endParagraph();
            ++found.headings;
            while (sections.size() > 1 && sections.back().first >= level) sections.pop_back();
            Node section;
            section.kind = Node::Object;
            section.key = title.empty() ? "(untitled)" : title;
            Node* placed = add(std::move(section));
            sections.push_back({level, placed});
            continue;
        }
        // A table: a row of cells, then a line of dashes.
        if (t.find('|') != npos && k + 1 < lines.size() && tableSeparator(lines[k + 1])) {
            endParagraph();
            ++found.tables;
            const std::vector<std::string> header = cells(line);
            Node table;
            table.kind = Node::Array;
            table.key = "table";
            for (k += 2; k < lines.size() && Trim(lines[k]).find('|') != npos; ++k) {
                const std::vector<std::string> row = cells(lines[k]);
                Node r;
                r.kind = Node::Object;
                for (size_t c = 0; c < header.size(); ++c) r.children.push_back(scalar(header[c], c < row.size() ? row[c] : ""));
                table.children.push_back(std::move(r));
            }
            --k;
            add(std::move(table));
            continue;
        }
        if (isRule(line)) {
            endParagraph();
            continue;
        }
        // A quote: "> text", line after line.
        if (t[0] == '>') {
            endParagraph();
            std::string quote;
            for (; k < lines.size() && !Trim(lines[k]).empty() && Trim(lines[k])[0] == '>'; ++k) {
                if (!quote.empty()) quote += ' ';
                quote += Trim(Trim(lines[k]).substr(1));
            }
            --k;
            add(scalar("quote", quote));
            continue;
        }
        // A list: items, nested by how far in they start.
        if (listItem(line) != npos) {
            endParagraph();
            Node list;
            list.kind = Node::Array;
            list.key = "list";
            std::vector<std::pair<size_t, Node*>> levels{{indentOf(line), &list}};
            for (; k < lines.size(); ++k) {
                const std::string_view l = lines[k];
                if (Trim(l).empty()) {
                    // A blank line between items keeps the list going.
                    if (k + 1 < lines.size() && listItem(lines[k + 1]) != npos) continue;
                    break;
                }
                const size_t at = listItem(l);
                const size_t indent = indentOf(l);
                if (at == npos) {
                    // More of the item before, if indented; otherwise the list has ended.
                    if (indent == 0 || levels.back().second->children.empty()) break;
                    levels.back().second->children.back().value += " " + Trim(l);
                    continue;
                }
                while (levels.size() > 1 && indent < levels.back().first) levels.pop_back();
                // Deeper than anyone writes, the rest stays at the same level: the tree is walked by recursion.
                if (levels.size() < 64 && indent > levels.back().first && !levels.back().second->children.empty()) {
                    Node* parent = &levels.back().second->children.back();
                    // An item with items under it becomes a list headed by its own text.
                    if (parent->kind != Node::Array) {
                        Node nested;
                        nested.kind = Node::Array;
                        nested.children.push_back(scalar("", parent->value));
                        *parent = std::move(nested);
                    }
                    levels.push_back({indent, parent});
                }
                levels.back().second->children.push_back(scalar("", Trim(l.substr(at))));
            }
            --k;
            add(std::move(list));
            continue;
        }
        if (!paragraph.empty()) paragraph += ' ';
        paragraph += t;
    }
    endParagraph();
    if (signs) *signs = found;
    return found.blocks > 0;
}

bool TableFromArray(const Node& array, Table& out) {
    if (array.kind != Node::Array || array.children.empty()) return false;
    out = Table();
    for (const Node& item : array.children) {
        if (item.kind != Node::Object) return false;
        for (const Node& field : item.children)
            if (std::find(out.header.begin(), out.header.end(), field.key) == out.header.end()) {
                if (out.header.size() >= 200) break;
                out.header.push_back(field.key);
            }
    }
    if (out.header.empty()) return false;
    for (const Node& item : array.children) {
        std::vector<std::string> row(out.header.size());
        for (const Node& field : item.children) {
            const auto it = std::find(out.header.begin(), out.header.end(), field.key);
            if (it != out.header.end()) row[static_cast<size_t>(it - out.header.begin())] = ValueText(field);
        }
        out.rows.push_back(std::move(row));
    }
    return true;
}

// --- Variable dumps: Python's repr, Node's util.inspect (console.log) and PHP's print_r, var_dump and var_export.
namespace {

bool IsWordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }
bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool IsOpener(char c) { return c == '{' || c == '[' || c == '('; }
char CloserOf(char c) { return c == '{' ? '}' : c == '[' ? ']' : ')'; }

// print_r's "Array (" or "Foo Object (": it writes strings without quotes, so a quote in it is only text.
bool PrintR(std::string_view t) {
    size_t i = 0;
    while (i < t.size() && (IsWordChar(t[i]) || t[i] == '\\')) ++i;
    if (i == 0) return false;
    size_t j = i;
    if (t.substr(0, i) != "Array") {
        if (t.substr(j, 7) != " Object") return false;
        j += 7;
    }
    while (j < t.size() && IsSpace(t[j])) ++j;
    return j < t.size() && t[j] == '(' && t.find("=>") != npos;
}

// Just after the closing quote of the string starting at t[i], or npos.
// shortcut: var_dump doesn't escape quotes inside its strings, so one holding a quote isn't read; count its length if that matters.
size_t StringEnd(std::string_view t, size_t i) {
    for (size_t k = i + 1; k < t.size(); ++k) {
        if (t[k] == '\\') ++k;
        else if (t[k] == t[i]) return k + 1;
    }
    return npos;
}

struct DumpGroup;
struct DumpPart {
    std::string text;
    std::vector<DumpGroup> group;  // one group, or none for text
    size_t at = 0;                 // where it starts in the text
};
struct DumpItem {
    std::vector<DumpPart> parts;
    bool comma = false;  // a comma after it
};
struct DumpGroup {
    char open = 0, close = 0;
    bool padded = false;  // a space inside the brackets, as Node writes { a: 1 }
    std::vector<DumpItem> items;
};

bool Empty(const DumpItem& item) { return item.parts.empty(); }

// Reads a dump into groups of items: items are split at commas, and before PHP's "[key] =>".
struct DumpReader {
    std::string_view t;
    bool strings = true;
    size_t i = 0;
    bool ok = true;

    // Text, with each run of whitespace made one space (`raw` keeps a string or key as it is).
    static void Add(DumpItem& item, std::string_view s, bool raw, size_t at) {
        if (item.parts.empty() || !item.parts.back().group.empty()) {
            if (!raw && IsSpace(s[0]) && item.parts.empty()) return;
            item.parts.emplace_back();
            item.parts.back().at = at;
        }
        std::string& text = item.parts.back().text;
        if (raw) {
            text.append(s);
        } else if (!IsSpace(s[0])) {
            text += s[0];
        } else if (text.empty() || text.back() != ' ') {
            text += ' ';
        }
    }

    // Just after the "]" of a PHP key, "[name] =>" or ["name"]=>, starting at t[at]; npos if it isn't one.
    size_t KeyEnd(size_t at) const {
        size_t k = at + 1;
        while (k < t.size() && t[k] != ']' && t[k] != '\n' && !IsOpener(t[k])) {
            if (strings && (t[k] == '"' || t[k] == '\'')) {
                k = StringEnd(t, k);
                if (k == npos) return npos;
            } else {
                ++k;
            }
        }
        if (k >= t.size() || t[k] != ']') return npos;
        size_t m = k + 1;
        while (m < t.size() && IsSpace(t[m])) ++m;
        return t.substr(m, 2) == "=>" ? k + 1 : npos;
    }

    std::vector<DumpItem> Items(char close, int depth) {
        if (depth > kMaxDepth) {
            ok = false;
            return {};
        }
        std::vector<DumpItem> items(1);
        bool closed = false;
        while (ok && i < t.size()) {
            const char c = t[i];
            if (close && c == close) {
                ++i;
                closed = true;
                break;
            }
            if (c == ')' || c == ']' || c == '}') {
                ok = false;  // a closing bracket that doesn't match
                break;
            }
            if (strings && (c == '\'' || c == '"')) {
                const size_t end = StringEnd(t, i);
                if (end == npos) {
                    ok = false;
                    break;
                }
                Add(items.back(), t.substr(i, end - i), true, i);
                i = end;
            } else if (c == ',' && close) {
                items.back().comma = true;
                items.emplace_back();
                ++i;
            } else if (const size_t key = c == '[' ? KeyEnd(i) : npos; key != npos) {
                if (!Empty(items.back())) items.emplace_back();
                Add(items.back(), t.substr(i, key - i), true, i);
                i = key;
            } else if (IsOpener(c)) {
                DumpGroup g;
                const size_t at = i;
                g.open = c;
                g.close = CloserOf(c);
                ++i;
                g.padded = i < t.size() && IsSpace(t[i]);
                g.items = Items(g.close, depth + 1);
                items.back().parts.emplace_back().at = at;
                items.back().parts.back().group.push_back(std::move(g));  // moved: {g} would copy all that is in it
            } else {
                Add(items.back(), t.substr(i, 1), false, i);
                ++i;
            }
        }
        if (close && !closed) ok = false;
        while (!items.empty() && Empty(items.back())) items.pop_back();  // after a trailing comma
        return items;
    }
};

std::string TrimEnd(std::string s) {
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

constexpr size_t kDumpWidth = 72;  // a group that fits stays on one line, as Python's pprint keeps them

// On one line. One that is already too wide is left off there: each group in a deep dump asks for all that is in it.
bool TooWide(const std::string& s) { return s.size() > kDumpWidth + 1; }  // + 1 for a space that TrimEnd takes off

std::string Flat(const DumpGroup& g);
std::string FlatItem(const DumpItem& item) {
    std::string s;
    for (const DumpPart& p : item.parts) {
        s += p.group.empty() ? p.text : Flat(p.group[0]);
        if (TooWide(s)) return s;
    }
    return TrimEnd(std::move(s));
}

std::string Flat(const DumpGroup& g) {
    if (g.items.empty()) return std::string{g.open, g.close};
    std::string s(1, g.open);
    if (g.padded) s += ' ';
    for (size_t k = 0; k < g.items.size(); ++k) {
        s += FlatItem(g.items[k]);
        if (TooWide(s)) return s;
        if (g.items[k].comma) s += k + 1 < g.items.size() ? ", " : ",";
        else if (k + 1 < g.items.size()) s += ' ';
    }
    if (g.padded) s += ' ';
    return s + g.close;
}

// Written at the end of `out`. `column`: where the group starts on its line, after the key or name before it.
void RenderGroup(std::string& out, const DumpGroup& g, size_t indent, size_t column);
void RenderItem(std::string& out, const DumpItem& item, size_t indent) {
    const size_t start = out.size();
    size_t line = start - indent;  // where the line being written starts
    for (const DumpPart& p : item.parts) {
        const size_t before = out.size();
        if (p.group.empty()) out += p.text;
        else RenderGroup(out, p.group[0], indent, before - line);
        const size_t lineBreak = std::string_view(out).substr(before).rfind('\n');
        if (lineBreak != npos) line = before + lineBreak + 1;
    }
    while (out.size() > start && out.back() == ' ') out.pop_back();
}

void RenderGroup(std::string& out, const DumpGroup& g, size_t indent, size_t column) {
    const std::string flat = Flat(g);
    if (column + flat.size() + 1 <= kDumpWidth) {  // + 1 for a comma after it
        out += flat;
        return;
    }
    out += g.open;
    out += '\n';
    for (const DumpItem& item : g.items) {
        out.append(indent + 2, ' ');
        RenderItem(out, item, indent + 2);
        if (item.comma) out += ',';
        out += '\n';
    }
    out.append(indent, ' ');
    out += g.close;
}

bool StartsWith(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

}  // namespace

bool ReadDump(std::string_view text, std::string& language) {
    const std::string t = Trim(text);
    if (t.empty()) return false;
    const bool printR = PrintR(t);
    DumpReader reader{t, !printR};
    const std::vector<DumpItem> root = reader.Items(0, 0);
    // One value: a little text (a class name, a count) and then brackets, ending the text.
    if (!reader.ok || root.size() != 1 || root[0].parts.back().group.empty()) return false;
    size_t lead = 0;
    for (const DumpPart& p : root[0].parts) lead += p.text.size();
    // and the brackets start on its first line (print_r's "Array" has its own), so a command before isn't read too
    if (lead > 40 || (!printR && t.find('\n') < root[0].parts.back().at)) return false;
    const DumpGroup& main = root[0].parts.back().group[0];  // the main brackets, after Map(2) or array(3)
    if (printR || StartsWith(t, "array(") || StartsWith(t, "array (") || StartsWith(t, "object(") ||
        StartsWith(t, "(object) array(") || t.find("::__set_state(") != npos) {
        language = "php";
        return true;
    }
    // What Python and Node write that JSON doesn't. Strong signs settle it; else single quotes are Python's.
    bool python = false, js = main.padded, quotes = false;
    char before = 0;  // the last character outside strings, for Node's unquoted keys
    for (size_t k = 0; k < t.size();) {
        const char c = t[k];
        if (c == '\'' || c == '"') {
            quotes = quotes || c == '\'';
            k = StringEnd(t, k);
            before = c;
            continue;
        }
        if (IsWordChar(c)) {
            size_t e = k;
            while (e < t.size() && IsWordChar(t[e])) ++e;
            const std::string_view word(t.data() + k, e - k);
            if (word == "None" || word == "True" || word == "False") python = true;
            if (word == "undefined" || word == "null" || word == "true" || word == "false") js = true;
            if (e < t.size() && t[e] == ':' && (before == '{' || before == ',') && !std::isdigit(static_cast<unsigned char>(c))) js = true;
            k = e;
            before = 'a';
            continue;
        }
        const std::string_view rest = std::string_view(t).substr(k);
        if (StartsWith(rest, "[Object]") || StartsWith(rest, "[Array]") || StartsWith(rest, "[Function") ||
            StartsWith(rest, "[Circular") || StartsWith(rest, "[class") || StartsWith(rest, "[Getter"))
            js = true;
        if (!IsSpace(c)) before = c;
        ++k;
    }
    if (!python && !js) python = quotes;
    if (python && js) python = !main.padded;  // Node pads its brackets: { a: 1 }, Python doesn't
    if (!python && !js) return false;
    language = python ? "python" : "js";
    return true;
}

std::string PrettyDump(std::string_view text, const std::string& language) {
    const std::string t = Trim(text);
    DumpReader reader{t, !(language == "php" && PrintR(t))};
    const std::vector<DumpItem> root = reader.Items(0, 0);
    if (!reader.ok) return t;
    std::string out;
    for (const DumpItem& item : root) {
        if (!out.empty()) out += '\n';
        RenderItem(out, item, 0);
    }
    return out;
}

namespace {
// Text that is one fenced code block and nothing else: "```yaml", the code, and "```" (left off when the selection
// stops short of it). Gives the code inside and the fence's language, in lower case.
bool UnwrapFence(std::string_view text, std::string& code, std::string& language) {
    const auto lines = SplitLines(text);
    if (lines.size() < 2) return false;
    const std::string first = Trim(lines[0]);
    if (first.size() < 3 || (first[0] != '`' && first[0] != '~')) return false;
    size_t run = 0;
    while (run < first.size() && first[run] == first[0]) ++run;
    if (run < 3) return false;
    const std::string fence = first.substr(0, run);
    language = Trim(first.substr(run));
    if (language.find('`') != npos) return false;  // ```inline code``` on one line
    language = language.substr(0, language.find_first_of(" \t{"));
    for (char& c : language) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    size_t end = lines.size();
    const std::string last = Trim(lines.back());
    if (last.rfind(fence, 0) == 0 && last.find_first_not_of(first[0]) == npos) end = lines.size() - 1;
    code.clear();
    for (size_t k = 1; k < end; ++k) {
        // Another fence inside: more than one block, which is Markdown's to read.
        if (Trim(lines[k]).rfind(fence, 0) == 0) return false;
        code.append(lines[k]);
        code += '\n';
    }
    return !IsBlank(code);
}
}  // namespace

Parsed Detect(std::string_view text, Format forced) {
    Parsed r;
    const std::string trimmed = Trim(text);
    if (trimmed.empty()) return r;
    // One code block: what is inside it, read as its language says, or as whatever it reads as.
    if (forced != Format::Markdown) {
        std::string code, language;
        if (UnwrapFence(trimmed, code, language)) {
            Format said = Format::None;
            if (language == "yaml" || language == "yml") said = Format::Yaml;
            else if (language == "json" || language == "jsonc") said = Format::Json;
            else if (language == "jsonl" || language == "ndjson") said = Format::JsonLines;
            else if (language == "csv" || language == "tsv") said = Format::Delimited;
            Parsed inside;
            if (forced != Format::None) inside = Detect(code, forced);
            else if (said != Format::None) inside = Detect(code, said);
            if (inside.format == Format::None && forced == Format::None) inside = Detect(code);
            if (inside.format != Format::None) {
                inside.fence = language.empty() ? "code" : language;
                return inside;
            }
        }
    }
    auto finishTree = [&](Format f) {
        r.format = f;
        r.hasTable = TableFromArray(r.tree, r.table);
        // Or the first list of objects one level down, as in kubectl's {"items": [...]}; in Markdown, the first table
        // in any section.
        const int depth = f == Format::Markdown ? 8 : 1;
        std::function<void(const Node&, const std::string&, int)> look = [&](const Node& n, const std::string& path, int level) {
            for (size_t k = 0; !r.hasTable && n.kind == Node::Object && k < n.children.size(); ++k) {
                const std::string here = path + PathStep(n, k);
                if (TableFromArray(n.children[k], r.table)) {
                    r.hasTable = true;
                    r.tablePath = here;
                } else if (level + 1 < depth) {
                    look(n.children[k], here, level + 1);
                }
            }
        };
        if (!r.hasTable) look(r.tree, "", 0);
        return true;
    };
    // `among`: also JSON among other text. Under Any format that is tried after dumps, whose lines (print_r's
    // "[1] => 443") would read as JSON arrays.
    auto tryJson = [&](bool among) {
        if (ParseJson(trimmed, r.tree)) {
            r.source = trimmed;
            return finishTree(Format::Json);
        }
        if (!among) return false;
        // JSON found among other text, such as a prompt before it: the biggest value starting a line.
        const auto lines = SplitLines(trimmed);
        size_t offset = 0, bestStart = 0, bestEnd = 0, coveredTo = 0;
        Node best;
        std::vector<size_t> lineStarts;
        for (std::string_view l : lines) {
            lineStarts.push_back(offset);
            offset += l.size() + 1;
        }
        int tried = 0;
        for (size_t k = 0; k < lines.size() && tried < 2000; ++k) {
            const size_t first = lines[k].find_first_not_of(" \t");
            if (first == npos || (lines[k][first] != '{' && lines[k][first] != '[')) continue;
            const size_t start = lineStarts[k] + first;
            if (start < coveredTo) continue;
            ++tried;
            size_t p = start;
            Node n;
            if (!ParseJsonValue(trimmed, p, n, nullptr) || !n.IsContainer()) continue;
            if (p - start > bestEnd - bestStart) {
                best = std::move(n);
                bestStart = start;
                bestEnd = p;
            }
            coveredTo = p;
        }
        if (bestEnd > bestStart) {
            // JSON Lines: every line a value of its own.
            size_t values = 0, nonBlank = 0;
            Node all;
            all.kind = Node::Array;
            for (std::string_view l : lines) {
                if (IsBlank(l)) continue;
                ++nonBlank;
                Node n;
                if (ParseJson(Trim(l), n) && n.IsContainer()) {
                    ++values;
                    all.children.push_back(std::move(n));
                }
            }
            if (values >= 2 && values == nonBlank) {
                r.tree = std::move(all);
                r.source = trimmed;
                return finishTree(Format::JsonLines);
            }
            for (size_t k = 0; k < lines.size(); ++k) {
                if (IsBlank(lines[k])) continue;
                if (lineStarts[k] + lines[k].size() <= bestStart) ++r.skippedBefore;
                else if (lineStarts[k] >= bestEnd) ++r.skippedAfter;
            }
            // Text after the JSON on its last line counts too.
            r.tree = std::move(best);
            r.source = trimmed.substr(bestStart, bestEnd - bestStart);
            return finishTree(Format::Json);
        }
        return false;
    };
    // The other formats, from the whole text, or else with a few lines dropped from either end: a prompt and the
    // command before the output, and the next prompt after it.
    const auto allLines = SplitLines(trimmed);
    auto around = [&](auto&& reads) {
        if (reads(std::string_view(trimmed))) return true;
        if (allLines.size() > 50000) return false;
        for (size_t drop = 1; drop <= 6; ++drop) {
            for (size_t front = 0; front <= std::min<size_t>(drop, 3); ++front) {
                const size_t back = drop - front;
                if (back > 3 || front + back + 2 > allLines.size()) continue;
                std::string part;
                for (size_t k = front; k < allLines.size() - back; ++k) {
                    part.append(allLines[k]);
                    part += '\n';
                }
                if (reads(std::string_view(part))) {
                    r.skippedBefore = front;
                    r.skippedAfter = back;
                    return true;
                }
            }
        }
        return false;
    };
    auto tryDump = [&](std::string_view text) {
        Node json;
        if (ParseJson(Trim(text), json) || !ReadDump(text, r.language)) return false;  // JSON with true or null in it
        r.source = Trim(text);
        r.format = Format::Dump;
        return true;
    };
    // As around(), but a dump is often one line, after a prompt and the command that printed it.
    auto aroundDump = [&] {
        if (tryDump(trimmed)) return true;
        if (allLines.size() > 50000) return false;
        for (size_t front = 0; front <= 3; ++front) {
            for (size_t back = 0; back <= 3; ++back) {
                if (front + back == 0 || front + back >= allLines.size()) continue;
                std::string part;
                for (size_t k = front; k < allLines.size() - back; ++k) {
                    part.append(allLines[k]);
                    part += '\n';
                }
                if (tryDump(part)) {
                    r.skippedBefore = front;
                    r.skippedAfter = back;
                    return true;
                }
            }
        }
        return false;
    };
    auto tryDelimited = [&](std::string_view text) {
        size_t bestColumns = 0;
        for (char d : {',', '\t', ';', '|'}) {
            Table t;
            if (ParseDelimited(text, d, t) && t.header.size() > bestColumns) {
                bestColumns = t.header.size();
                r.table = std::move(t);
                r.delimiter = d;
            }
        }
        if (!bestColumns) return false;
        r.source = std::string(text);
        r.format = Format::Delimited;
        r.hasTable = true;
        return true;
    };
    auto tryYaml = [&](std::string_view text, bool strict) {
        Node n;
        if (!ParseYaml(text, n)) return false;
        // A line of text with a colon in it reads as a mapping of one: not enough to call it YAML.
        // (Asked for by name, a mapping or list of one will do; a lone scalar never does.)
        if (!n.IsContainer()) return false;
        if (strict && !(n.children.size() >= 2 || (n.children.size() == 1 && n.children[0].IsContainer()))) return false;
        r.tree = std::move(n);
        r.source = std::string(text);
        return finishTree(Format::Yaml);
    };
    // Markdown: first when it shows what only Markdown has (more than one heading, code fences or tables), or else
    // after YAML, which reads "# Title" as a comment and "- item" as a list.
    auto tryMarkdown = [&](std::string_view text, bool strong, bool asked = false) {
        // A prompt after the output (ending in >, $, # or %) would read as a paragraph: it is left out.
        std::string body(text);
        size_t dropped = 0;
        const size_t lastBreak = body.find_last_of('\n');
        if (lastBreak != npos) {
            const std::string last = Trim(body.substr(lastBreak + 1));
            if (!last.empty() && std::string_view(">$#%").find(last.back()) != npos && last.find('|') == npos &&
                last[0] != '#' && last[0] != '>') {
                body.resize(lastBreak);
                dropped = 1;
            }
        }
        Node n;
        MarkdownSigns s;
        if (!ParseMarkdown(body, n, &s)) return false;
        const int marks = s.headings + s.fences + s.tables;
        if (asked ? s.blocks < 1
                  : strong ? (marks < 2 || s.blocks < 3) : (marks < 1 || (s.blocks < 2 && s.fences == 0))) return false;
        r.tree = std::move(n);
        r.skippedAfter = dropped;
        r.source = body;
        return finishTree(Format::Markdown);
    };
    auto tryColumns = [&](std::string_view text) {
        if (!ParseColumns(text, r.table)) return false;
        r.source = std::string(text);
        r.format = Format::Columns;
        r.hasTable = true;
        return true;
    };
    switch (forced) {
        case Format::Json:
        case Format::JsonLines: tryJson(true); break;
        case Format::Yaml: around([&](std::string_view t) { return tryYaml(t, false); }); break;
        case Format::Delimited: around(tryDelimited); break;
        case Format::Columns: around(tryColumns); break;
        case Format::Markdown: tryMarkdown(trimmed, false, true); break;
        case Format::Dump: aroundDump(); break;
        default:
            tryJson(false) || aroundDump() || tryJson(true) || around(tryDelimited) || tryMarkdown(trimmed, true) ||
                around([&](std::string_view t) { return tryYaml(t, true); }) || tryMarkdown(trimmed, false) ||
                around(tryColumns);
    }
    if (r.format == Format::None) r = Parsed();
    return r;
}

std::string PathStep(const Node& parent, size_t index) {
    if (parent.kind == Node::Array) return "[" + std::to_string(index) + "]";
    const std::string& key = parent.children[index].key;
    const bool plain = !key.empty() && (std::isalpha(static_cast<unsigned char>(key[0])) || key[0] == '_') &&
                       std::all_of(key.begin(), key.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
    if (plain) return "." + key;
    std::string quoted;
    JsonString(quoted, key);
    return "." + quoted;
}

std::string ToJson(const Node& node, int indent) {
    std::string out;
    WriteJson(out, node, indent, 0);
    return out;
}

std::string Pretty(const Parsed& parsed) {
    if (parsed.format == Format::Json) return ToJson(parsed.tree, 2);
    if (parsed.format == Format::Dump) return PrettyDump(parsed.source, parsed.language);
    if (parsed.format != Format::JsonLines) return {};
    std::string out;
    for (const Node& line : parsed.tree.children) out += ToJson(line, 2) + "\n";
    return out;
}

std::string ValueText(const Node& node) { return node.IsContainer() ? ToJson(node, 0) : node.kind == Node::Null ? "null" : node.value; }

std::string Label(const Node& node, const std::string& name) {
    const std::string lead = name.empty() ? std::string() : name + (node.IsContainer() ? " " : ": ");
    if (node.kind == Node::Object) return lead + "{" + std::to_string(node.children.size()) + "}";
    if (node.kind == Node::Array) return lead + "[" + std::to_string(node.children.size()) + "]";
    std::string v = node.kind == Node::Null ? "null" : node.value;
    if (v.size() > 300) v = v.substr(0, 300) + "...";
    std::string shown;
    for (char c : v) {
        if (c == '\n') shown += "\\n";
        else if (c == '\r') shown += "\\r";
        else if (c == '\t') shown += "\\t";
        else shown += c;
    }
    return lead + (node.kind == Node::String ? "\"" + shown + "\"" : shown);
}

const char* FormatName(Format f) {
    switch (f) {
        case Format::Json: return "JSON";
        case Format::JsonLines: return "JSON Lines";
        case Format::Yaml: return "YAML";
        case Format::Delimited: return "CSV";
        case Format::Columns: return "Columns";
        case Format::Dump: return "Variable dump";
        case Format::Markdown: return "Markdown";
        default: return "Nothing recognised";
    }
}

bool Contains(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) return true;
    return Lower(haystack).find(Lower(needle)) != npos;
}

int CompareCells(const std::string& a, const std::string& b) {
    auto number = [](const std::string& s, double& v) {
        if (s.empty()) return false;
        char* end = nullptr;
        v = std::strtod(s.c_str(), &end);
        return end && *end == '\0';
    };
    double x = 0, y = 0;
    if (number(a, x) && number(b, y)) return x < y ? -1 : x > y ? 1 : 0;
    const std::string la = Lower(a), lb = Lower(b);
    return la < lb ? -1 : la > lb ? 1 : 0;
}

}  // namespace tn::inspect
