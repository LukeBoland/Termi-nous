#pragma once
// The terminal grid in a pane: where it goes, how many rows and columns are given to the terminal, and how many rows
// the renderer draws. Kept apart from Direct2D so that tests can check that every row given is drawn: a row given
// but not drawn is one the user can't see or scroll to, and it is the bottom one, with the prompt or an AI agent's
// input box, that goes first.

#include <functional>
#include <string>
#include <vector>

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
