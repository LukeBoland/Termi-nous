#include "PaneGrid.h"

#include <algorithm>
#include <cmath>

namespace tn {

RectF GridContentRect(const RectF& paneBounds, float padding, float headerHeight, float cellWidth, float cellHeight) {
    const float left = paneBounds.left + padding;
    const float top = paneBounds.top + headerHeight + padding;
    return RectF{left, top, std::max(left + cellWidth, paneBounds.right - padding - 6.0f),
                 std::max(top + cellHeight, paneBounds.bottom - padding)};
}

GridSize GridForContent(const RectF& content, float cellWidth, float cellHeight) {
    GridSize g;
    g.cols = std::max(2, static_cast<int>(std::floor(content.width() / cellWidth)));
    g.rows = std::max(1, static_cast<int>(std::floor(content.height() / cellHeight)));
    return g;
}

int DrawnRows(const RectF& content, float cellHeight, int rows) {
    int drawn = 0;
    while (drawn < rows && content.top + static_cast<float>(drawn) * cellHeight + cellHeight <= content.bottom + 1.0f)
        ++drawn;
    return drawn;
}

bool FindDrawnCursor(const Terminal& term, int64_t& line, int& col) {
    if (term.cursorVisible()) return false;
    int found = 0;
    for (int row = 0; row < term.rows(); ++row) {
        const int64_t abs = term.screenTop() + row;
        const std::vector<Cell>& cells = term.GetLine(abs).cells;
        const int n = std::min(term.cols(), static_cast<int>(cells.size()));
        auto inverse = [&](int c) { return c >= 0 && c < n && (cells[static_cast<size_t>(c)].attrs & kInverse) != 0; };
        for (int c = 0; c < n; ++c) {
            if (!inverse(c) || (cells[static_cast<size_t>(c)].attrs & kWideSpacer)) continue;
            // A wide character's spacer is part of it, not a neighbour.
            const int right = (cells[static_cast<size_t>(c)].attrs & kWide) ? c + 2 : c + 1;
            if (inverse(c - 1) || inverse(right)) continue;
            if (++found > 1) return false;
            line = abs;
            col = c;
        }
    }
    return found == 1;
}

PaneFont FontForPane(const Settings& cfg, const Profile& prof, double zoomDelta) {
    PaneFont f;
    f.face = prof.fontFace.empty() ? cfg.fontFace : prof.fontFace;
    f.size = static_cast<float>((prof.fontSize > 0 ? prof.fontSize : cfg.fontSize) + zoomDelta);
    return f;
}

void FitPanesToLayout(const std::vector<PaneLayout>& layouts, const Settings& cfg, double zoomDelta, float headerHeight,
                      const std::function<CellMetrics(const PaneFont&)>& measure) {
    for (const PaneLayout& pl : layouts) {
        const CellMetrics cell = measure(FontForPane(cfg, pl.pane->profile(), zoomDelta));
        const RectF content = GridContentRect(pl.bounds, static_cast<float>(cfg.padding), headerHeight, cell.width, cell.height);
        const GridSize grid = GridForContent(content, cell.width, cell.height);
        pl.pane->SetCellSize(cell.width, cell.height);  // what images are measured against
        pl.pane->Resize(grid.cols, grid.rows);
    }
}

}  // namespace tn
