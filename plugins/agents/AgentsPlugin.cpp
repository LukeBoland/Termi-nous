// The AI Agents plugin: a tab of the AI coding agents that run in a terminal, installed in Windows or in WSL, each
// started in a project folder chosen when it opens.
#include <algorithm>
#include <atomic>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "Agents.h"
#include "Utf.h"

#include <shlobj.h>
#include <shobjidl.h>

namespace {

using namespace tn;
using namespace tn::agents;

constexpr char kSection[] = "AI Agents";
constexpr uint32_t kSectionColor = 0x7C3AED;
constexpr char kChoose[] = "?choose";

struct Install {
    std::string profileId, name, sessionName, commandLine, kind;
    unsigned color = 0;
};

struct BrokenInstall {
    std::string id, name, path, reason;
};

std::vector<Install> g_installs;
std::vector<BrokenInstall> g_broken;
std::vector<std::string> g_recent;                       // folders agents were started in, latest first
std::map<std::string, std::vector<std::string>> g_wsl;   // distribution -> agents found there
plugin::Mailbox g_mailbox;
constexpr WPARAM kAgentsChanged = 1;  // in the mailbox: the agents found changed (0: a WSL scan finished)

// Looking in WSL, on a thread of its own: starting a distribution can take a while.
std::thread g_scanner;
std::atomic<bool> g_scanning{false}, g_stopScan{false};
HANDLE g_scanJob = nullptr;  // ends the wsl.exe processes if the plugin is unloaded meanwhile
std::map<std::string, std::vector<std::string>> g_scanned;
std::vector<std::string> g_scanProblems;

std::wstring Expand(const wchar_t* s) {
    wchar_t buf[32768];
    const DWORD n = ExpandEnvironmentStringsW(s, buf, 32768);
    return n > 0 && n <= 32768 ? std::wstring(buf) : std::wstring();
}

bool IsFile(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsFolder(const std::string& p) {
    const DWORD a = GetFileAttributesW(Utf8ToWide(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// Where installers put agents: the PATH, and the folders their installers use even when the PATH this program started
// with doesn't have them yet.
// A PATH as the registry keeps it now (an installer may have changed it since this program started), expanded.
std::wstring RegistryPath(HKEY root, const wchar_t* key) {
    DWORD size = 0;
    if (RegGetValueW(root, key, L"Path", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, nullptr, &size) !=
            ERROR_SUCCESS ||
        size == 0)
        return {};
    std::wstring raw(size / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(root, key, L"Path", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, raw.data(), &size) !=
        ERROR_SUCCESS)
        return {};
    raw.resize(wcslen(raw.c_str()));
    return Expand(raw.c_str());
}

std::vector<std::wstring> SearchFolders() {
    std::vector<std::wstring> folders;
    // The PATH this program has, then the user's and the system's as they are now: winget's portable packages (such
    // as Antigravity CLI) go on the user's PATH, which a program started before the install doesn't have.
    const std::wstring paths[] = {Expand(L"%PATH%"), RegistryPath(HKEY_CURRENT_USER, L"Environment"),
                                  RegistryPath(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment")};
    for (const std::wstring& path : paths) {
        size_t start = 0;
        while (start <= path.size()) {
            const size_t end = path.find(L';', start);
            std::wstring part = path.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
            if (!part.empty() && std::none_of(folders.begin(), folders.end(), [&](const std::wstring& f) {
                    return _wcsicmp(f.c_str(), part.c_str()) == 0;
                }))
                folders.push_back(part);
            if (end == std::wstring::npos) break;
            start = end + 1;
        }
    }
    for (const wchar_t* extra : {L"%USERPROFILE%\\.local\\bin", L"%APPDATA%\\npm", L"%USERPROFILE%\\.bun\\bin",
                                 L"%LOCALAPPDATA%\\Microsoft\\WinGet\\Links", L"%USERPROFILE%\\.cargo\\bin",
                                 L"%LOCALAPPDATA%\\agy\\bin"})  // Antigravity CLI's own installer
        folders.push_back(Expand(extra));
    return folders;
}

// How to run what was found: a program as it is, and a script such as npm's claude.cmd through cmd.
std::string CommandLineFor(const std::wstring& file) {
    const bool script = file.size() > 4 && (_wcsicmp(file.c_str() + file.size() - 4, L".cmd") == 0 ||
                                            _wcsicmp(file.c_str() + file.size() - 4, L".bat") == 0);
    const std::string quoted = "\"" + WideToUtf8(file) + "\"";
    return script ? "cmd.exe /d /s /c \"" + quoted + "\"" : quoted;
}

void ReadSettings() {
    const Json j = plugin::Setting("aiAgents");
    g_recent.clear();
    for (size_t i = 0; j["recentFolders"].isArray() && i < j["recentFolders"].size(); ++i)
        if (j["recentFolders"].at(i).isString()) g_recent.push_back(j["recentFolders"].at(i).asString());
    g_wsl.clear();
    const Json& wsl = j["wsl"];
    for (size_t i = 0; wsl.isObject() && i < wsl.objectSize(); ++i) {
        const Json& list = wsl[wsl.keyAt(i)];
        for (size_t k = 0; list.isArray() && k < list.size(); ++k)
            if (FindAgent(list.at(k).asString())) g_wsl[wsl.keyAt(i)].push_back(list.at(k).asString());
    }
}

void SaveSettings() {
    Json j = Json::MakeObject(), recent = Json::MakeArray(), wsl = Json::MakeObject();
    for (const std::string& f : g_recent) recent.push(f);
    for (const auto& [distro, ids] : g_wsl) {
        Json list = Json::MakeArray();
        for (const std::string& id : ids) list.push(id);
        wsl.set(distro, list);
    }
    j.set("recentFolders", recent);
    j.set("wsl", wsl);
    std::string error;
    if (!plugin::SaveSetting("aiAgents", j, &error)) plugin::Banner("The AI agents' settings couldn't be saved: " + error, 6000);
}

void Discover() {
    g_installs.clear();
    g_broken.clear();
    const std::vector<std::wstring> folders = SearchFolders();
    for (const Agent& a : KnownAgents()) {
        std::wstring found;
        std::string brokenPath, brokenReason;
        for (const std::wstring& folder : folders) {
            for (const wchar_t* ext : {L".exe", L".cmd", L".bat"}) {
                const std::wstring file = folder + (folder.back() == L'\\' ? L"" : L"\\") + Utf8ToWide(a.command) + ext;
                if (!IsFile(file)) continue;
                std::string bp, br;
                if (ValidateAgentCandidate(file, folder, bp, br)) {
                    found = file;
                    break;
                }
                if (brokenPath.empty()) {
                    brokenPath = std::move(bp);
                    brokenReason = std::move(br);
                }
            }
            if (!found.empty()) break;
        }
        if (!found.empty()) {
            g_installs.push_back({std::string("native:") + a.id, a.name, a.name, CommandLineFor(found), "local", a.color});
        } else if (!brokenPath.empty()) {
            g_broken.push_back({a.id, a.name, brokenPath, brokenReason});
        }
    }
    for (const auto& [distro, ids] : g_wsl) {
        for (const std::string& id : ids) {
            const Agent* a = FindAgent(id);
            if (!a) continue;
            // A login shell, so that what sets up its PATH (nvm, ~/.local/bin) has run.
            g_installs.push_back({"wsl:" + distro + ":" + id, std::string(a->name) + " (" + distro + ")",
                                  std::string(a->name) + " (" + distro + ")",
                                  "wsl.exe -d " + distro + " -- bash -lic \"exec " + a->command + "\"", "wsl", a->color});
        }
    }
}

// The WSL distributions, as Windows has them registered.
std::vector<std::string> Distros() {
    std::vector<std::string> out;
    HKEY lxss = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss", 0, KEY_READ, &lxss) != ERROR_SUCCESS)
        return out;
    wchar_t sub[256];
    for (DWORD i = 0;; ++i) {
        DWORD len = 256;
        if (RegEnumKeyExW(lxss, i, sub, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        wchar_t name[256] = {};
        DWORD size = sizeof(name);
        if (RegGetValueW(lxss, sub, L"DistributionName", RRF_RT_REG_SZ, nullptr, name, &size) != ERROR_SUCCESS) continue;
        const std::string n = WideToUtf8(name);
        if (n.rfind("docker-desktop", 0) == 0) continue;
        out.push_back(n);
    }
    RegCloseKey(lxss);
    return out;
}

void ScanWsl() {
    if (g_scanning) return;
    const std::vector<std::string> distros = Distros();
    if (distros.empty()) {
        plugin::Banner("No WSL distributions are installed.", 5000);
        return;
    }
    plugin::Banner("Looking for AI agents in " + std::to_string(distros.size()) +
                       (distros.size() == 1 ? " WSL distribution..." : " WSL distributions..."),
                   6000);
    g_scanning = true;
    g_stopScan = false;
    g_scanned.clear();
    g_scanProblems.clear();
    g_scanJob = plugin::MakeKillJob();
    g_scanner = std::thread([distros] {
        for (const std::string& d : distros) {
            if (g_stopScan) return;
            std::string output;
            const std::wstring cmd = L"wsl.exe -d " + Utf8ToWide(d) + L" -- bash -lic '" + Utf8ToWide(WslProbeCommand()) + L"'";
            if (!plugin::RunAndRead(cmd, 60000, output, g_scanJob)) {
                g_scanProblems.push_back(d);
                continue;
            }
            g_scanned[d] = ParseProbe(output);
        }
        g_mailbox.Post();
    });
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "agents");
}

// On the window's thread, when looking in WSL has finished.
void ScanFinished() {
    if (g_scanner.joinable()) g_scanner.join();
    if (g_scanJob) CloseHandle(g_scanJob);
    g_scanJob = nullptr;
    g_scanning = false;
    int found = 0;
    for (const auto& [distro, ids] : g_scanned) {
        found += static_cast<int>(ids.size());
        if (ids.empty()) g_wsl.erase(distro);
        else g_wsl[distro] = ids;
    }
    SaveSettings();
    Discover();
    std::string news = found ? "Found " + std::to_string(found) + (found == 1 ? " AI agent" : " AI agents") + " in WSL"
                             : "No AI agents were found in WSL";
    if (!g_scanProblems.empty()) news += "; " + g_scanProblems.front() + " didn't answer";
    plugin::Banner(news, 6000);
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "agents");
}

// Asks for a project folder. False if cancelled.
bool PickFolder(std::string& out) {
    std::wstring folder;
    if (!plugin::PickFolder(plugin::MainWindow(), L"Start the agent in", folder)) return false;
    out = WideToUtf8(folder);
    return true;
}

// The folder of the session in use, if an agent can start there.
std::string ActiveFolder() {
    std::string folder;
    plugin::Host()->GetActiveSession(plugin::Host()->host, &folder, [](void* context, const TnActiveSession* s) {
        const std::string kind = s->kind ? s->kind : "", cmd = s->commandLine ? s->commandLine : "";
        *static_cast<std::string*>(context) =
            WindowsFolder(s->workingDirectory ? s->workingDirectory : "", kind == "wsl" ? DistroOf(cmd) : "");
    });
    return IsFolder(folder) ? folder : std::string();
}

int Load(const TnHostApi* host, char* error, size_t errorSize) {
    plugin::Host() = host;
    if (!g_mailbox.Open(L"TermiNousAgentsPlugin", [](WPARAM what, LPARAM) {
            if (what == kAgentsChanged) plugin::Host()->ContributionsChanged(plugin::Host()->host, "agents");
            else ScanFinished();
        })) {
        plugin::CopyOut("Its window couldn't be made.", error, errorSize);
        plugin::Host() = nullptr;
        return 0;
    }
    ReadSettings();
    Discover();
    return 1;
}

int CanUnload(char* why, size_t size) {
    if (!g_scanning) return 1;
    plugin::CopyOut("It is still looking for agents in WSL. Try again when it has finished.", why, size);
    return 0;
}

void Unload() {
    g_stopScan = true;
    plugin::EndJobAndJoin(g_scanJob, g_scanner);  // ends wsl.exe, so the scan finishes at once
    g_scanning = false;
    g_mailbox.Close();
    g_installs.clear();
    g_broken.clear();
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    const TnSection s{kSection, kSectionColor, "No AI agents found"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    for (const Install& i : g_installs) {
        TnProfile p{};
        p.id = i.profileId.c_str();
        p.name = i.name.c_str();
        p.section = kSection;
        p.kind = i.kind.c_str();
        p.icon = "\xE2\x9C\xA8";
        p.color = i.color;
        p.commandLine = i.commandLine.c_str();
        p.sessionName = i.sessionName.c_str();
        p.flags = TN_PROFILE_CHOOSE_VARIANT | TN_PROFILE_VARIANT_IS_FOLDER;
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;  // null: nothing to do
    if (std::string(section) != kSection) return;
    // Looked for again each time the menu opens, so that an agent installed while Termi-nous runs shows up. A change
    // is reported a moment later, not from inside the host's building of this menu.
    std::vector<std::string> before;
    for (const Install& i : g_installs) before.push_back(i.profileId + "\n" + i.commandLine);
    Discover();
    std::vector<std::string> after;
    for (const Install& i : g_installs) after.push_back(i.profileId + "\n" + i.commandLine);
    if (after != before) g_mailbox.Post(kAgentsChanged);
    for (const BrokenInstall& b : g_broken) {
        const std::string itemId = "broken:" + b.id;
        const std::string label = b.name + " (broken install)";
        const TnMenuItem warn{itemId.c_str(), label.c_str(), "fix"};
        add(context, &warn);
    }
    const TnMenuItem item{"scanWsl", g_scanning ? "Looking for agents in WSL..." : "Look for agents in WSL", nullptr};
    add(context, &item);
}

void MenuItemChosen(const char* id) {
    if (!id) return;  // null: nothing to do
    const std::string s(id);
    if (s == "scanWsl") {
        ScanWsl();
        return;
    }
    if (s.rfind("broken:", 0) == 0) {
        const std::string agentId = s.substr(7);
        for (const BrokenInstall& b : g_broken) {
            if (b.id == agentId) {
                plugin::Banner(b.name + " cannot start: " + b.path + " — " + b.reason +
                                   ". Reinstall the agent or run its postinstall script.",
                               10000);
                return;
            }
        }
    }
}

// Where to start: the folder of the session in use, recent ones, or another.
void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!add) return;  // null: nothing to do
    const std::string here = ActiveFolder();
    std::vector<std::string> shown;
    auto offer = [&](const std::string& folder, const char* badge) {
        if (folder.empty() || std::find(shown.begin(), shown.end(), folder) != shown.end() || !IsFolder(folder)) return;
        shown.push_back(folder);
        const std::string label = "In " + folder;
        const TnMenuItem item{folder.c_str(), label.c_str(), badge};
        add(context, &item);
    };
    offer(here, "current");
    for (const std::string& f : g_recent) offer(f, "recent");
    offer(WideToUtf8(Expand(L"%USERPROFILE%")), "home");
    const TnMenuItem choose{kChoose, "Choose a folder...", nullptr};
    add(context, &choose);
}

int VariantChosen(const char*, char* variant, size_t size) {
    if (!variant) return 0;  // null: nothing to do
    std::string folder = variant;
    if (folder == kChoose && !PickFolder(folder)) return 0;
    g_recent = Remember(g_recent, folder);
    SaveSettings();
    plugin::CopyOut(folder, variant, size);
    return 1;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand scan{"scanWsl", "Look for AI Agents in WSL", nullptr};
    add(context, &scan);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "scanWsl") ScanWsl();
}

void SettingsChanged() {
    ReadSettings();
    Discover();
}

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Detected agents", std::to_string(g_installs.size())});
    for (const Install& inst : g_installs) items.push_back({"Agent: " + inst.name, inst.commandLine});
    for (const BrokenInstall& b : g_broken) items.push_back({"Broken: " + b.name, b.path + " — " + b.reason});
    items.push_back({"WSL distributions scanned", std::to_string(g_wsl.size())});
    items.push_back({"Recent project folders", std::to_string(g_recent.size())});
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"rescan", "Rescan Windows Agents"},
        {"scanWsl", "Scan WSL Agents"},
    };
    plugin::ProvideSettingsTab(
        context, provide, "AI Agents",
        "Auto-discovered terminal AI coding agents (Claude Code, Codex, Gemini, Copilot, Antigravity, Aider, etc.) in Windows and WSL.",
        "Recent folders are saved automatically when launching agents from the AI Agents tab.", items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId) return 0;
    const std::string id(actionId);
    if (id == "rescan") {
        Discover();
        if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "agents");
        return 1;
    }
    if (id == "scanWsl") { ScanWsl(); return 1; }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "agents",
    "AI Agents",
    "AI coding agents that run in a terminal (Claude Code, Codex CLI, Gemini CLI, GitHub Copilot CLI, Aider, OpenCode, "
    "Hermes, OpenClaw, Goose, OpenHands, Crush, Amp, Kimi CLI, Qwen Code and DeepSeek), installed in Windows or in WSL, each "
    "started in the project folder you choose.",
    "1.0",
    Load,
    CanUnload,
    Unload,
    Sections,
    Profiles,
    SectionMenu,
    MenuItemChosen,
    Variants,
    nullptr,
    Commands,
    RunCommand,
    nullptr,
    nullptr,
    SettingsChanged,
    VariantChosen,
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
