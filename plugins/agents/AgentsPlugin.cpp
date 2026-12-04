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

std::vector<Install> g_installs;
std::vector<std::string> g_recent;                       // folders agents were started in, latest first
std::map<std::string, std::vector<std::string>> g_wsl;   // distribution -> agents found there
plugin::Mailbox g_mailbox;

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
std::vector<std::wstring> SearchFolders() {
    std::vector<std::wstring> folders;
    const std::wstring path = Expand(L"%PATH%");
    size_t start = 0;
    while (start <= path.size()) {
        const size_t end = path.find(L';', start);
        std::wstring part = path.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
        if (!part.empty()) folders.push_back(part);
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    for (const wchar_t* extra : {L"%USERPROFILE%\\.local\\bin", L"%APPDATA%\\npm", L"%USERPROFILE%\\.bun\\bin",
                                 L"%LOCALAPPDATA%\\Microsoft\\WinGet\\Links", L"%USERPROFILE%\\.cargo\\bin"})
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
    const std::vector<std::wstring> folders = SearchFolders();
    for (const Agent& a : KnownAgents()) {
        std::wstring found;
        for (const std::wstring& folder : folders) {
            for (const wchar_t* ext : {L".exe", L".cmd", L".bat"}) {
                const std::wstring file = folder + (folder.back() == L'\\' ? L"" : L"\\") + Utf8ToWide(a.command) + ext;
                if (IsFile(file)) {
                    found = file;
                    break;
                }
            }
            if (!found.empty()) break;
        }
        if (!found.empty())
            g_installs.push_back({std::string("native:") + a.id, a.name, a.name, CommandLineFor(found), "local", a.color});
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

// Runs a command without a window and returns what it printed, giving up after `timeoutMs`.
bool RunAndRead(const std::wstring& commandLine, DWORD timeoutMs, std::string& output) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) return false;
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = writeEnd;
    si.hStdError = nul;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = commandLine;
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
                                   nullptr, nullptr, &si, &pi);
    CloseHandle(writeEnd);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(readEnd);
        return false;
    }
    if (g_scanJob) AssignProcessToJobObject(g_scanJob, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    // Read on another thread, so that the wait can give up.
    std::thread reader([&] {
        char buf[4096];
        DWORD got = 0;
        while (ReadFile(readEnd, buf, sizeof(buf), &got, nullptr) && got > 0) output.append(buf, got);
    });
    const bool finished = WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_OBJECT_0;
    if (!finished) TerminateProcess(pi.hProcess, 1);
    reader.join();  // ends once nothing holds the pipe open
    CloseHandle(readEnd);
    CloseHandle(pi.hProcess);
    return finished;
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
    g_scanJob = CreateJobObjectW(nullptr, nullptr);
    if (g_scanJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(g_scanJob, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    }
    g_scanner = std::thread([distros] {
        for (const std::string& d : distros) {
            if (g_stopScan) return;
            std::string output;
            const std::wstring cmd = L"wsl.exe -d " + Utf8ToWide(d) + L" -- bash -lic '" + Utf8ToWide(WslProbeCommand()) + L"'";
            if (!RunAndRead(cmd, 60000, output)) {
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
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return false;
    bool chosen = false;
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"Start the agent in");
    IShellItem* item = nullptr;
    PWSTR path = nullptr;
    if (SUCCEEDED(dialog->Show(plugin::MainWindow())) && SUCCEEDED(dialog->GetResult(&item)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        out = WideToUtf8(path);
        chosen = true;
    }
    CoTaskMemFree(path);
    if (item) item->Release();
    dialog->Release();
    return chosen;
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
    if (!g_mailbox.Open(L"TermiNousAgentsPlugin", [](WPARAM, LPARAM) { ScanFinished(); })) {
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
    if (g_scanJob) CloseHandle(g_scanJob);  // ends wsl.exe, so the scan finishes at once
    g_scanJob = nullptr;
    if (g_scanner.joinable()) g_scanner.join();
    g_scanning = false;
    g_mailbox.Close();
    g_installs.clear();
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
    if (std::string(section) != kSection) return;
    const TnMenuItem item{"scanWsl", g_scanning ? "Looking for agents in WSL..." : "Look for agents in WSL", nullptr};
    add(context, &item);
}

void MenuItemChosen(const char* id) {
    if (std::string(id) == "scanWsl") ScanWsl();
}

// Where to start: the folder of the session in use, recent ones, or another.
void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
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
    if (std::string(id) == "scanWsl") ScanWsl();
}

void SettingsChanged() {
    ReadSettings();
    Discover();
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "agents",
    "AI Agents",
    "AI coding agents that run in a terminal (Claude Code, Codex CLI, Gemini CLI, GitHub Copilot CLI, Aider, OpenCode, "
    "Hermes and OpenClaw), installed in Windows or in WSL, each started in the project folder you choose.",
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
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
