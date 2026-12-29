#include "PaneDiff.h"

#include <algorithm>

#include "Utf.h"

namespace tn {

std::vector<std::u32string> LogicalLines(const Terminal& term) {
    std::vector<std::u32string> lines;
    std::u32string current;
    bool open = false;
    for (int64_t ln = term.firstLine(); ln < term.endLine(); ++ln) {
        const bool wrapped = term.GetLine(ln).wrapped;
        current += term.LineText(ln, !wrapped);
        open = true;
        if (!wrapped) {
            lines.push_back(std::move(current));
            current.clear();
            open = false;
        }
    }
    if (open) lines.push_back(std::move(current));
    while (!lines.empty() && lines.back().empty()) lines.pop_back();
    return lines;
}

std::string SessionText(const Terminal& term) {
    std::string out;
    for (const std::u32string& line : LogicalLines(term)) {
        for (char32_t c : line) AppendUtf8(out, c);
        out += "\r\n";
    }
    return out;
}

namespace {

// A part of a file name: no characters Windows refuses, no spaces or dots at its ends, not too long.
std::string FileNamePart(const std::string& s) {
    std::u32string in = DecodeUtf8(s), out;
    for (char32_t c : in)
        out += (c < 0x20 || c == 0x7f || std::u32string(U"\\/:*?\"<>|").find(c) != std::u32string::npos) ? U'-' : c;
    while (!out.empty() && (out.front() == U' ' || out.front() == U'.')) out.erase(0, 1);
    if (out.size() > 60) out.resize(60);
    while (!out.empty() && (out.back() == U' ' || out.back() == U'.')) out.pop_back();
    std::string utf8;
    for (char32_t c : out) AppendUtf8(utf8, c);
    return utf8;
}

}  // namespace

std::string SessionFileName(const std::string& tabName, const std::string& section, const std::tm& when) {
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", &when);
    std::string name = FileNamePart(tabName);
    if (name.empty()) name = "Session";
    const std::string part = FileNamePart(section);
    if (!part.empty()) name += "_" + part;
    return name + "_" + stamp + ".txt";
}

std::vector<DiffLine> DiffLines(const std::vector<std::u32string>& a, const std::vector<std::u32string>& b,
                                size_t maxEdits) {
    std::vector<DiffLine> out;
    // The same at the start and the end needn't go through the search.
    size_t prefix = 0;
    while (prefix < a.size() && prefix < b.size() && a[prefix] == b[prefix]) ++prefix;
    size_t suffix = 0;
    while (suffix < a.size() - prefix && suffix < b.size() - prefix &&
           a[a.size() - 1 - suffix] == b[b.size() - 1 - suffix])
        ++suffix;
    for (size_t i = 0; i < prefix; ++i) out.push_back({' ', i, i, a[i]});

    const long n = static_cast<long>(a.size() - prefix - suffix);
    const long m = static_cast<long>(b.size() - prefix - suffix);
    auto A = [&](long i) -> const std::u32string& { return a[prefix + static_cast<size_t>(i)]; };
    auto B = [&](long j) -> const std::u32string& { return b[prefix + static_cast<size_t>(j)]; };

    // Myers: v[k] is the furthest x on diagonal k after d edits. Each step's v is kept (only its -d..d) to walk back.
    const long maxD = std::min<long>(n + m, static_cast<long>(maxEdits));
    std::vector<std::vector<long>> trace;  // trace[d][k + d]: v before step d, for k in -d..d
    std::vector<long> v(static_cast<size_t>(2 * (n + m) + 3), 0);
    const long off = n + m + 1;
    bool found = n == 0 && m == 0;
    long dFound = 0;
    for (long d = 0; d <= maxD && !found; ++d) {
        trace.emplace_back(v.begin() + (off - d), v.begin() + (off + d + 1));
        for (long k = -d; k <= d; k += 2) {
            long x = (k == -d || (k != d && v[off + k - 1] < v[off + k + 1])) ? v[off + k + 1] : v[off + k - 1] + 1;
            long y = x - k;
            while (x < n && y < m && A(x) == B(y)) ++x, ++y;
            v[off + k] = x;
            if (x >= n && y >= m) {
                found = true;
                dFound = d;
                break;
            }
        }
    }

    std::vector<DiffLine> middle;
    if (found && (n > 0 || m > 0)) {
        long x = n, y = m;
        for (long d = dFound; d >= 0; --d) {
            const std::vector<long>& pv = trace[static_cast<size_t>(d)];
            auto at = [&](long k) { return pv[static_cast<size_t>(k + d)]; };
            const long k = x - y;
            long prevK, prevX, prevY;
            if (d == 0) {
                prevK = 0, prevX = 0, prevY = 0;
            } else {
                prevK = (k == -d || (k != d && at(k - 1) < at(k + 1))) ? k + 1 : k - 1;
                // v before step d holds step d-1's values, which lie on -(d-1)..d-1.
                prevX = at(prevK);
                prevY = prevX - prevK;
            }
            while (x > prevX && y > prevY) {
                --x, --y;
                middle.push_back({' ', static_cast<size_t>(x), static_cast<size_t>(y), A(x)});
            }
            if (d > 0) {
                if (x == prevX) {
                    --y;
                    middle.push_back({'+', static_cast<size_t>(x), static_cast<size_t>(y), B(y)});
                } else {
                    --x;
                    middle.push_back({'-', static_cast<size_t>(x), static_cast<size_t>(y), A(x)});
                }
            }
            x = prevX, y = prevY;
        }
        std::reverse(middle.begin(), middle.end());
    } else if (!found) {
        // Too different to search: all of the first's middle out, all of the second's in.
        for (long i = 0; i < n; ++i) middle.push_back({'-', static_cast<size_t>(i), 0, A(i)});
        for (long j = 0; j < m; ++j) middle.push_back({'+', static_cast<size_t>(n), static_cast<size_t>(j), B(j)});
    }
    for (DiffLine& l : middle) {
        l.a += prefix;
        l.b += prefix;
        out.push_back(std::move(l));
    }
    for (size_t i = 0; i < suffix; ++i) {
        const size_t ai = a.size() - suffix + i, bi = b.size() - suffix + i;
        out.push_back({' ', ai, bi, a[ai]});
    }
    return out;
}

DiffCounts CountDiff(const std::vector<DiffLine>& diff) {
    DiffCounts c;
    for (const DiffLine& l : diff) {
        if (l.op == '-') ++c.removed;
        else if (l.op == '+') ++c.added;
        else ++c.same;
    }
    return c;
}

namespace {

std::string Text(const std::u32string& s) {
    std::string out;
    for (char32_t c : s) AppendUtf8(out, c < 0x20 || c == 0x7f ? U' ' : c);
    return out;
}

std::string Plural(size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

}  // namespace

std::string RenderDiff(const std::vector<DiffLine>& diff, const std::string& nameA, const std::string& nameB,
                       size_t context, const std::string& heading) {
    const char* kRed = "\x1b[31m";
    const char* kGreen = "\x1b[32m";
    const char* kCyan = "\x1b[36m";
    const char* kDim = "\x1b[2m";
    const char* kBold = "\x1b[1m";
    const char* kReset = "\x1b[0m";
    const DiffCounts c = CountDiff(diff);
    // A program can set a title, and this goes to a terminal.
    const auto plain = [](std::string name) {
        std::erase_if(name, [](char ch) { return static_cast<unsigned char>(ch) < 0x20 || ch == 0x7F; });
        return name;
    };
    std::string out;
    out += std::string(kBold) + heading + kReset + "\r\n";
    out += std::string(kRed) + "--- " + plain(nameA) + " (" + Plural(c.removed + c.same, "line", "lines") + ")" + kReset + "\r\n";
    out += std::string(kGreen) + "+++ " + plain(nameB) + " (" + Plural(c.added + c.same, "line", "lines") + ")" + kReset + "\r\n";
    if (c.removed == 0 && c.added == 0) {
        out += "\r\nThey are the same.\r\n";
        return out;
    }
    out += "\r\n" + Plural(c.removed, "line", "lines") + " only in the first, " + Plural(c.added, "line", "lines") +
           " only in the second, " + std::to_string(c.same) + " in both.\r\n";

    // Hunks: each change with `context` lines either side, those that touch or overlap joined.
    size_t i = 0;
    while (i < diff.size()) {
        while (i < diff.size() && diff[i].op == ' ') ++i;
        if (i >= diff.size()) break;
        const size_t start = i >= context ? i - context : 0;
        size_t end = i;  // one past the hunk's last line
        size_t sameRun = 0;
        for (size_t j = i; j < diff.size(); ++j) {
            if (diff[j].op != ' ') {
                sameRun = 0;
                end = j + 1;
            } else if (++sameRun > 2 * context) {
                break;
            }
        }
        end = std::min(diff.size(), end + context);
        size_t countA = 0, countB = 0;
        for (size_t j = start; j < end; ++j) {
            if (diff[j].op != '+') ++countA;
            if (diff[j].op != '-') ++countB;
        }
        out += "\r\n" + std::string(kCyan) + "@@ -" + std::to_string(diff[start].a + 1) + "," + std::to_string(countA) +
               " +" + std::to_string(diff[start].b + 1) + "," + std::to_string(countB) + " @@" + kReset + "\r\n";
        for (size_t j = start; j < end; ++j) {
            const DiffLine& l = diff[j];
            const char* colour = l.op == '-' ? kRed : l.op == '+' ? kGreen : kDim;
            out += std::string(colour) + l.op + " " + Text(l.text) + kReset + "\r\n";
        }
        i = end;
    }
    return out;
}

std::vector<std::u32string> SplitLines(const std::u32string& text) {
    std::vector<std::u32string> lines;
    std::u32string line;
    for (size_t i = 0; i < text.size(); ++i) {
        const char32_t c = text[i];
        if (c == U'\r' && i + 1 < text.size() && text[i + 1] == U'\n') continue;
        if (c == U'\n' || c == U'\r') {
            lines.push_back(std::move(line));
            line.clear();
        } else {
            line += c;
        }
    }
    if (!line.empty()) lines.push_back(std::move(line));
    return lines;
}

std::u32string CombineSelections(const std::vector<NamedText>& selections) {
    if (selections.size() == 1) return selections.front().text;
    std::u32string out;
    for (const NamedText& s : selections) {
        if (!out.empty()) out += U"\r\n\r\n";
        out += U"--- " + DecodeUtf8(s.name) + U" ---\r\n" + s.text;
    }
    return out;
}

}  // namespace tn
