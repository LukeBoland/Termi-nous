// Comparing two panes: their text as lines (rows the terminal wrapped joined again), a line diff of them, and that
// diff as text for a terminal, coloured, with a few lines of context around each change.
#pragma once

#include <ctime>
#include <string>
#include <vector>

#include "Terminal.h"

namespace tn {

// Scrollback and screen, a line each as written (wrapped rows joined), trailing blank lines left out.
std::vector<std::u32string> LogicalLines(const Terminal& term);
// The same as UTF-8 text for a file, lines ending in \r\n.
std::string SessionText(const Terminal& term);
// The name a saved session is offered: <tab name>_<section>_<YYYY-MM-DD>_<HH-MM-SS>.txt, at `when` (the moment
// saving was asked for). Windows allows no colons in names, so the time's are hyphens; other characters it
// doesn't allow become hyphens too, and each part is kept to 60 characters. An empty section is left out.
std::string SessionFileName(const std::string& tabName, const std::string& section, const std::tm& when);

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

// For a pane: a heading (`heading`, then a line naming each), a summary, then each change in a hunk
// ("@@ -12,4 +12,5 @@") with `context` lines around it; red for the first's, green for the second's. Lines end in \r\n.
std::string RenderDiff(const std::vector<DiffLine>& diff, const std::string& nameA, const std::string& nameB,
                       size_t context = 3, const std::string& heading = "Comparing two panes");

// Selected text as lines, split at CR LF or LF; a line break at the end makes no empty line after it.
std::vector<std::u32string> SplitLines(const std::u32string& text);

// The selections of several panes, to copy at once: each under a line naming its pane ("--- name ---"), a blank line
// between them; one alone is copied as it is. Lines end in CR LF.
struct NamedText {
    std::string name;
    std::u32string text;
};
std::u32string CombineSelections(const std::vector<NamedText>& selections);

}  // namespace tn
