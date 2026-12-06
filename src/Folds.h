// Folding command output: which lines a folded command hides, and what a pane shows in their place. A pane's view is
// a list of rows over the lines of its scrollback and screen, in which each folded run of output is one row, a
// placeholder. Nothing here changes the terminal: folding is only in what is shown.
#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "Terminal.h"

namespace tn {

struct FoldRange {
    int64_t start = 0, length = 0;  // the lines hidden
    int64_t prompt = 0;             // the command's prompt line, which names the fold
};

struct ViewRow {
    int64_t line = 0;     // the line shown, or the first one hidden by a placeholder
    int64_t hidden = 0;   // > 0: a placeholder, for this many lines
    int64_t prompt = -1;  // a placeholder's command
};

// The output of each folded command that has finished (from its output to the next prompt), within [first, end).
// Output of fewer than two lines isn't worth folding.
std::vector<FoldRange> FoldRanges(const std::vector<CommandMark>& marks, const std::set<int64_t>& folded, int64_t first,
                                  int64_t end);

// How many rows all of [first, end) takes with those folded.
int64_t ViewLineCount(int64_t first, int64_t end, const std::vector<FoldRange>& ranges);

// `count` rows from row `index` (0 being `first`). Past the end, rows are left out.
std::vector<ViewRow> ViewRowsFrom(int64_t index, int count, int64_t first, int64_t end, const std::vector<FoldRange>& ranges);

// The row a line is on (its placeholder's, when folded).
int64_t ViewIndexOf(int64_t line, int64_t first, const std::vector<FoldRange>& ranges);

// Whether a command's output can be folded: finished, with two lines or more.
bool Foldable(const CommandMark& m);

// How long a finished command took, as "0.4 s", "42 s", "3 min 05 s" or "1 h 02 min"; "" if not known.
std::string DurationText(const CommandMark& m);
// What is known of how a finished command went: "exit 1, 3.2 s", "exit 0", "3.2 s", or "".
std::string OutcomeText(const CommandMark& m);

}  // namespace tn
