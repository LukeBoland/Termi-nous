// Icon packs for section tabs and pane headers: built-in packs ("none", "minimal", "emoji", "nerd") plus user-defined
// and imported JSON icon packs in settings.json.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "Json.h"

namespace tn {

struct IconPack {
    std::string name;
    std::string description;
    std::map<std::string, std::string> sections;  // lowercased section name -> icon glyph/text
    std::map<std::string, std::string> kinds;     // lowercased session kind -> icon glyph/text
    std::map<std::string, std::string> profiles;  // lowercased profile name -> icon glyph/text
    std::string fallback;
};

// Built-in icon packs: "none" (default), "minimal", "emoji", "nerd".
std::vector<IconPack> BuiltinIconPacks();

// Parses a custom icon pack JSON object (or an array/object with "iconPacks" via ParseIconPacksJson).
bool ParseIconPackJson(const Json& j, IconPack& out, std::string* error = nullptr);
std::vector<IconPack> ParseIconPacksJson(const Json& j, std::string* error = nullptr);
Json IconPackToJson(const IconPack& pack);

// Merges user-defined packs over built-ins (same name replaces case-insensitively, new names append).
std::vector<IconPack> MergeIconPacks(const std::vector<IconPack>& custom);

// Finds the active icon pack by name (case-insensitive); defaults to "none" when not found.
const IconPack& ActiveIconPack(const std::string& activeName, const std::vector<IconPack>& packs);

// Resolves the icon for a tab bar section, or empty string when none applies.
std::string SectionIcon(const IconPack& pack, const std::string& sectionName);

// Resolves the icon for a pane/profile: pack.profiles -> explicitIcon -> pack.sections -> pack.kinds -> pack.fallback.
// Always empty when pack.name == "none".
std::string ProfileIcon(const IconPack& pack, const std::string& profileName, const std::string& sectionName,
                        const std::string& kind, const std::string& explicitIcon = {});

// Short sample strip of icons for display in the icon pack picker.
std::string IconPackPreview(const IconPack& pack);

}  // namespace tn
