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

// Consistent UI chrome colours for dark, light, and highContrast themes across the tab bar, section menus, pane
// headers, split dividers, overlays (command palette, launcher, search, history, icon packs) and status banners.
struct UiPalette {
    bool operator==(const UiPalette&) const = default;

    bool isLight = false;
    bool isHighContrast = false;

    uint32_t chromeBg = 0x14171D;
    uint32_t divider = 0x262B36;

    uint32_t barBg = 0x181C24;
    uint32_t tabActiveBg = 0x232936;
    uint32_t tabInactiveBg = 0x1E232E;
    uint32_t tabActiveText = 0xF0F4F8;
    uint32_t tabInactiveText = 0x9AA5B4;
    uint32_t tabActiveBorder = 0x000000;
    uint32_t tabInactiveBorder = 0x000000;
    float tabBorderWidth = 0.0f;
    uint32_t badgeInactiveBg = 0x566175;
    uint32_t badgeText = 0xFFFFFF;
    uint32_t switchOffTrack = 0x3A4252;
    uint32_t switchOnTrack = 0x3B82F6;
    uint32_t switchOffKnob = 0xFFFFFF;
    uint32_t switchOnKnob = 0xFFFFFF;
    uint32_t switchText = 0xC8D0DC;

    uint32_t menuBg = 0x161B24;
    uint32_t menuBorderOverride = 0;  // 0 = use section accent
    float menuBorderWidth = 1.5f;
    uint32_t menuSeparator = 0x2E3646;
    uint32_t menuSelection = 0x2563EB;
    float menuSelectionAlpha = 0.45f;
    uint32_t menuText = 0xE2E8F0;
    uint32_t menuSelectedText = 0xFFFFFF;
    uint32_t menuMutedText = 0x8892A0;
    uint32_t menuSelectedMutedText = 0xCBD5E1;

    uint32_t paneHeaderActiveBg = 0x1F2633;
    uint32_t paneHeaderInactiveBg = 0x171B24;
    uint32_t paneHeaderActiveText = 0xE2E8F0;
    uint32_t paneHeaderInactiveText = 0x8A94A6;
    uint32_t paneHeaderDivider = 0x000000;
    uint32_t paneInactiveBorder = 0x262C3A;
    uint32_t paneActiveBorderOverride = 0;  // 0 = use profile/kind colour
    float paneActiveBorderWidth = 1.5f;
    float paneInactiveBorderWidth = 1.0f;

    uint32_t overlayBg = 0x161B24;
    uint32_t overlayBorder = 0x3B82F6;
    float overlayBorderWidth = 1.5f;
    uint32_t overlayPromptText = 0xF8FAFC;
    uint32_t overlaySelection = 0x2563EB;
    float overlaySelectionAlpha = 0.45f;
    uint32_t overlayItemText = 0xE2E8F0;
    uint32_t overlaySelectedItemText = 0xFFFFFF;
    uint32_t overlayBadgeText = 0x94A3B8;
    uint32_t overlaySelectedBadgeText = 0xE2E8F0;

    uint32_t bannerBg = 0x1E293B;
    uint32_t bannerBorder = 0x38BDF8;
    float bannerBorderWidth = 0.0f;
    uint32_t bannerText = 0x38BDF8;
};

UiPalette UiPaletteFor(const std::string& theme);

// WCAG 2.1 contrast ratio between two 0xRRGGBB colours (1.0 .. 21.0).
double ContrastRatio(uint32_t rgbA, uint32_t rgbB);

}  // namespace tn
