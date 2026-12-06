#include "Theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace tn {

BackgroundImage BackgroundFor(const Settings& settings, const Profile& profile) {
    BackgroundImage b;
    b.path = settings.backgroundImage;
    b.opacity = settings.backgroundImageOpacity;
    b.stretch = settings.backgroundImageStretch;
    if (!profile.backgroundImage.empty()) b.path = profile.backgroundImage == "none" ? std::string() : profile.backgroundImage;
    if (profile.backgroundImageOpacity >= 0) b.opacity = profile.backgroundImageOpacity;
    if (!profile.backgroundImageStretch.empty()) b.stretch = profile.backgroundImageStretch;
    b.opacity = std::clamp(b.opacity, 0.0, 1.0);
    return b;
}

RectF BackgroundImageRect(const RectF& area, float w, float h, const std::string& stretch) {
    if (w <= 0 || h <= 0 || stretch == "stretch") return area;
    float scale = 1.0f;
    if (stretch == "uniform") scale = std::min(area.width() / w, area.height() / h);
    else if (stretch != "none") scale = std::max(area.width() / w, area.height() / h);  // fill
    const float dw = w * scale, dh = h * scale;
    const float left = area.left + (area.width() - dw) / 2.0f, top = area.top + (area.height() - dh) / 2.0f;
    return {left, top, left + dw, top + dh};
}

namespace {

const char* kPaletteNames[16] = {"black", "red", "green", "yellow", "blue", "purple", "cyan", "white",
                                 "brightBlack", "brightRed", "brightGreen", "brightYellow", "brightBlue",
                                 "brightPurple", "brightCyan", "brightWhite"};

std::string Hex(uint32_t rgb) {
    char buf[8];
    snprintf(buf, sizeof(buf), "#%06X", rgb & 0xFFFFFF);
    return buf;
}

bool LooksLikeScheme(const Json& j) {
    return j.isObject() && (j["name"].isString() || j["background"].isString() || j["foreground"].isString()) &&
           !j.has("profiles");
}

// iTerm2's property list: <key>Ansi 1 Color</key><dict><key>Red Component</key><real>0.5</real>...</dict>.
std::vector<Json> ParseItermColors(const std::string& text, const std::string& name) {
    std::vector<Json> out;
    Json scheme = Json::MakeObject();
    scheme.set("name", name);
    size_t found = 0;
    size_t at = 0;
    while ((at = text.find("<key>", at)) != std::string::npos) {
        const size_t keyEnd = text.find("</key>", at);
        if (keyEnd == std::string::npos) break;
        const std::string key = text.substr(at + 5, keyEnd - at - 5);
        at = keyEnd + 6;
        const size_t dictStart = text.find_first_not_of(" \t\r\n", at);
        if (dictStart == std::string::npos || text.compare(dictStart, 6, "<dict>") != 0) continue;
        const size_t dictEnd = text.find("</dict>", dictStart);
        if (dictEnd == std::string::npos) break;
        const std::string dict = text.substr(dictStart, dictEnd - dictStart);
        at = dictEnd + 7;
        auto component = [&](const char* which) -> int {
            const std::string marker = std::string("<key>") + which + " Component</key>";
            const size_t k = dict.find(marker);
            if (k == std::string::npos) return -1;
            const size_t open = dict.find('<', k + marker.size());  // <real> (or <integer>)
            const size_t v = open == std::string::npos ? open : dict.find('>', open);
            if (v == std::string::npos) return -1;
            const double d = std::atof(dict.c_str() + v + 1);
            return static_cast<int>(std::lround(std::clamp(d, 0.0, 1.0) * 255.0));
        };
        const int r = component("Red"), g = component("Green"), b = component("Blue");
        if (r < 0 || g < 0 || b < 0) continue;
        const std::string colour = Hex(static_cast<uint32_t>((r << 16) | (g << 8) | b));
        std::string target;
        int ansi = -1;
        if (sscanf_s(key.c_str(), "Ansi %d Color", &ansi) == 1 && ansi >= 0 && ansi < 16) target = kPaletteNames[ansi];
        else if (key == "Foreground Color") target = "foreground";
        else if (key == "Background Color") target = "background";
        else if (key == "Cursor Color") target = "cursorColor";
        else if (key == "Selection Color") target = "selectionBackground";
        if (target.empty()) continue;
        scheme.set(target, colour);
        ++found;
    }
    if (found > 0) out.push_back(scheme);
    return out;
}

}  // namespace

Json SchemeToJson(const ColorScheme& s) {
    Json j = Json::MakeObject();
    j.set("name", s.name);
    j.set("foreground", Hex(s.foreground));
    j.set("background", Hex(s.background));
    j.set("cursorColor", Hex(s.cursor));
    j.set("selectionBackground", Hex(s.selection));
    for (int i = 0; i < 16; ++i) j.set(kPaletteNames[i], Hex(s.palette[i]));
    return j;
}

std::vector<Json> ParseSchemeFile(const std::string& text, const std::string& fallbackName, std::string* error) {
    std::vector<Json> out;
    const size_t first = text.find_first_not_of(" \t\r\n\xEF\xBB\xBF");
    if (first != std::string::npos && text[first] == '<') {
        out = ParseItermColors(text, fallbackName);
        if (out.empty() && error) *error = "no colours found in the property list";
        return out;
    }
    Json root;
    std::string parseError;
    if (!Json::Parse(text, root, &parseError)) {
        if (error) *error = parseError;
        return out;
    }
    auto take = [&](const Json& j) {
        if (!LooksLikeScheme(j)) return;
        Json copy = Json::MakeObject();
        copy.set("name", j["name"].asString(fallbackName));
        static const char* kOthers[] = {"foreground", "background", "cursorColor", "selectionBackground"};
        for (const char* k : kOthers)
            if (j[k].isString()) copy.set(k, j[k].asString());
        for (const char* k : kPaletteNames)
            if (j[k].isString()) copy.set(k, j[k].asString());
        out.push_back(copy);
    };
    const Json& list = root.isArray() ? root : root["schemes"];
    if (list.isArray())
        for (size_t i = 0; i < list.size(); ++i) take(list.at(i));
    else
        take(root);
    if (out.empty() && error) *error = "no colour schemes in it";
    return out;
}

UiPalette UiPaletteFor(const std::string& theme) {
    UiPalette p;
    if (theme == "light") {
        p.isLight = true;
        p.chromeBg = 0xEAECEF;
        p.divider = 0xC8CCD0;

        p.barBg = 0xDFE3E8;
        p.tabActiveBg = 0xFFFFFF;
        p.tabInactiveBg = 0xD2D7DF;
        p.tabActiveText = 0x111827;
        p.tabInactiveText = 0x374151;
        p.tabActiveBorder = 0xCBD5E1;
        p.tabInactiveBorder = 0xC5CCD6;
        p.tabBorderWidth = 1.0f;
        p.badgeInactiveBg = 0x526071;
        p.badgeText = 0xFFFFFF;
        p.switchOffTrack = 0xB8BFCA;
        p.switchOnTrack = 0x2563EB;
        p.switchOffKnob = 0xFFFFFF;
        p.switchOnKnob = 0xFFFFFF;
        p.switchText = 0x1F2937;

        p.menuBg = 0xFFFFFF;
        p.menuBorderOverride = 0;
        p.menuBorderWidth = 1.5f;
        p.menuSeparator = 0xD2D7DF;
        p.menuSelection = 0xDBEAFE;
        p.menuSelectionAlpha = 1.0f;
        p.menuText = 0x111827;
        p.menuSelectedText = 0x0F172A;
        p.menuMutedText = 0x4B5563;
        p.menuSelectedMutedText = 0x334155;

        p.paneHeaderActiveBg = 0xE5EAF0;
        p.paneHeaderInactiveBg = 0xEEF1F5;
        p.paneHeaderActiveText = 0x111827;
        p.paneHeaderInactiveText = 0x4B5563;
        p.paneHeaderDivider = 0xCBD5E1;
        p.paneInactiveBorder = 0xC8CCD0;
        p.paneActiveBorderOverride = 0;
        p.paneActiveBorderWidth = 1.5f;
        p.paneInactiveBorderWidth = 1.0f;

        p.overlayBg = 0xFFFFFF;
        p.overlayBorder = 0x2563EB;
        p.overlayBorderWidth = 1.5f;
        p.overlayPromptText = 0x0F172A;
        p.overlaySelection = 0xDBEAFE;
        p.overlaySelectionAlpha = 1.0f;
        p.overlayItemText = 0x1E293B;
        p.overlaySelectedItemText = 0x0F172A;
        p.overlayBadgeText = 0x475569;
        p.overlaySelectedBadgeText = 0x1E3A8A;

        p.bannerBg = 0xF8FAFC;
        p.bannerBorder = 0x0284C7;
        p.bannerBorderWidth = 1.25f;
        p.bannerText = 0x0369A1;
    } else if (theme == "highContrast") {
        p.isHighContrast = true;
        p.chromeBg = 0x000000;
        p.divider = 0xFFFFFF;

        p.barBg = 0x000000;
        p.tabActiveBg = 0x000000;
        p.tabInactiveBg = 0x000000;
        p.tabActiveText = 0xFFFF00;
        p.tabInactiveText = 0xFFFFFF;
        p.tabActiveBorder = 0xFFFF00;
        p.tabInactiveBorder = 0xFFFFFF;
        p.tabBorderWidth = 1.5f;
        p.badgeInactiveBg = 0x000000;
        p.badgeText = 0xFFFFFF;
        p.switchOffTrack = 0x000000;
        p.switchOnTrack = 0xFFFF00;
        p.switchOffKnob = 0xFFFFFF;
        p.switchOnKnob = 0x000000;
        p.switchText = 0xFFFFFF;

        p.menuBg = 0x000000;
        p.menuBorderOverride = 0xFFFF00;
        p.menuBorderWidth = 2.0f;
        p.menuSeparator = 0xFFFFFF;
        p.menuSelection = 0xFFFF00;
        p.menuSelectionAlpha = 1.0f;
        p.menuText = 0xFFFFFF;
        p.menuSelectedText = 0x000000;
        p.menuMutedText = 0x00FFFF;
        p.menuSelectedMutedText = 0x000000;

        p.paneHeaderActiveBg = 0x000000;
        p.paneHeaderInactiveBg = 0x000000;
        p.paneHeaderActiveText = 0xFFFF00;
        p.paneHeaderInactiveText = 0xFFFFFF;
        p.paneHeaderDivider = 0xFFFFFF;
        p.paneInactiveBorder = 0xFFFFFF;
        p.paneActiveBorderOverride = 0xFFFF00;
        p.paneActiveBorderWidth = 2.0f;
        p.paneInactiveBorderWidth = 1.5f;

        p.overlayBg = 0x000000;
        p.overlayBorder = 0xFFFF00;
        p.overlayBorderWidth = 2.0f;
        p.overlayPromptText = 0xFFFFFF;
        p.overlaySelection = 0xFFFF00;
        p.overlaySelectionAlpha = 1.0f;
        p.overlayItemText = 0xFFFFFF;
        p.overlaySelectedItemText = 0x000000;
        p.overlayBadgeText = 0x00FFFF;
        p.overlaySelectedBadgeText = 0x000000;

        p.bannerBg = 0x000000;
        p.bannerBorder = 0xFFFF00;
        p.bannerBorderWidth = 2.0f;
        p.bannerText = 0xFFFF00;
    }
    return p;
}

double ContrastRatio(uint32_t rgbA, uint32_t rgbB) {
    auto linear = [](uint32_t c) {
        const double s = static_cast<double>(c & 0xFF) / 255.0;
        return s <= 0.03928 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
    };
    auto lum = [&](uint32_t rgb) {
        return 0.2126 * linear(rgb >> 16) + 0.7152 * linear(rgb >> 8) + 0.0722 * linear(rgb);
    };
    const double l1 = lum(rgbA);
    const double l2 = lum(rgbB);
    const double hi = std::max(l1, l2);
    const double lo = std::min(l1, l2);
    return (hi + 0.05) / (lo + 0.05);
}

}  // namespace tn
