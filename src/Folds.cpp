#include "Folds.h"

#include <algorithm>
#include <cstdio>
#include <limits>

namespace tn {

std::string DurationText(const CommandMark& m) {
    if (!m.startedMs || !m.finishedMs || m.finishedMs < m.startedMs || m.endLine < 0) return {};
    const uint64_t ms = m.finishedMs - m.startedMs;
    char buf[32];
    if (ms < 10000) std::snprintf(buf, sizeof(buf), "%.1f s", static_cast<double>(ms) / 1000.0);
    else if (ms < 60000) std::snprintf(buf, sizeof(buf), "%u s", static_cast<unsigned>(ms / 1000));
    else if (ms < 3600000)
        std::snprintf(buf, sizeof(buf), "%u min %02u s", static_cast<unsigned>(ms / 60000),
                      static_cast<unsigned>(ms / 1000 % 60));
    else
        std::snprintf(buf, sizeof(buf), "%u h %02u min", static_cast<unsigned>(ms / 3600000),
                      static_cast<unsigned>(ms / 60000 % 60));
    return buf;
}

std::string OutcomeText(const CommandMark& m) {
    if (m.endLine < 0) return {};
    std::string text = m.exitCode >= 0 ? "exit " + std::to_string(m.exitCode) : std::string();
    const std::string took = DurationText(m);
    if (!took.empty()) text += (text.empty() ? "" : ", ") + took;
    return text;
}

bool Foldable(const CommandMark& m) { return m.outputLine >= 0 && m.endLine >= 0 && m.endLine - m.outputLine >= 2; }

std::vector<FoldRange> FoldRanges(const std::vector<CommandMark>& marks, const std::set<int64_t>& folded, int64_t first,
                                  int64_t end) {
    std::vector<FoldRange> out;
    if (folded.empty()) return out;
    for (const CommandMark& m : marks) {
        if (!folded.count(m.promptLine) || !Foldable(m)) continue;
        const int64_t start = std::max(m.outputLine, first), stop = std::min(m.endLine, end);
        if (stop - start < 2) continue;
        if (!out.empty() && start < out.back().start + out.back().length) continue;  // never overlapping
        out.push_back({start, stop - start, m.promptLine});
    }
    std::sort(out.begin(), out.end(), [](const FoldRange& a, const FoldRange& b) { return a.start < b.start; });
    return out;
}

int64_t ViewLineCount(int64_t first, int64_t end, const std::vector<FoldRange>& ranges) {
    int64_t count = end - first;
    for (const FoldRange& r : ranges) count -= r.length - 1;
    return std::max<int64_t>(0, count);
}

std::vector<ViewRow> ViewRowsFrom(int64_t index, int count, int64_t first, int64_t end, const std::vector<FoldRange>& ranges) {
    std::vector<ViewRow> rows;
    if (count <= 0) return rows;
    rows.reserve(static_cast<size_t>(count));
    // Find the line (or placeholder) that row `index` is.
    int64_t pos = first, seen = 0;
    size_t r = 0;
    bool placeholder = false;
    index = std::max<int64_t>(0, index);
    for (;;) {
        const int64_t next = r < ranges.size() ? ranges[r].start : std::numeric_limits<int64_t>::max();
        const int64_t plain = next - pos;
        if (index < seen + plain) {
            pos += index - seen;
            break;
        }
        seen += plain;
        pos = next;
        if (index == seen) {
            placeholder = true;
            break;
        }
        ++seen;
        pos = ranges[r].start + ranges[r].length;
        ++r;
    }
    // Then row after row.
    while (static_cast<int>(rows.size()) < count) {
        if (placeholder) {
            rows.push_back({ranges[r].start, ranges[r].length, ranges[r].prompt});
            pos = ranges[r].start + ranges[r].length;
            ++r;
            placeholder = false;
            continue;
        }
        if (pos >= end) break;
        if (r < ranges.size() && pos == ranges[r].start) {
            placeholder = true;
            continue;
        }
        rows.push_back({pos, 0, -1});
        ++pos;
    }
    return rows;
}

int64_t ViewIndexOf(int64_t line, int64_t first, const std::vector<FoldRange>& ranges) {
    int64_t shift = 0;  // rows saved by the folds before it
    for (const FoldRange& r : ranges) {
        if (line >= r.start + r.length) shift += r.length - 1;
        else if (line >= r.start) return r.start - first - shift;  // folded: its placeholder's row
        else break;
    }
    return line - first - shift;
}

}  // namespace tn
