#include "BannerLayout.h"

#include <algorithm>
#include <cmath>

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

RectF PlaceHostClock(const RectF& content, float width, float height, float margin) {
    // Not when it would take more than half the width, or there is no room for it and a line under it.
    if (!(width > 0.0f) || !(height > 0.0f) || !(margin >= 0.0f) || width + 2.0f * margin > content.width() * 0.5f ||
        height + 2.0f * margin > content.height() * 0.5f)
        return {};
    const float right = content.right - margin, top = content.top + margin;
    return {right - width, top, right, top + height};
}

float DistanceToRect(const RectF& r, float x, float y) {
    const float dx = x < r.left ? r.left - x : x > r.right ? x - r.right : 0.0f;
    const float dy = y < r.top ? r.top - y : y > r.bottom ? y - r.bottom : 0.0f;
    return std::sqrt(dx * dx + dy * dy);
}

bool HostClockHidden(const RectF& clock, float mouseX, float mouseY, float within) {
    // Not when the mouse isn't over the window (negative, or not a number), or there is no clock.
    if (!(mouseX >= 0.0f) || !(mouseY >= 0.0f) || !(clock.width() > 0.0f)) return false;
    return DistanceToRect(clock, mouseX, mouseY) <= within;
}

}  // namespace tn
