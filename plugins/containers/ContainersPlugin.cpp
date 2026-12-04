// The Containers plugin: a tab of the running Docker and Podman containers, each opening a shell inside it.
#include <atomic>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "Containers.h"
#include "Utf.h"

namespace {

using namespace tn;
using namespace tn::containers;

constexpr char kSection[] = "Containers";
constexpr ULONGLONG kRefreshAfterMs = 5000;  // opening the menu looks again, at most this often

struct Engine {
    std::string id, name;
    std::wstring exe;
    uint32_t color;
};

struct Found {
    bool answered = false;  // the engine replied; if not, it isn't running
    std::vector<Container> containers;
    bool operator==(const Found&) const = default;
};

struct Shown {
    std::string profileId, name, commandLine;
    uint32_t color;
};

std::vector<Engine> g_engines;
std::map<std::string, Found> g_found;  // by engine id
std::vector<Shown> g_shown;
bool g_looked = false;  // the first look has finished

std::thread g_worker;
std::atomic<bool> g_busy{false};
HANDLE g_job = nullptr;
std::map<std::string, Found> g_result;
ULONGLONG g_lastLook = 0;
plugin::Mailbox g_mailbox;

std::wstring Expand(const wchar_t* s) {
    wchar_t buf[32768];
    const DWORD n = ExpandEnvironmentStringsW(s, buf, 32768);
    return n > 0 && n <= 32768 ? std::wstring(buf) : std::wstring();
}

bool IsFile(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// The program on the PATH, or where its installer puts it.
std::wstring FindProgram(const wchar_t* name, std::initializer_list<const wchar_t*> usual) {
    wchar_t found[MAX_PATH];
    if (SearchPathW(nullptr, name, L".exe", MAX_PATH, found, nullptr)) return found;
    for (const wchar_t* u : usual) {
        const std::wstring p = Expand(u);
        if (IsFile(p)) return p;
    }
    return {};
}

void FindEngines() {
    g_engines.clear();
    const std::wstring docker = FindProgram(L"docker", {L"%ProgramFiles%\\Docker\\Docker\\resources\\bin\\docker.exe"});
    if (!docker.empty()) g_engines.push_back({"docker", "Docker", docker, 0x2496ED});
    const std::wstring podman = FindProgram(L"podman", {L"%ProgramFiles%\\RedHat\\Podman\\podman.exe"});
    if (!podman.empty()) g_engines.push_back({"podman", "Podman", podman, 0x892CA0});
}

void MakeShown() {
    g_shown.clear();
    for (const Engine& e : g_engines) {
        const auto it = g_found.find(e.id);
        if (it == g_found.end()) continue;
        for (const Container& c : it->second.containers) {
            // Both engines' containers in one list: the engine's name tells apart two of the same name.
            const bool both = g_found.size() > 1;
            g_shown.push_back({e.id + ":" + c.name, both ? c.name + " (" + e.name + ")" : c.name,
                               ShellCommandLine(WideToUtf8(e.exe), c.name), e.color});
        }
    }
}

// Asks each engine what is running, on a thread of its own: an engine that is starting up can be slow to answer.
void Look() {
    if (g_busy || g_engines.empty()) return;
    g_busy = true;
    g_lastLook = GetTickCount64();
    g_job = plugin::MakeKillJob();
    g_worker = std::thread([engines = g_engines] {
        std::map<std::string, Found> result;
        for (const Engine& e : engines) {
            std::string output;
            unsigned long code = 1;
            const std::wstring cmd = L"\"" + e.exe + L"\" ps --no-trunc --format \"" + Utf8ToWide(PsFormat()) + L"\"";
            Found f;
            if (plugin::RunAndRead(cmd, 15000, output, g_job, &code) && code == 0) {
                f.answered = true;
                f.containers = ParsePs(output);
            }
            result[e.id] = f;
        }
        g_result = std::move(result);
        g_mailbox.Post();
    });
}

void Looked() {
    if (g_worker.joinable()) g_worker.join();
    if (g_job) CloseHandle(g_job);
    g_job = nullptr;
    g_busy = false;
    g_lastLook = GetTickCount64();  // from when it finished, so that showing the result doesn't look again at once
    const bool first = !g_looked;
    g_looked = true;
    if (g_result == g_found && !first) {
        plugin::Host()->ContributionsChanged(plugin::Host()->host, "containers");  // for the menu's "Looking..." row
        return;
    }
    g_found = std::move(g_result);
    MakeShown();
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "containers");
}

int Load(const TnHostApi* host, char* error, size_t errorSize) {
    plugin::Host() = host;
    if (!g_mailbox.Open(L"TermiNousContainersPlugin", [](WPARAM, LPARAM) { Looked(); })) {
        plugin::CopyOut("Its window couldn't be made.", error, errorSize);
        plugin::Host() = nullptr;
        return 0;
    }
    FindEngines();
    Look();
    return 1;
}

void Unload() {
    if (g_job) CloseHandle(g_job);  // ends a slow engine, so the thread finishes at once
    g_job = nullptr;
    if (g_worker.joinable()) g_worker.join();
    g_busy = false;
    g_mailbox.Close();
    g_found.clear();
    g_shown.clear();
    g_looked = false;
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    const TnSection s{kSection, 0x2496ED, g_engines.empty() ? "Docker and Podman aren't installed" : "No running containers"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    for (const Shown& s : g_shown) {
        TnProfile p{};
        p.id = s.profileId.c_str();
        p.name = s.name.c_str();
        p.section = kSection;
        p.kind = "container";
        p.icon = "\xF0\x9F\x93\xA6";
        p.color = s.color;
        p.commandLine = s.commandLine.c_str();
        p.sessionName = s.name.c_str();
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (std::string(section) != kSection || g_engines.empty()) return;
    // Opening the menu is when what is running matters, so look again unless that was just done.
    if (!g_busy && GetTickCount64() - g_lastLook > kRefreshAfterMs) Look();
    for (const Engine& e : g_engines) {
        const auto it = g_found.find(e.id);
        if (it == g_found.end() || it->second.answered) continue;
        const std::string label = e.name + " isn't running";
        const TnMenuItem item{"refresh", label.c_str(), nullptr};
        add(context, &item);
    }
    const TnMenuItem refresh{"refresh", g_busy ? "Looking for containers..." : "Look again", nullptr};
    add(context, &refresh);
}

void MenuItemChosen(const char* id) {
    if (std::string(id) == "refresh") Look();
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand refresh{"refresh", "Look for Running Containers", nullptr};
    add(context, &refresh);
}

void RunCommand(const char* id) {
    if (std::string(id) == "refresh") Look();
}

void SettingsChanged() {
    FindEngines();
    Look();
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "containers",
    "Containers",
    "A tab of the running Docker and Podman containers, each opening a shell inside it (bash if it has it, or sh).",
    "1.0",
    Load,
    nullptr,
    Unload,
    Sections,
    Profiles,
    SectionMenu,
    MenuItemChosen,
    nullptr,
    nullptr,
    Commands,
    RunCommand,
    nullptr,
    nullptr,
    SettingsChanged,
    nullptr,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
