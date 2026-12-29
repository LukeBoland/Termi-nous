#include "Markdown.h"

#include <algorithm>
#include <cctype>
#include <regex>
#include <set>

namespace tn::ai {
namespace {

bool Space(char c) { return c == ' ' || c == '\t'; }
bool Word(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || (static_cast<unsigned char>(c) & 0x80) != 0; }

std::string TrimLeft(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && Space(s[i])) ++i;
    return s.substr(i);
}

std::string TrimRight(std::string s) {
    while (!s.empty() && (Space(s.back()) || s.back() == '\r')) s.pop_back();
    return s;
}

std::string Trim(const std::string& s) { return TrimRight(TrimLeft(s)); }

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Columns of indentation, a tab counting as four.
int Indent(const std::string& s) {
    int n = 0;
    for (char c : s) {
        if (c == ' ') ++n;
        else if (c == '\t') n += 4;
        else break;
    }
    return n;
}

// The line without up to `columns` of its indentation.
std::string Unindent(const std::string& s, int columns) {
    size_t i = 0;
    int n = 0;
    while (i < s.size() && n < columns && Space(s[i])) {
        n += s[i] == '\t' ? 4 : 1;
        ++i;
    }
    return s.substr(i);
}

std::vector<std::string> Lines(const std::string& text) {
    std::vector<std::string> lines;
    size_t at = 0;
    while (at <= text.size()) {
        const size_t end = text.find('\n', at);
        std::string line = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
        if (end == std::string::npos) break;
        at = end + 1;
    }
    return lines;
}

// Three or more of one of - * _, perhaps with spaces between.
bool IsRule(const std::string& t) {
    if (t.empty() || (t[0] != '-' && t[0] != '*' && t[0] != '_')) return false;
    int count = 0;
    for (char c : t) {
        if (c == t[0]) ++count;
        else if (!Space(c)) return false;
    }
    return count >= 3;
}

bool IsTableSeparator(const std::string& t) {
    if (t.find('|') == std::string::npos || t.find('-') == std::string::npos) return false;
    return std::all_of(t.begin(), t.end(), [](char c) { return c == '|' || c == '-' || c == ':' || Space(c); });
}

std::string PlainText(const std::string& markdown) {
    std::string s;
    for (const MdSpan& span : ParseInline(markdown)) s += span.text;
    return s;
}

std::vector<std::string> Cells(const std::string& line) {
    std::string t = Trim(line);
    if (!t.empty() && t.front() == '|') t.erase(0, 1);
    if (!t.empty() && t.back() == '|' && (t.size() < 2 || t[t.size() - 2] != '\\')) t.pop_back();
    std::vector<std::string> cells;
    std::string cell;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '\\' && i + 1 < t.size() && t[i + 1] == '|') {
            cell += '|';
            ++i;
        } else if (t[i] == '|') {
            cells.push_back(PlainText(Trim(cell)));
            cell.clear();
        } else {
            cell += t[i];
        }
    }
    cells.push_back(PlainText(Trim(cell)));
    return cells;
}

// A list item's marker: its length, with the spaces after it, or 0.
size_t BulletMarker(const std::string& t) {
    if (t.size() >= 2 && (t[0] == '-' || t[0] == '*' || t[0] == '+') && Space(t[1])) {
        size_t n = 1;
        while (n < t.size() && Space(t[n])) ++n;
        return n;
    }
    return 0;
}

size_t NumberMarker(const std::string& t, std::string& number) {
    size_t n = 0;
    while (n < t.size() && n < 9 && std::isdigit(static_cast<unsigned char>(t[n]))) ++n;
    if (n == 0 || n + 1 >= t.size() || (t[n] != '.' && t[n] != ')') || !Space(t[n + 1])) return 0;
    number = t.substr(0, n);
    n += 1;
    while (n < t.size() && Space(t[n])) ++n;
    return n;
}

// Whether a run of `delimiter` after `from` could close what one at `from` would open: not straight after a space.
bool Closes(const std::string& text, size_t from, const std::string& delimiter) {
    for (size_t p = text.find(delimiter, from); p != std::string::npos; p = text.find(delimiter, p + 1)) {
        if (p > 0 && (Space(text[p - 1]) || text[p - 1] == '\\')) continue;
        if (delimiter[0] == '_' && p + delimiter.size() < text.size() && Word(text[p + delimiter.size()])) continue;
        return true;
    }
    return false;
}

}  // namespace

std::vector<MdSpan> ParseInline(const std::string& text) {
    std::vector<MdSpan> out;
    MdSpan cur;
    auto emit = [&] {
        if (!cur.text.empty()) out.push_back(cur);
        cur.text.clear();
    };
    // What nothing closes from some point on, nothing closes from later on either: not looked for again.
    std::set<std::string> unclosed;
    const auto closes = [&](size_t from, const std::string& delimiter) {
        if (unclosed.count(delimiter)) return false;
        if (Closes(text, from, delimiter)) return true;
        unclosed.insert(delimiter);
        return false;
    };
    const size_t n = text.size();
    size_t i = 0;
    while (i < n) {
        const char c = text[i];
        if (c == '\\' && i + 1 < n && std::ispunct(static_cast<unsigned char>(text[i + 1]))) {
            cur.text += text[i + 1];
            i += 2;
            continue;
        }
        if (c == '`') {
            size_t k = 0;
            while (i + k < n && text[i + k] == '`') ++k;
            const std::string ticks(k, '`');
            size_t close = std::string::npos;
            for (size_t p = unclosed.count(ticks) ? std::string::npos : text.find(ticks, i + k); p != std::string::npos; p = text.find(ticks, p + 1)) {
                if ((p + k >= n || text[p + k] != '`') && text[p - 1] != '`') {
                    close = p;
                    break;
                }
            }
            if (close == std::string::npos) {
                unclosed.insert(ticks);
                cur.text += ticks;
                i += k;
                continue;
            }
            std::string inner = text.substr(i + k, close - i - k);
            if (inner.size() >= 2 && inner.front() == ' ' && inner.back() == ' ' && inner.find_first_not_of(' ') != std::string::npos)
                inner = inner.substr(1, inner.size() - 2);
            emit();
            MdSpan code = cur;
            code.code = true;
            code.text = inner;
            out.push_back(code);
            i = close + k;
            continue;
        }
        if (c == '*' || c == '_') {
            size_t k = 0;
            while (i + k < n && text[i + k] == c) ++k;
            const char before = i > 0 ? text[i - 1] : ' ';
            const char after = i + k < n ? text[i + k] : ' ';
            if (c == '_' && Word(before) && Word(after)) {  // snake_case
                cur.text.append(k, c);
                i += k;
                continue;
            }
            size_t at = i;
            while (k > 0) {
                const bool canOpen = !Space(after) && !(c == '_' && Word(before));
                if (k >= 2 && (cur.bold || (canOpen && closes(at + k, std::string(2, c))))) {
                    emit();
                    cur.bold = !cur.bold;
                    k -= 2;
                    at += 2;
                } else if (cur.italic || (canOpen && closes(at + k, std::string(1, c)))) {
                    emit();
                    cur.italic = !cur.italic;
                    k -= 1;
                    at += 1;
                } else {
                    cur.text.append(k, c);
                    at += k;
                    k = 0;
                }
            }
            i = at;
            continue;
        }
        if (c == '~' && i + 1 < n && text[i + 1] == '~') {
            if (cur.strike || (i + 2 < n && !Space(text[i + 2]) && Closes(text, i + 2, "~~"))) {
                emit();
                cur.strike = !cur.strike;
            } else {
                cur.text += "~~";
            }
            i += 2;
            continue;
        }
        if (c == '[') {
            const size_t close = text.find(']', i + 1);
            const size_t end = close != std::string::npos && close + 1 < n && text[close + 1] == '(' ? text.find(')', close + 2)
                                                                                                      : std::string::npos;
            if (end != std::string::npos) {
                std::string url = Trim(text.substr(close + 2, end - close - 2));
                if (const size_t space = url.find(' '); space != std::string::npos) url.erase(space);  // a title after it
                if (url.size() >= 2 && url.front() == '<' && url.back() == '>') url = url.substr(1, url.size() - 2);
                emit();
                for (MdSpan s : ParseInline(text.substr(i + 1, close - i - 1))) {
                    s.bold = s.bold || cur.bold;
                    s.italic = s.italic || cur.italic;
                    s.strike = s.strike || cur.strike;
                    s.link = url;
                    out.push_back(std::move(s));
                }
                i = end + 1;
                continue;
            }
        }
        const bool angle = c == '<' && (text.compare(i + 1, 7, "http://") == 0 || text.compare(i + 1, 8, "https://") == 0);
        if (angle || ((c == 'h') && (i == 0 || !Word(text[i - 1])) &&
                      (text.compare(i, 7, "http://") == 0 || text.compare(i, 8, "https://") == 0))) {
            size_t start = angle ? i + 1 : i, j = start;
            while (j < n && !std::isspace(static_cast<unsigned char>(text[j])) && text[j] != '<' && text[j] != '>' && text[j] != '"' &&
                   text[j] != '`')
                ++j;
            size_t stop = j;
            // Punctuation after a link is the sentence's; a ")" is the link's only when it closes a "(" in it.
            for (bool more = true; more && stop > start;) {
                more = false;
                if (std::string(".,;:!?'*_").find(text[stop - 1]) != std::string::npos) {
                    --stop;
                    more = true;
                } else if (text[stop - 1] == ')') {
                    const auto opened = std::count(text.begin() + static_cast<std::ptrdiff_t>(start), text.begin() + static_cast<std::ptrdiff_t>(stop), '(');
                    const auto closed = std::count(text.begin() + static_cast<std::ptrdiff_t>(start), text.begin() + static_cast<std::ptrdiff_t>(stop), ')');
                    if (closed > opened) {
                        --stop;
                        more = true;
                    }
                }
            }
            if (angle && j < n && text[j] == '>') stop = j;
            emit();
            MdSpan link = cur;
            link.text = text.substr(start, stop - start);
            link.link = link.text;
            out.push_back(link);
            i = angle && stop == j ? j + 1 : stop;
            continue;
        }
        cur.text += c;
        ++i;
    }
    emit();
    return out;
}

std::vector<MdBlock> ParseMarkdown(const std::string& text) {
    const std::vector<std::string> lines = Lines(text);
    std::vector<MdBlock> out;
    MdBlock pending;
    std::string pendingText;
    bool open = false;
    auto flush = [&] {
        if (!open) return;
        pending.spans = ParseInline(pendingText);
        out.push_back(std::move(pending));
        pending = MdBlock();
        pendingText.clear();
        open = false;
    };
    auto start = [&](MdBlock::Kind kind, int level, const std::string& first) {
        flush();
        pending.kind = kind;
        pending.level = level;
        pendingText = first;
        open = true;
    };
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        const int indent = Indent(line);
        const std::string t = Trim(line);
        if (t.empty()) {
            flush();
            continue;
        }
        // A code block, to its closing fence (or the end, when the answer is still arriving).
        if (t.compare(0, 3, "```") == 0 || t.compare(0, 3, "~~~") == 0) {
            flush();
            size_t k = 0;
            while (k < t.size() && t[k] == t[0]) ++k;
            MdBlock b;
            b.kind = MdBlock::Code;
            std::string info = Trim(t.substr(k));
            b.language = Lower(info.substr(0, info.find_first_of(" \t{")));
            b.closed = false;
            bool first = true;
            for (++i; i < lines.size(); ++i) {
                const std::string c = Trim(lines[i]);
                if (c.size() >= k && c.find_first_not_of(t[0]) >= k && c.find_first_not_of(t[0]) == std::string::npos) {
                    b.closed = true;
                    break;
                }
                b.code += (first ? "" : "\n") + TrimRight(Unindent(lines[i], indent));
                first = false;
            }
            out.push_back(std::move(b));
            continue;
        }
        if (IsRule(t)) {
            flush();
            MdBlock rule;
            rule.kind = MdBlock::Rule;
            out.push_back(rule);
            continue;
        }
        if (t[0] == '#') {
            size_t h = 0;
            while (h < t.size() && t[h] == '#') ++h;
            if (h <= 6 && (h == t.size() || Space(t[h]))) {
                std::string title = Trim(t.substr(h));
                while (!title.empty() && title.back() == '#') title.pop_back();
                start(MdBlock::Heading, static_cast<int>(h), Trim(title));
                flush();
                continue;
            }
        }
        if (t.find('|') != std::string::npos && i + 1 < lines.size() && IsTableSeparator(Trim(lines[i + 1]))) {
            flush();
            MdBlock table;
            table.kind = MdBlock::Table;
            table.rows.push_back(Cells(t));
            ++i;
            while (i + 1 < lines.size() && Trim(lines[i + 1]).find('|') != std::string::npos) table.rows.push_back(Cells(lines[++i]));
            out.push_back(std::move(table));
            continue;
        }
        const int depth = std::min(5, (indent + 1) / 3);
        if (const size_t m = BulletMarker(t)) {
            start(MdBlock::Bullet, depth, t.substr(m));
            continue;
        }
        std::string number;
        if (const size_t m = NumberMarker(t, number)) {
            start(MdBlock::Numbered, depth, t.substr(m));
            pending.number = number;
            continue;
        }
        if (t[0] == '>') {
            std::string quoted = t.substr(1);
            if (!quoted.empty() && Space(quoted[0])) quoted.erase(0, 1);
            if (open && pending.kind == MdBlock::Quote) pendingText += "\n" + quoted;
            else start(MdBlock::Quote, 0, quoted);
            continue;
        }
        if (open) pendingText += "\n" + t;
        else start(MdBlock::Paragraph, 0, t);
    }
    flush();
    return out;
}

std::string CommandInBlock(const MdBlock& block) {
    if (block.kind != MdBlock::Code || !block.closed) return {};
    static const char* const kShells[] = {"sh",   "bash",       "shell",      "zsh", "fish", "ksh",   "console", "shellsession",
                                          "shell-session", "terminal", "powershell", "pwsh", "ps",  "ps1", "posh",  "cmd",
                                          "bat",  "batch",      "dos"};
    const std::string& lang = block.language;
    const bool shell = std::find_if(std::begin(kShells), std::end(kShells), [&](const char* s) { return lang == s; }) != std::end(kShells);
    if (!shell && !lang.empty()) return {};
    // A prompt written in front of a command: $, PS>, PS C:\path>, C:\path>.
    static const std::regex prompt(R"(^(\$ |PS> |PS [^>]*> |[A-Za-z]:\\[^>]*> ?))");
    std::vector<std::string> commands, all;
    bool prompted = false;
    for (const std::string& line : Lines(block.code)) {
        const std::string t = TrimRight(line);
        std::smatch m;
        if (std::regex_search(t, m, prompt)) {
            prompted = true;
            const std::string rest = Trim(t.substr(static_cast<size_t>(m.length(0))));
            if (!rest.empty()) commands.push_back(rest);
        }
        if (!Trim(t).empty()) all.push_back(t);
    }
    // With prompts, the lines without one are the commands' output.
    if (!prompted) {
        if (lang == "console" || lang == "shellsession" || lang == "shell-session" || lang == "terminal") return {};
        commands = all;
    }
    if (commands.empty() || commands.size() > 20 || (lang.empty() && commands.size() != 1)) return {};
    if (commands.size() == 1) commands[0] = Trim(commands[0]);
    std::string out;
    for (size_t i = 0; i < commands.size(); ++i) out += (i ? "\n" : "") + commands[i];
    return out;
}

}  // namespace tn::ai
