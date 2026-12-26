// The Git Bash plugin: a Git Bash tab, sessions of Git for Windows' bash, and a way to open one as administrator.
#include <cctype>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "Utf.h"

namespace {

using namespace tn;

// Where Git for Windows is: for everyone, under Program Files (the one that can run as administrator), or for this
// user only.
struct Install {
    std::string id, name, commandLine;
    bool elevatable = false;
};
std::vector<Install> g_installs;

std::wstring Expand(const wchar_t* s) {
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = ExpandEnvironmentStringsW(s, buf, MAX_PATH * 2);
    return n > 0 && n <= MAX_PATH * 2 ? std::wstring(buf) : std::wstring();
}

bool IsFile(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

void Discover() {
    g_installs.clear();
    const std::wstring machine = Expand(L"%ProgramFiles%\\Git\\bin\\bash.exe");
    const std::wstring user = Expand(L"%LOCALAPPDATA%\\Programs\\Git\\bin\\bash.exe");
    if (IsFile(machine)) g_installs.push_back({"git-bash", "Git Bash", WideToUtf8(L"\"" + machine + L"\" --login -i"), true});
    if (IsFile(user))
        g_installs.push_back({"git-bash-user", g_installs.empty() ? "Git Bash" : "Git Bash (for this user)",
                              WideToUtf8(L"\"" + user + L"\" --login -i"), false});
}

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    Discover();
    return 1;
}

void Unload() { plugin::Host() = nullptr; }

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    const TnSection s{"Git Bash", 0xF05032, "Git for Windows is not installed"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    for (const Install& i : g_installs) {
        TnProfile p{};
        p.id = i.id.c_str();
        p.name = i.name.c_str();
        p.section = "Git Bash";
        p.kind = "local";
        p.icon = "git";
        p.color = 0xF05032;
        p.commandLine = i.commandLine.c_str();
        p.elevated = i.elevatable ? TN_ELEVATED_GIT_BASH : TN_ELEVATED_NONE;
        add(context, &p);
    }
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand admin{"admin", "New Git Bash as Administrator", "ctrl+shift+g"};
    add(context, &admin);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) != "admin" || !plugin::Host()) return;
    for (const Install& i : g_installs) {
        if (!i.elevatable) continue;
        plugin::Host()->OpenProfileElevated(plugin::Host()->host, "gitbash", i.id.c_str());
        return;
    }
    plugin::HelpBanner("Git for Windows isn't installed under Program Files, where it can run as administrator.", 5000, kHelpTrouble);
}

void SettingsChanged() { Discover(); }

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Detected Git Bash installs", std::to_string(g_installs.size())});
    for (const Install& i : g_installs) {
        items.push_back({i.name, i.commandLine + (i.elevatable ? "  (elevatable)" : "")});
    }
    // The shortcut as set under Settings > Shortcuts ("keybindings"), or the default.
    std::string keys = "ctrl+shift+g";
    const Json keybindings = plugin::Setting("keybindings");
    const Json& bound = keybindings["gitbash.admin"];
    if (bound.isString() && !bound.asString().empty() && bound.asString().size() <= 40) keys = bound.asString();
    std::string shown;
    bool startOfPart = true;
    for (char c : keys) {
        if (static_cast<unsigned char>(c) < 0x20) continue;
        shown.push_back(startOfPart ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c);
        startOfPart = c == '+';
    }
    if (keys == "none") shown = "None";
    items.push_back({"Admin shortcut", shown + " (New Git Bash as Administrator)"});
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"rescan", "Rescan Git Bash"},
    };
    plugin::ProvideSettingsTab(
        context, provide, "Git Bash",
        "Auto-discovers Git for Windows bash.exe installations under Program Files and LocalAppData.",
        "Program Files installations can also be launched elevated as Administrator.", items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId) return 0;
    if (std::string(actionId) == "rescan") {
        Discover();
        if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "gitbash");
        return 1;
    }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "gitbash",
    "Git Bash",
    "Sessions of Git for Windows' bash, in a tab of their own, including as administrator.",
    "1.0",
    Load,
    nullptr,  // can always unload: its sessions are bash's, not the plugin's
    Unload,
    Sections,
    Profiles,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    Commands,
    RunCommand,
    nullptr,
    nullptr,
    SettingsChanged,
    nullptr,  // VariantChosen
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
