#include "BannerLayout.h"

#include <algorithm>

namespace tn {

bool Overlaps(const RectF& a, const RectF& b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

namespace {

float OverlapArea(const RectF& a, const RectF& b) {
    if (!Overlaps(a, b)) return 0.0f;
    return (std::min(a.right, b.right) - std::max(a.left, b.left)) * (std::min(a.bottom, b.bottom) - std::max(a.top, b.top));
}

}  // namespace

RectF PlaceBanner(const RectF& area, float width, float height, const RectF* avoid, float margin) {
    const float w = std::max(0.0f, std::min(width, area.width() - 2.0f * margin));
    const float h = std::max(0.0f, std::min(height, area.height() - 16.0f));
    const float right = area.right - margin;
    const RectF bottom{right - w, area.bottom - 8.0f - h, right, area.bottom - 8.0f};
    if (!avoid || !Overlaps(bottom, *avoid)) return bottom;
    const RectF top{right - w, area.top + 8.0f, right, area.top + 8.0f + h};
    return OverlapArea(top, *avoid) < OverlapArea(bottom, *avoid) ? top : bottom;
}

unsigned BannerDuration(size_t chars, unsigned asked) {
    const size_t readable = 2000 + 60 * std::min<size_t>(chars, 1000);
    return static_cast<unsigned>(std::min<size_t>(15000, std::max<size_t>(asked, readable)));
}

}  // namespace tn
