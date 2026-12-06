#include "SearchAll.h"

#include <algorithm>

#include "Utf.h"

namespace tn {

std::string MatchPreview(const Terminal& term, const SearchMatch& match, size_t width) {
    std::u32string line = term.LineText(match.line);
    for (char32_t& c : line)
        if (c == U'\t') c = U' ';
    size_t first = 0, last = line.size();
    while (first < last && line[first] == U' ') ++first;
    while (last > first && line[last - 1] == U' ') --last;
    const size_t col = std::clamp(static_cast<size_t>(std::max(match.col, 0)), first, last);
    // The match a third of the way in, so that what leads up to it shows as well as what follows.
    size_t start = first, end = last;
    if (end - start > width) {
        start = col > width / 3 ? std::max(first, col - width / 3) : first;
        end = std::min(last, start + width);
        if (end - start < width) start = end > width ? std::max(first, end - width) : first;
    }
    std::string out = start > first ? "..." : "";
    for (size_t i = start; i < end; ++i) AppendUtf8(out, line[i]);
    if (end < last) out += "...";
    return out;
}

std::vector<PaneHit> SearchTerminals(const std::vector<const Terminal*>& terminals, const std::u32string& query,
                                     size_t limit) {
    std::vector<PaneHit> hits;
    if (query.empty()) return hits;
    for (size_t t = 0; t < terminals.size() && hits.size() < limit; ++t) {
        if (!terminals[t]) continue;
        const std::vector<SearchMatch> matches = terminals[t]->Search(query, false);
        // Latest first; one hit for each line, at its first match.
        for (size_t i = matches.size(); i-- > 0 && hits.size() < limit;) {
            size_t j = i;
            while (j > 0 && matches[j - 1].line == matches[i].line) --j;
            PaneHit hit;
            hit.terminal = t;
            hit.match = matches[j];
            hit.count = static_cast<int>(i - j + 1);
            hit.preview = MatchPreview(*terminals[t], matches[j]);
            hits.push_back(std::move(hit));
            i = j;
        }
    }
    return hits;
}

}  // namespace tn
