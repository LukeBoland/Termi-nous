#include "MoreSettings.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace tn {

namespace {
using Kind = MoreSetting::Kind;
constexpr const char* kOn = "On";
constexpr const char* kOff = "Off";
}  // namespace

bool IsOnAnotherPage(const std::string& key) {
    static const std::set<std::string> keys = {
        "sectionOrder", "hiddenSections", "tabBarAutoHide", "tabBarMonitor", "checkForUpdates", "lastUpdateCheck",  // General
        "keybindings", "globalHotkey", "settingsHotkey", "tabSwitchFKeys", "tabSwitchModifier",                      // Shortcuts
        "disabledPlugins"};                                                                                          // Plugins
    return keys.count(key) > 0 || key.rfind('$', 0) == 0;  // "$schemaNote" is a note for who reads the file
}

std::vector<MoreSetting> MoreSettings(const Json& root, const Settings& settings) {
    const Settings usual;
    const Json fresh = DefaultSettingsJson();
    std::vector<MoreSetting> out;
    const auto add = [&](const char* key, const char* label, Kind kind, Json def, const char* help) -> MoreSetting& {
        MoreSetting s;
        s.key = key;
        s.label = label;
        s.kind = kind;
        s.usual = std::move(def);
        s.help = help;
        s.value = root[key];
        if (kind == Kind::OnOff) s.choices = {kOn, kOff};
        out.push_back(std::move(s));
        return out.back();
    };
    const auto choice = [&](const char* key, const char* label, const std::string& def, std::vector<std::string> choices, const char* help) {
        MoreSetting& s = add(key, label, Kind::Choice, def, help);
        s.choices = std::move(choices);
        // One that isn't there now, such as a profile of a plugin that isn't loaded, or a profile's id, stays as it is.
        if (const std::string is = s.value.asString(); !is.empty() && std::find(s.choices.begin(), s.choices.end(), is) == s.choices.end())
            s.choices.push_back(is);
    };
    const auto number = [&](const char* key, const char* label, double def, double least, double most, const char* help, Kind kind = Kind::Number) {
        MoreSetting& s = add(key, label, kind, def, help);
        s.least = least;
        s.most = most;
    };

    std::vector<std::string> profiles, icons;
    for (const Profile& p : settings.profiles)
        if (!p.hidden && std::find(profiles.begin(), profiles.end(), p.name) == profiles.end()) profiles.push_back(p.name);
    for (const char* name : {"none", "minimal", "emoji", "nerd"}) icons.push_back(name);
    for (const IconPack& p : settings.iconPacks)
        if (std::find(icons.begin(), icons.end(), p.name) == icons.end()) icons.push_back(p.name);

    choice("defaultProfile", "Default profile", "Windows PowerShell", profiles, "What a new session runs.");
    add("restoreSession", "Bring back tabs on start", Kind::OnOff, usual.restoreSession, "Open the tabs that were open when Termi-nous last closed.");
    add("notifications", "Notifications", Kind::OnOff, usual.notifications, "Tell you when a session ends in the background.");
    add("agentAccess", "AI agent access", Kind::OnOff, usual.agentAccess, "Let AI agents on this PC ask to control Termi-nous. Each needs a code that only you are shown.");
    choice("theme", "Theme", usual.theme, {"dark", "light", "highContrast"}, "The colours of Termi-nous's own windows. A session's come from its colour scheme.");
    add("fontFace", "Font", Kind::Text, usual.fontFace, "The terminal's font.");
    number("fontSize", "Font size", usual.fontSize, 6, 72, "From 6 to 72.");
    number("padding", "Padding", usual.padding, 0, 100, "The space around the text, from 0 to 100.");
    add("cursorBlink", "Blinking cursor", Kind::OnOff, usual.cursorBlink, "");
    choice("iconPack", "Icon pack", usual.iconPack, icons, "The icons on tabs and panes.");
    choice("backdrop", "Window backdrop", usual.backdrop, {"none", "mica", "acrylic"}, "What shows through the window.");
    number("opacity", "Window opacity", usual.opacity, 0.2, 1, "From 0.2 to 1, which is solid.");
    add("backgroundImage", "Background picture", Kind::Text, "", "The path of a picture behind every pane's text. Empty for none.");
    number("backgroundImageOpacity", "Background picture opacity", usual.backgroundImageOpacity, 0, 1, "From 0 to 1.");
    choice("backgroundImageStretch", "Background picture fit", usual.backgroundImageStretch, {"fill", "uniform", "stretch", "none"},
           "fill covers the pane and is cut to fit, uniform shows all of it, stretch changes its shape, none keeps its size.");
    number("panelWidthPercent", "Panel width (%)", usual.panelWidthPercent, 20, 100, "Of its monitor, from 20 to 100.");
    number("panelHeightPercent", "Panel height (%)", usual.panelHeightPercent, 15, 100, "Of its monitor, from 15 to 100.");
    number("scrollback", "Scrollback lines", usual.scrollback, 0, 1000000, "Lines kept for each new pane, from 0 to 1000000.", Kind::WholeNumber);
    add("copyOnSelect", "Copy on select", Kind::OnOff, usual.copyOnSelect, "Copy text as soon as it is selected.");
    add("pasteWarnings", "Warn before risky pastes", Kind::OnOff, usual.pasteWarnings, "");
    add("clipboardHistory", "Clipboard history", Kind::OnOff, usual.clipboardHistory, "Remember what is copied, until Termi-nous closes.");
    add("shellIntegration", "Shell integration", Kind::OnOff, usual.shellIntegration, "Mark prompts, commands and the folder in new PowerShell and Command Prompt sessions.");
    add("editorCommand", "Editor command", Kind::Text, usual.editorCommand, "Opens files that are clicked. {path} and {line} stand for the file and the line.");
    add("logDirectory", "Log folder", Kind::Text, "", "Where recordings and the audit log go. Empty for Termi-nous Logs in Documents.");
    add("auditLogging", "Audit log", Kind::OnOff, usual.auditLogging, "Write when sessions start and end, and their commands with secrets taken out, to audit.jsonl.");
    add("sshDirectory", "SSH folder", Kind::Text, "%USERPROFILE%\\.ssh", "The folder of keys and known_hosts that SSH Keys and Known Hosts shows.");
    add("webConsolesAcceptLocalNetworkCertificates", "Web Consoles: accept local certificates", Kind::OnOff, true,
        "Accept untrusted certificates from computers on the local network.");

    const Json list = Json::MakeArray(), object = Json::MakeObject();
    add("profiles", "Profiles", Kind::List, list, "Your own profiles, as JSON.");
    add("defaults", "Defaults for profiles", Kind::Object, fresh["defaults"], "What all your profiles share unless they say otherwise, as JSON.");
    add("schemes", "Colour schemes", Kind::List, list, "Your own colour schemes, as JSON.");
    add("iconPacks", "Icon packs", Kind::List, list, "Your own icon packs, as JSON.");
    add("triggers", "Triggers", Kind::List, fresh["triggers"], "Regular expressions to highlight or be told about, as JSON.");
    add("commands", "Palette commands", Kind::List, fresh["commands"], "Commands to list in the palette, as JSON.");
    add("connectionBooks", "Connection books", Kind::List, list, "Shared connection book files, read on start, as JSON.");
    add("settingsRepository", "Settings repository", Kind::Object, object, "The git repository the settings are uploaded to, as JSON. Upload Settings in the command palette has a window for it.");
    // The plugins', which their own windows write.
    constexpr const char* kTheirs = "A plugin's settings, as JSON. The plugin's own page and windows are the usual way to change them.";
    add("hostLookup", "Hosts of every plugin", Kind::List, list, "The host lookup list, as JSON. All Hosts in the command palette is the usual way to change it.");
    for (const auto& [key, label] : {std::pair{"tunnels", "SSH tunnels"}, {"serialPorts", "Serial ports"}}) add(key, label, Kind::List, list, kTheirs);
    for (const auto& [key, label] : {std::pair{"aiAgents", "AI Agents"}, {"assistant", "AI Assistant"}, {"cloud", "Cloud & VMs"}, {"dosbox", "DOSBox"},
                                     {"everything", "Find Files: Everything"}, {"fileTransfers", "File transfers"}, {"passwordManagers", "Password managers"},
                                     {"python", "Python"}, {"tftp", "TFTP server"}})
        add(key, label, Kind::Any, object, kTheirs);
    for (size_t i = 0; i < root.objectSize(); ++i) {
        const std::string& key = root.keyAt(i);
        if (IsOnAnotherPage(key) || std::any_of(out.begin(), out.end(), [&](const MoreSetting& s) { return s.key == key; })) continue;
        add(key.c_str(), key.c_str(), Kind::Any, Json(), kTheirs);
    }
    return out;
}

std::string MoreSettingText(const MoreSetting& s) {
    const Json& v = s.value.isNull() ? s.usual : s.value;
    if (s.kind == Kind::OnOff) return v.asBool(s.usual.asBool()) ? kOn : kOff;
    if (s.isJson()) return v.isNull() ? std::string() : v.Dump(2);
    return v.isString() ? v.asString() : v.Dump(-1);
}

std::string MoreSettingSummary(const MoreSetting& s, const std::string& text) {
    if (!s.isJson()) return text;
    Json v;
    if (!Json::Parse(text, v)) return "(not valid JSON)";
    if (!v.isArray() && !v.isObject()) return v.isBool() ? (v.asBool() ? kOn : kOff) : v.isNumber() ? v.Dump(-1) : "(set)";
    return v.size() == 0 ? "None" : std::to_string(v.size()) + (v.isArray() ? v.size() == 1 ? " entry" : " entries" : v.size() == 1 ? " value" : " values");
}

bool ParseMoreSetting(const MoreSetting& s, const std::string& text, Json& value, std::string& error) {
    if (s.kind == Kind::OnOff) {
        value = text == kOn;
        return true;
    }
    if (s.kind == Kind::Choice || s.kind == Kind::Text) {
        value = text;
        return true;
    }
    std::string why;
    const bool parsed = Json::Parse(text, value, &why);
    if (!s.isJson()) {
        const double n = value.asNumber(NAN);
        if (parsed && n >= s.least && n <= s.most && (s.kind != Kind::WholeNumber || n == std::floor(n))) return true;
        error = std::string("Write a ") + (s.kind == Kind::WholeNumber ? "whole " : "") + "number from " + Json(s.least).Dump(-1) + " to " + Json(s.most).Dump(-1) + ".";
        return false;
    }
    if (!parsed) {
        error = "This isn't valid JSON: " + why;
        return false;
    }
    // What reads it expects the kind it was.
    const Json& before = s.value.isNull() ? s.usual : s.value;
    const Json::Type want = s.kind == Kind::List ? Json::Type::Array : s.kind == Kind::Object ? Json::Type::Object : before.type();
    if (value.type() == want) return true;
    error = want == Json::Type::Array ? "This has to be a list, in [ and ]." : want == Json::Type::Object ? "This has to be an object, in { and }." : "This has to be the same kind of value as before.";
    return false;
}

}  // namespace tn
