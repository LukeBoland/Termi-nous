#pragma once
// Where the floating status message goes, and for how long: out of the way of what the user is reading and typing.

#include <cstddef>

#include "Workspace.h"

namespace tn {

// The message's box, `width` by `height`, in `area` (the terminals' part of the window, without a side panel): at
// the bottom right, unless that would cover `avoid` (the line being typed on, where the cursor is), then at the top
// right. Where both would, the one that covers less of it. Narrowed to fit `area`.
RectF PlaceBanner(const RectF& area, float width, float height, const RectF* avoid, float margin = 12.0f);

// How long a message of `chars` characters stays: at least what was asked, and long enough to read (2 seconds and
// 60 ms a character), up to 15 seconds.
unsigned BannerDuration(size_t chars, unsigned asked);

// Whether two boxes overlap.
bool Overlaps(const RectF& a, const RectF& b);

// The host's clock, `width` by `height`, at the top right of a pane's terminal area `content`, `margin` in from its
// edges. An empty box (all zero) if it doesn't fit, or `content` is too small to have room for it beside the text.
RectF PlaceHostClock(const RectF& content, float width, float height, float margin = 6.0f);

// How far the point is from the box: 0 inside it or on its edge.
float DistanceToRect(const RectF& r, float x, float y);

// Whether the host's clock at `clock` is hidden: the mouse (`mouseX`, `mouseY`; negative when it isn't over the
// window) is within `within` of it, so that the text under it can be read.
bool HostClockHidden(const RectF& clock, float mouseX, float mouseY, float within = 100.0f);

}  // namespace tn
