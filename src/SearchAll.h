// Finding text in every session at once: the matching lines of several terminals, each with a short preview of the
// text around the match, for a list to choose from.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "Terminal.h"

namespace tn {

struct PaneHit {
    size_t terminal = 0;  // which of the terminals searched
    SearchMatch match;    // the first match on its line
    int count = 1;        // matches on that line
    std::string preview;  // UTF-8, around the match, on one line
};

// The lines of each terminal that hold `query` (case-insensitive), one hit per line: in each terminal the latest
// first, terminals in the order given, at most `limit` in all. An empty query finds nothing.
std::vector<PaneHit> SearchTerminals(const std::vector<const Terminal*>& terminals, const std::u32string& query,
                                     size_t limit = 300);

// The line's text around a match, about `width` characters: trimmed, cut with "..." where it goes on.
std::string MatchPreview(const Terminal& term, const SearchMatch& match, size_t width = 90);

}  // namespace tn
