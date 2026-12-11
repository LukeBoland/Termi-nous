#include "IconPack.h"

#include <cctype>

namespace tn {

namespace {

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool SameName(const std::string& a, const std::string& b) { return LowerAscii(a) == LowerAscii(b); }

void ReadStringMap(const Json& obj, std::map<std::string, std::string>& out) {
    if (!obj.isObject()) return;
    for (size_t i = 0; i < obj.objectSize(); ++i) {
        const std::string k = LowerAscii(obj.keyAt(i));
        const std::string v = obj.valueAt(i).asString();
        if (!k.empty() && !v.empty()) out[k] = v;
    }
}

Json WriteStringMap(const std::map<std::string, std::string>& m) {
    Json obj = Json::MakeObject();
    for (const auto& [k, v] : m) obj.set(k, v);
    return obj;
}

}  // namespace

std::vector<IconPack> BuiltinIconPacks() {
    std::vector<IconPack> packs;

    IconPack none;
    none.name = "none";
    none.description = "Text labels only (default)";
    packs.push_back(std::move(none));

    IconPack minimal;
    minimal.name = "minimal";
    minimal.description = "Clean Unicode symbols (works in any font)";
    minimal.sections = {
        {"powershell", "\xE2\x9D\xAF"},        // ❯
        {"command prompt", "\xE2\x96\xB8"},    // ▸
        {"wsl", "\xE2\x97\x86"},               // ◆
        {"ssh", "\xE2\x87\x84"},               // ⇄
        {"git bash", "\xE2\x8C\x98"},          // ⌘
        {"containers", "\xE2\x97\x8E"},        // ◎
        {"cloud & vms", "\xE2\x98\x81"},       // ☁
        {"ai agents", "\xE2\x97\x88"},         // ◈
        {"rdp", "\xE2\x96\xA4"},               // ▤
        {"vnc", "\xE2\x96\xA3"},               // ▣
        {"serial", "\xE2\x8C\x81"},            // ⌁
        {"telnet", "\xE2\x8B\xAF"},            // ⋯
        {"ftp", "\xE2\x87\x85"},               // ⇅
        {"dosbox", "\xE2\x97\xA7"},            // ◧
        {"rcon", "\xE2\x97\x89"},              // ◉
        {"home assistant", "\xE2\x8C\x82"},    // ⌂
        {"custom", "\xE2\x97\x8B"},            // ○
    };
    minimal.kinds = {
        {"local", "\xE2\x96\xB8"},
        {"wsl", "\xE2\x97\x86"},
        {"ssh", "\xE2\x87\x84"},
        {"telnet", "\xE2\x8B\xAF"},
        {"serial", "\xE2\x8C\x81"},
        {"rdp", "\xE2\x96\xA4"},
        {"vnc", "\xE2\x96\xA3"},
        {"dosbox", "\xE2\x97\xA7"},
        {"ftp", "\xE2\x87\x85"},
        {"cloud", "\xE2\x98\x81"},
        {"vm", "\xE2\x96\xA3"},
        {"rcon", "\xE2\x97\x89"},
        {"homeassistant", "\xE2\x8C\x82"},
    };
    minimal.fallback = "\xE2\x96\xB8";
    packs.push_back(std::move(minimal));

    IconPack emoji;
    emoji.name = "emoji";
    emoji.description = "Colour emoji icons (Segoe UI Emoji)";
    emoji.sections = {
        {"powershell", "\xE2\x9A\xA1"},              // ⚡
        {"command prompt", "\xF0\x9F\x92\xBB"},      // 💻
        {"wsl", "\xF0\x9F\x90\xA7"},                 // 🐧
        {"ssh", "\xF0\x9F\x94\x90"},                 // 🔐
        {"git bash", "\xF0\x9F\x8C\xBF"},            // 🌿
        {"containers", "\xF0\x9F\x90\xB3"},          // 🐳
        {"cloud & vms", "\xE2\x98\x81"},             // ☁
        {"ai agents", "\xF0\x9F\xA4\x96"},           // 🤖
        {"rdp", "\xF0\x9F\x96\xA5"},                 // 🖥
        {"vnc", "\xF0\x9F\x93\xBA"},                 // 📺
        {"serial", "\xF0\x9F\x94\x8C"},              // 🔌
        {"telnet", "\xF0\x9F\x93\xA1"},              // 📡
        {"ftp", "\xF0\x9F\x93\x82"},                 // 📂
        {"dosbox", "\xF0\x9F\x8E\xAE"},              // 🎮
        {"rcon", "\xF0\x9F\x8E\xAE"},                // 🎮
        {"home assistant", "\xF0\x9F\x8F\xA0"},      // 🏠
        {"custom", "\xE2\x9A\x99"},                  // ⚙
    };
    emoji.kinds = {
        {"local", "\xF0\x9F\x92\xBB"},
        {"wsl", "\xF0\x9F\x90\xA7"},
        {"ssh", "\xF0\x9F\x94\x90"},
        {"telnet", "\xF0\x9F\x93\xA1"},
        {"serial", "\xF0\x9F\x94\x8C"},
        {"rdp", "\xF0\x9F\x96\xA5"},
        {"vnc", "\xF0\x9F\x93\xBA"},
        {"dosbox", "\xF0\x9F\x8E\xAE"},
        {"ftp", "\xF0\x9F\x93\x82"},
        {"cloud", "\xE2\x98\x81"},
        {"vm", "\xF0\x9F\x96\xA5"},
        {"rcon", "\xF0\x9F\x8E\xAE"},
        {"homeassistant", "\xF0\x9F\x8F\xA0"},
    };
    emoji.fallback = "\xF0\x9F\x92\xBB";
    packs.push_back(std::move(emoji));

    IconPack nerd;
    nerd.name = "nerd";
    nerd.description = "Nerd Font glyphs (for Cascadia Code NF, JetBrainsMono NF...)";
    nerd.sections = {
        {"powershell", "\xEE\xAF\x87"},       // U+EBC7
        {"command prompt", "\xEE\xAA\x85"},   // U+EA85
        {"wsl", "\xEF\x8C\x9B"},              // U+F31B
        {"ssh", "\xEF\x92\x89"},              // U+F489
        {"git bash", "\xEF\x87\x93"},         // U+F1D3
        {"containers", "\xEF\x8C\x88"},       // U+F308
        {"cloud & vms", "\xEF\x83\x82"},      // U+F0C2
        {"ai agents", "\xEE\xB8\x8D"},        // U+EE0D
        {"rdp", "\xEF\x84\x88"},              // U+F108
        {"vnc", "\xEF\x89\xAC"},              // U+F26C
        {"serial", "\xEF\x87\xA6"},           // U+F1E6
        {"telnet", "\xEF\x83\xAC"},           // U+F0EC
        {"ftp", "\xEF\x81\xBB"},              // U+F07B
        {"dosbox", "\xEF\x84\x9B"},           // U+F11B
        {"custom", "\xEF\x84\xA0"},           // U+F120
    };
    nerd.kinds = {
        {"local", "\xEE\xAA\x85"},
        {"wsl", "\xEF\x8C\x9B"},
        {"ssh", "\xEF\x92\x89"},
        {"telnet", "\xEF\x83\xAC"},
        {"serial", "\xEF\x87\xA6"},
        {"rdp", "\xEF\x84\x88"},
        {"vnc", "\xEF\x89\xAC"},
        {"dosbox", "\xEF\x84\x9B"},
        {"ftp", "\xEF\x81\xBB"},
        {"cloud", "\xEF\x83\x82"},
        {"vm", "\xEF\x84\x88"},
    };
    nerd.fallback = "\xEE\xAA\x85";
    packs.push_back(std::move(nerd));

    return packs;
}

bool ParseIconPackJson(const Json& j, IconPack& out, std::string* error) {
    out = {};
    if (!j.isObject()) {
        if (error) *error = "An icon pack must be a JSON object.";
        return false;
    }
    out.name = j["name"].asString();
    if (out.name.empty()) {
        if (error) *error = "An icon pack must have a \"name\".";
        return false;
    }
    out.description = j["description"].asString();
    ReadStringMap(j["sections"], out.sections);
    ReadStringMap(j["kinds"], out.kinds);
    ReadStringMap(j["profiles"], out.profiles);
    out.fallback = j["fallback"].asString();
    if (!SameName(out.name, "none") && out.sections.empty() && out.kinds.empty() && out.profiles.empty() &&
        out.fallback.empty()) {
        if (error) *error = "Icon pack \"" + out.name + "\" defines no icons.";
        return false;
    }
    return true;
}

std::vector<IconPack> ParseIconPacksJson(const Json& j, std::string* error) {
    std::vector<IconPack> out;
    if (j.isArray()) {
        for (size_t i = 0; i < j.size(); ++i) {
            IconPack p;
            if (ParseIconPackJson(j.at(i), p, error)) out.push_back(std::move(p));
        }
    } else if (j.isObject() && j.has("iconPacks") && j["iconPacks"].isArray()) {
        return ParseIconPacksJson(j["iconPacks"], error);
    } else if (j.isObject()) {
        IconPack p;
        if (ParseIconPackJson(j, p, error)) out.push_back(std::move(p));
    } else if (error) {
        *error = "Icon pack file must be a JSON object or array.";
    }
    return out;
}

Json IconPackToJson(const IconPack& pack) {
    Json j = Json::MakeObject();
    j.set("name", pack.name);
    if (!pack.description.empty()) j.set("description", pack.description);
    if (!pack.sections.empty()) j.set("sections", WriteStringMap(pack.sections));
    if (!pack.kinds.empty()) j.set("kinds", WriteStringMap(pack.kinds));
    if (!pack.profiles.empty()) j.set("profiles", WriteStringMap(pack.profiles));
    if (!pack.fallback.empty()) j.set("fallback", pack.fallback);
    return j;
}

std::vector<IconPack> MergeIconPacks(const std::vector<IconPack>& custom) {
    std::vector<IconPack> all = BuiltinIconPacks();
    for (const IconPack& p : custom) {
        if (p.name.empty()) continue;
        bool replaced = false;
        for (IconPack& existing : all) {
            if (SameName(existing.name, p.name)) {
                existing = p;
                replaced = true;
                break;
            }
        }
        if (!replaced) all.push_back(p);
    }
    return all;
}

const IconPack& ActiveIconPack(const std::string& activeName, const std::vector<IconPack>& packs) {
    static const IconPack kEmpty{"none", "Text labels only", {}, {}, {}, ""};
    if (!activeName.empty()) {
        for (const IconPack& p : packs)
            if (SameName(p.name, activeName)) return p;
    }
    for (const IconPack& p : packs)
        if (SameName(p.name, "none")) return p;
    return packs.empty() ? kEmpty : packs.front();
}

std::string SectionIcon(const IconPack& pack, const std::string& sectionName) {
    if (SameName(pack.name, "none")) return {};
    const auto it = pack.sections.find(LowerAscii(sectionName));
    if (it != pack.sections.end()) return it->second;
    return pack.fallback;
}

std::string ProfileIcon(const IconPack& pack, const std::string& profileName, const std::string& sectionName,
                        const std::string& kind, const std::string& explicitIcon) {
    if (SameName(pack.name, "none")) return {};
    if (!profileName.empty()) {
        const auto it = pack.profiles.find(LowerAscii(profileName));
        if (it != pack.profiles.end()) return it->second;
    }
    if (!explicitIcon.empty()) return explicitIcon;
    if (!sectionName.empty()) {
        const auto it = pack.sections.find(LowerAscii(sectionName));
        if (it != pack.sections.end()) return it->second;
    }
    if (!kind.empty()) {
        const auto it = pack.kinds.find(LowerAscii(kind));
        if (it != pack.kinds.end()) return it->second;
    }
    return pack.fallback;
}

std::string IconPackPreview(const IconPack& pack) {
    if (SameName(pack.name, "none")) return "No icons";
    std::string preview;
    for (const char* sec : {"powershell", "command prompt", "wsl", "ssh", "containers"}) {
        const auto it = pack.sections.find(sec);
        if (it == pack.sections.end()) continue;
        if (!preview.empty()) preview += " ";
        preview += it->second;
    }
    if (!preview.empty()) return preview;
    for (const auto& [k, v] : pack.sections) {
        if (!preview.empty()) preview += " ";
        preview += v;
        if (preview.size() > 24) break;
    }
    return preview.empty() ? pack.fallback : preview;
}

}  // namespace tn
