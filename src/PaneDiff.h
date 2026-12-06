// Comparing two panes: their text as lines (rows the terminal wrapped joined again), a line diff of them, and that
// diff as text for a terminal, coloured, with a few lines of context around each change.
#pragma once

#include <string>
#include <vector>

#include "Terminal.h"

namespace tn {

// Scrollback and screen, a line each as written (wrapped rows joined), trailing blank lines left out.
std::vector<std::u32string> LogicalLines(const Terminal& term);
// The same as UTF-8 text for a file, lines ending in \r\n.
std::string SessionText(const Terminal& term);

struct DiffLine {
    char op = ' ';      // ' ' in both, '-' only in the first, '+' only in the second
    size_t a = 0, b = 0;  // its line number in each (0-based; the next one's where it isn't in that one)
    std::u32string text;
};

// The shortest edit (Myers); past `maxEdits` changes, the rest of the middle is taken as all changed, which keeps
// time and memory down for two panes with nothing in common.
std::vector<DiffLine> DiffLines(const std::vector<std::u32string>& a, const std::vector<std::u32string>& b,
                                size_t maxEdits = 2000);

struct DiffCounts {
    size_t removed = 0, added = 0, same = 0;
};
DiffCounts CountDiff(const std::vector<DiffLine>& diff);

// For a pane: a heading naming both, a summary, then each change in a hunk ("@@ -12,4 +12,5 @@") with `context` lines
// around it; red for the first's, green for the second's. Lines end in \r\n.
std::string RenderDiff(const std::vector<DiffLine>& diff, const std::string& nameA, const std::string& nameB,
                       size_t context = 3);

}  // namespace tn
