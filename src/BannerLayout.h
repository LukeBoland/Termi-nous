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

}  // namespace tn
