#pragma once
// The terminal grid in a pane: where it goes, how many rows and columns are given to the terminal, and how many rows
// the renderer draws. Kept apart from Direct2D so that tests can check that every row given is drawn: a row given
// but not drawn is one the user can't see or scroll to, and it is the bottom one, with the prompt or an AI agent's
// input box, that goes first.

#include <functional>
#include <string>
#include <vector>

#include "Terminal.h"
#include "Workspace.h"

namespace tn {

// A pane's header (its title strip) and the gap between panes, in device-independent pixels. The renderer's.
constexpr float kGridHeaderHeight = 24.0f;
constexpr float kGridPaneGap = 4.0f;

struct GridSize {
    int cols = 0, rows = 0;
};

// The terminal's part of a pane, `paneBounds`, below its header and inside its padding (and a scroll bar's width at
// the right). Never less than a cell each way.
RectF GridContentRect(const RectF& paneBounds, float padding, float headerHeight, float cellWidth, float cellHeight);

// The rows and columns of cells that fit in `content`: whole cells only, with at least one row and two columns (the
// fewest a pane's terminal takes).
GridSize GridForContent(const RectF& content, float cellWidth, float cellHeight);

// How many of `rows` rows, from the top of `content`, the renderer draws: those whose cells are inside it, with a
// pixel's grace for rounding.
int DrawnRows(const RectF& content, float cellHeight, int rows);

// The cursor a program draws itself, when it has hidden the terminal's: AI agents' input boxes (Claude Code, Gemini
// CLI) show it as one character in inverse video. Taken to be the only cell on the screen in inverse video with no
// inverse neighbour on its line (a highlighted word or row is a run of several); none if the real cursor is shown, or
// if there are none or several such cells. Its absolute line and column, for the renderer to draw as the real one is:
// an empty box where typing doesn't go.
bool FindDrawnCursor(const Terminal& term, int64_t& line, int& col);

// The cell to draw a program's own cursor at as an empty box, where typing doesn't go (typingHere false): the one it
// draws (FindDrawnCursor), or else where its cursor (its own or the real one) was while typing went there, if the
// program is told of the focus (mode 1004) and that is still on the same screen. While typing goes there, only
// remembers it. Nothing while the real cursor is shown (it is drawn as it is).
bool PlaceDrawnCursor(const Terminal& term, bool typingHere, DrawnCursorMemory& memory, int64_t& line, int& col);

// The font a pane is drawn in: its profile's face and size (or else the settings'), the size plus the text size zoom
// (Ctrl + and -).
struct PaneFont {
    std::string face;
    float size = 0;
};
PaneFont FontForPane(const Settings& cfg, const Profile& prof, double zoomDelta);

// A cell's size in a font, as the renderer measures it.
struct CellMetrics {
    float width = 0, height = 0;
};

// Gives each pane in `layouts` the rows and columns that fit its place, measured in the font it will be drawn in
// (each pane's own, at the zoom now, not the one last drawn): what is resized after the window, a split or the text
// size changes.
void FitPanesToLayout(const std::vector<PaneLayout>& layouts, const Settings& cfg, double zoomDelta, float headerHeight,
                      const std::function<CellMetrics(const PaneFont&)>& measure);

}  // namespace tn
