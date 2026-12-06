// Looks: a picture behind each pane's text, and colour schemes taken to and from files (Windows Terminal's JSON form,
// which settings.json uses too, and iTerm2's .itermcolors).
#pragma once

#include <string>
#include <vector>

#include "Config.h"
#include "Json.h"
#include "Workspace.h"

namespace tn {

// The picture behind a pane: the profile's own, else the settings'. A profile's "none" turns it off there.
struct BackgroundImage {
    std::string path;      // as written (environment variables such as %USERPROFILE% are expanded when it is loaded)
    double opacity = 0.3;  // 0..1, over the scheme's background
    std::string stretch = "fill";  // fill (cover, cut to fit), uniform (all of it, bars beside), stretch, none (as it is)
};
BackgroundImage BackgroundFor(const Settings& settings, const Profile& profile);

// Where it goes in a pane's area, for each way of fitting it; centred. The caller clips to the area.
RectF BackgroundImageRect(const RectF& area, float imageWidth, float imageHeight, const std::string& stretch);

// A scheme as settings.json and Windows Terminal write one ("#RRGGBB" colours).
Json SchemeToJson(const ColorScheme& scheme);

// The schemes in a file: a scheme (an object with a name or colours), a list of them, a settings file with "schemes",
// or an .itermcolors property list (named `fallbackName`, the file's name, as it has none of its own). Empty, with
// `error` set, if there are none.
std::vector<Json> ParseSchemeFile(const std::string& text, const std::string& fallbackName, std::string* error = nullptr);

}  // namespace tn
