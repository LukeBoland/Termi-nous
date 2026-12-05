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
