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

}  // namespace tn
