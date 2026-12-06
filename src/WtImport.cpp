#include "WtImport.h"

#include <windows.h>

#include <algorithm>
#include <cctype>

#include "Utf.h"

namespace tn {

namespace {

std::string LowerTrim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    s = s.substr(start);
    std::transform(s.begin(), s.end(), s.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return s;
}

// A profile's value, else the defaults' (Windows Terminal's "profiles": {"defaults": ..., "list": [...]}).
const Json& Value(const Json& profile, const Json& defaults, const char* key) {
    const Json& own = profile[key];
    return own.isNull() ? defaults[key] : own;
}

}  // namespace

WtImport ImportWindowsTerminal(const Json& wt, const std::vector<Profile>& profiles,
                               const std::vector<ColorScheme>& schemes) {
    WtImport out;
    const Json& p = wt["profiles"];
    const Json& list = p.isArray() ? p : p["list"];
    const Json& defaults = p.isArray() ? Json() : p["defaults"];
    std::vector<std::string> names, commands;
    for (const Profile& existing : profiles) {
        names.push_back(LowerTrim(existing.name));
        if (!existing.commandLine.empty()) commands.push_back(LowerTrim(existing.commandLine));
    }
    for (size_t i = 0; list.isArray() && i < list.size(); ++i) {
        const Json& w = list.at(i);
        const std::string name = w["name"].asString();
        if (name.empty() || w["hidden"].asBool(false)) continue;
        const std::string command = Value(w, defaults, "commandline").asString();
        if (command.empty()) {
            if (w["source"].isString()) out.generated.push_back(name);
            continue;
        }
        if (std::find(names.begin(), names.end(), LowerTrim(name)) != names.end() ||
            std::find(commands.begin(), commands.end(), LowerTrim(command)) != commands.end()) {
            out.alreadyThere.push_back(name);
            continue;
        }
        Json t = Json::MakeObject();
        t.set("name", name);
        const std::string lower = LowerTrim(command);
        t.set("kind", lower.find("wsl.exe") != std::string::npos || lower.rfind("wsl ", 0) == 0 ? "wsl"
                      : lower.find("ssh.exe") != std::string::npos || lower.rfind("ssh ", 0) == 0 ? "ssh"
                                                                                                   : "local");
        t.set("commandline", command);
        if (w["guid"].isString()) t.set("guid", w["guid"].asString());
        const std::string dir = Value(w, defaults, "startingDirectory").asString();
        if (!dir.empty() && dir != "~") t.set("startingDirectory", dir);
        // A scheme, or one for light and one for dark themes: the dark one.
        const Json& scheme = Value(w, defaults, "colorScheme");
        if (scheme.isString()) t.set("colorScheme", scheme.asString());
        else if (scheme["dark"].isString()) t.set("colorScheme", scheme["dark"].asString());
        // The font: "font": {"face", "size"}, or the older fontFace and fontSize; the profile's own in either form
        // before the defaults'.
        auto faceOf = [](const Json& j) { return j["font"]["face"].isString() ? j["font"]["face"].asString() : j["fontFace"].asString(); };
        auto sizeOf = [](const Json& j) { return j["font"]["size"].isNumber() ? j["font"]["size"].asNumber(0) : j["fontSize"].asNumber(0); };
        const std::string face = !faceOf(w).empty() ? faceOf(w) : faceOf(defaults);
        const double size = sizeOf(w) > 0 ? sizeOf(w) : sizeOf(defaults);
        if (!face.empty()) t.set("fontFace", face);
        if (size > 0) t.set("fontSize", size);
        const std::string tab = w["tabColor"].asString();
        if (!tab.empty()) t.set("tabColor", tab);
        // An emoji or a letter or two is an icon here; Windows Terminal's paths to images aren't.
        const std::string icon = w["icon"].asString();
        if (!icon.empty() && DecodeUtf8(icon).size() <= 2 && icon.find_first_of("\\/.") == std::string::npos)
            t.set("icon", icon);
        out.profiles.push(t);
        names.push_back(LowerTrim(name));
        commands.push_back(lower);
    }
    static const char* kKeys[] = {"foreground", "background", "cursorColor", "selectionBackground", "black", "red",
                                  "green", "yellow", "blue", "purple", "cyan", "white", "brightBlack", "brightRed",
                                  "brightGreen", "brightYellow", "brightBlue", "brightPurple", "brightCyan",
                                  "brightWhite"};
    const Json& wtSchemes = wt["schemes"];
    for (size_t i = 0; wtSchemes.isArray() && i < wtSchemes.size(); ++i) {
        const Json& s = wtSchemes.at(i);
        const std::string name = s["name"].asString();
        if (name.empty()) continue;
        if (std::any_of(schemes.begin(), schemes.end(), [&](const ColorScheme& c) { return LowerTrim(c.name) == LowerTrim(name); })) {
            out.alreadyThere.push_back(name);
            continue;
        }
        Json t = Json::MakeObject();
        t.set("name", name);
        for (const char* key : kKeys)
            if (s[key].isString()) t.set(key, s[key].asString());
        out.schemes.push(t);
    }
    return out;
}

std::vector<std::wstring> WindowsTerminalSettingsPaths() {
    std::vector<std::wstring> paths;
    wchar_t local[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return paths;
    const std::wstring base = local;
    for (const wchar_t* tail : {L"\\Packages\\Microsoft.WindowsTerminal_8wekyb3d8bbwe\\LocalState\\settings.json",
                                L"\\Packages\\Microsoft.WindowsTerminalPreview_8wekyb3d8bbwe\\LocalState\\settings.json",
                                L"\\Microsoft\\Windows Terminal\\settings.json"}) {
        const std::wstring path = base + tail;
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) paths.push_back(path);
    }
    return paths;
}

}  // namespace tn
