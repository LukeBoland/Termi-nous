#include "Folds.h"

#include <algorithm>
#include <limits>

namespace tn {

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
