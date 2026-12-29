// The Containers plugin: a tab of the Docker and Podman containers, each running one opening a shell inside it, with
// rows to start and stop the containers, and the engines themselves (Docker Desktop, Podman's machine).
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
constexpr WPARAM kLooked = 0, kActed = 1;  // in the mailbox

// Starting or stopping an engine or a container, on a thread of its own: Docker Desktop can take minutes to start.
std::thread g_actor;
std::atomic<bool> g_acting{false};
std::atomic<bool> g_quitting{false};  // unloading: an engine command is no longer waited for
// After an engine's command: looked at again until it is up (or down), as Docker Desktop answers only a while after
// `docker desktop start` returns. Empty when not waiting.
std::string g_waitEngine;
bool g_waitUp = false;
ULONGLONG g_waitUntil = 0;
constexpr UINT_PTR kWaitTimer = 1;
constexpr ULONGLONG kWaitForEngineMs = 180000;
HANDLE g_actJob = nullptr;
std::string g_actLabel;  // what is under way, as the menu shows it ("Starting Docker...")
std::string g_actDone;   // what to say when it has worked ("Docker started")
bool g_actOk = false;
std::string g_actOutput;
std::wstring g_actFallback;
std::string g_actEngine;  // the engine whose own command it is, or empty for a container's  // a program to open if the command fails (Docker Desktop without its CLI)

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
    if (std::wstring found = FindOnPath(name, L".exe"); !found.empty()) return found;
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
            if (!c.running()) continue;  // a shell only in a running one; the others have a Start row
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
        Guarded("Looking for containers", [&] {
            for (const Engine& e : engines) {
                std::string output;
                unsigned long code = 1;
                const std::wstring cmd = L"\"" + e.exe + L"\" ps -a --no-trunc --format \"" + Utf8ToWide(PsFormat()) + L"\"";
                Found f;
                if (plugin::RunAndRead(cmd, 15000, output, g_job, &code) && code == 0) {
                    f.answered = true;
                    f.containers = ParsePs(output);
                }
                result[e.id] = f;
            }
        });
        g_result = std::move(result);
        g_mailbox.Post(kLooked);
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
    if (!g_waitEngine.empty()) {
        const auto it = g_result.find(g_waitEngine);
        const bool there = it != g_result.end() && it->second.answered == g_waitUp;
        if (there || GetTickCount64() > g_waitUntil) {
            KillTimer(g_mailbox.hwnd(), kWaitTimer);
            if (there) plugin::Banner(g_actDone, 4000);
            else plugin::HelpBanner(g_actLabel.substr(0, g_actLabel.size() - 3) + " is taking long. Use Look again in a while.", 8000,
                                    kHelpTrouble);
            g_waitEngine.clear();
            g_actLabel.clear();
            g_acting = false;
            plugin::Host()->ContributionsChanged(plugin::Host()->host, "containers");
        }
    }
    if (g_result == g_found && !first) {
        plugin::Host()->ContributionsChanged(plugin::Host()->host, "containers");  // for the menu's "Looking..." row
        return;
    }
    g_found = std::move(g_result);
    MakeShown();
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "containers");
}

// A temporary file for a detached command's output, inheritable, deleted once the last handle on it closes. A file
// rather than a pipe: a program the command starts (Docker Desktop, Podman's helpers) may keep the handle open for
// days, which would leave a pipe's reader waiting, but not a file's.
HANDLE MakeOutputFile() {
    wchar_t dir[MAX_PATH + 1], path[MAX_PATH + 1];
    if (!GetTempPathW(MAX_PATH + 1, dir) || !GetTempFileNameW(dir, L"tnc", 0, path)) return INVALID_HANDLE_VALUE;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    const HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE) DeleteFileW(path);
    return file;
}

// The last 4 KB of what was written to `file`.
std::string ReadOutputTail(HANDLE file) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0) return {};
    const LONGLONG from = size.QuadPart > 4096 ? size.QuadPart - 4096 : 0;
    std::string out(static_cast<size_t>(size.QuadPart - from), '\0');
    OVERLAPPED at{};  // read at `from` without moving the position the program writes at
    at.Offset = static_cast<DWORD>(from);
    at.OffsetHigh = static_cast<DWORD>(from >> 32);
    DWORD got = 0;
    if (!ReadFile(file, out.data(), static_cast<DWORD>(out.size()), &got, &at)) return {};
    out.resize(got);
    return out;
}

// Runs a command that may start a long-lived program (Docker Desktop): of our handles, only a temporary file for its
// output (`output`) is inherited, and only its exit code is waited for. False if it didn't finish in time.
bool RunDetached(const std::wstring& commandLine, unsigned long timeoutMs, unsigned long& code, std::string* output = nullptr) {
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = commandLine;
    const HANDLE file = output ? MakeOutputFile() : INVALID_HANDLE_VALUE;
    // Only the file inherited (not whatever else of Termi-nous's happens to be inheritable).
    std::vector<char> attributes;
    HANDLE inherit[1] = {file};
    bool listed = false;
    if (file != INVALID_HANDLE_VALUE) {
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        attributes.resize(bytes);
        si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
        listed = InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &bytes) &&
                 UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof(inherit),
                                           nullptr, nullptr);
        if (listed) {
            si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            si.StartupInfo.hStdInput = nullptr;
            si.StartupInfo.hStdOutput = file;
            si.StartupInfo.hStdError = file;
        } else {
            if (si.lpAttributeList) DeleteProcThreadAttributeList(si.lpAttributeList);
            si.lpAttributeList = nullptr;
        }
    }
    const BOOL started =
        CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, listed ? TRUE : FALSE,
                       CREATE_NO_WINDOW | (listed ? EXTENDED_STARTUPINFO_PRESENT : 0), nullptr, nullptr,
                       &si.StartupInfo, &pi);
    if (listed) DeleteProcThreadAttributeList(si.lpAttributeList);
    if (!started) {
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        return false;
    }
    CloseHandle(pi.hThread);
    // In short waits, so that unloading (Termi-nous closing) doesn't wait for Docker Desktop to finish starting.
    bool finished = false;
    for (unsigned long waited = 0; !finished && waited < timeoutMs && !g_quitting; waited += 200)
        finished = WaitForSingleObject(pi.hProcess, 200) == WAIT_OBJECT_0;
    DWORD exit = 1;
    if (finished) GetExitCodeProcess(pi.hProcess, &exit);
    code = exit;
    CloseHandle(pi.hProcess);
    if (file != INVALID_HANDLE_VALUE) {
        if (finished && listed) *output = ReadOutputTail(file);
        CloseHandle(file);  // the file goes once whatever it started has let go of it too
    }
    return finished;
}

// `engine`: starting or stopping the engine itself. Then the command isn't put in a job that ends what it starts when
// closed, since `docker desktop start` starts Docker Desktop, which must outlive it.
void Act(const std::string& label, const std::string& done, const std::string& commandLine, const std::string& engine,
         bool up, std::wstring fallback = {}) {
    if (g_acting || commandLine.empty()) return;
    g_waitEngine.clear();
    g_waitUp = up;
    g_actEngine = engine;
    g_acting = true;
    g_actLabel = label;
    g_actDone = done;
    g_actFallback = std::move(fallback);
    g_actJob = !engine.empty() ? nullptr : plugin::MakeKillJob();
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "containers");  // the menu shows it under way
    g_actor = std::thread([cmd = Utf8ToWide(commandLine), engine = !engine.empty()] {
        g_actOk = false;
        if (!Guarded("Managing a container", [&] {
            std::string output;
            unsigned long code = 1;
            const bool ran =
                engine ? RunDetached(cmd, 240000, code, &output)
                       : plugin::RunAndRead(cmd, 240000, output, g_actJob, &code, true);  // with its error output: the reason
            g_actOk = ran && code == 0;
            // The engine's own reason, such as Podman's "podman-machine-default: VM does not exist (code 125)", or
            // docker's "Error response from daemon: No such container: web (code 1)".
            g_actOutput = !g_actOk ? (ran ? EngineFailure(output, code) : "it took too long") : output;
        }, &g_actOutput))
            g_actOutput = "an unexpected error: " + g_actOutput;
        g_mailbox.Post(kActed);
    });
}

void Acted() {
    if (g_actor.joinable()) g_actor.join();
    if (g_actJob) CloseHandle(g_actJob);
    g_actJob = nullptr;
    const bool fallback = !g_actOk && !g_actFallback.empty();
    if (fallback) {
        // Docker Desktop from before its CLI could start it: opened as from the Start menu.
        ShellExecuteW(nullptr, L"open", g_actFallback.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    if (!g_actEngine.empty() && (g_actOk || fallback)) {
        // Still under way until the engine answers (or stops answering).
        g_waitEngine = g_actEngine;
        g_waitUntil = GetTickCount64() + kWaitForEngineMs;
        SetTimer(g_mailbox.hwnd(), kWaitTimer, 3000, [](HWND, UINT, UINT_PTR, DWORD) { Guarded("Looking for containers", Look); });
        Look();
        return;
    }
    g_acting = false;
    if (g_actOk) {
        plugin::Banner(g_actDone, 4000);
    } else {
        std::string why = g_actOutput;
        while (!why.empty() && (why.back() == '\n' || why.back() == '\r' || why.back() == ' ')) why.pop_back();
        if (why.size() > 300) why = why.substr(why.size() - 300);
        plugin::ErrorBanner(g_actLabel.substr(0, g_actLabel.size() - 3) + " didn't work" + (why.empty() ? "." : ": " + why), 8000);
    }
    g_actLabel.clear();
    Look();
}

const Engine* EngineById(const std::string& id) {
    for (const Engine& e : g_engines)
        if (e.id == id) return &e;
    return nullptr;
}

int Load(const TnHostApi* host, char* error, size_t errorSize) {
    plugin::Host() = host;
    if (!g_mailbox.Open(L"TermiNousContainersPlugin", [](WPARAM what, LPARAM) { what == kActed ? Acted() : Looked(); })) {
        plugin::CopyOut("Its window couldn't be made.", error, errorSize);
        plugin::Host() = nullptr;
        return 0;
    }
    FindEngines();
    Look();
    return 1;
}

void Unload() {
    plugin::EndJobAndJoin(g_job, g_worker);  // ends a slow engine, so the thread finishes at once
    g_quitting = true;
    plugin::EndJobAndJoin(g_actJob, g_actor);
    g_quitting = false;
    g_acting = false;
    if (g_mailbox.hwnd()) KillTimer(g_mailbox.hwnd(), kWaitTimer);
    g_waitEngine.clear();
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
    if (!section || !add) return;  // null: nothing to do
    if (std::string(section) != kSection || g_engines.empty()) return;
    // Opening the menu is when what is running matters, so look again unless that was just done.
    if (!g_busy && !g_acting && GetTickCount64() - g_lastLook > kRefreshAfterMs) Look();
    auto row = [&](const std::string& id, const std::string& label, const std::string& badge = {}) {
        const TnMenuItem item{id.c_str(), label.c_str(), badge.empty() ? nullptr : badge.c_str()};
        add(context, &item);
    };
    if (g_acting) row("busy", g_actLabel);
    for (const Engine& e : g_engines) {
        const auto it = g_found.find(e.id);
        if (it == g_found.end()) continue;  // not looked at yet
        if (!it->second.answered) {
            if (!g_acting) row("startEngine:" + e.id, "Start " + e.name, "not running");
            continue;
        }
        // Each container: Stop when it runs (its shell is the "+ New" row above), Start when it doesn't.
        const bool both = g_found.size() > 1;
        for (const Container& c : it->second.containers) {
            const std::string name = both ? c.name + " (" + e.name + ")" : c.name;
            if (c.running()) row("stop:" + e.id + ":" + c.name, "Stop " + name, c.status);
            else row("start:" + e.id + ":" + c.name, "Start " + name, c.status);
        }
        if (!g_acting) row("stopEngine:" + e.id, "Stop " + e.name);
    }
    row("refresh", g_busy ? "Looking for containers..." : "Look again");
}

void MenuItemChosen(const char* chosen) {
    if (!chosen) return;  // null: nothing to do
    const std::string id = chosen;
    if (id == "refresh") {
        Look();
        return;
    }
    if (g_acting) {
        if (id != "busy") plugin::HelpBanner("Wait for " + g_actLabel.substr(0, g_actLabel.size() - 3) + " to finish.", 4000, kHelpTrouble);
        return;
    }
    const size_t colon = id.find(':');
    if (colon == std::string::npos) return;
    const std::string what = id.substr(0, colon), rest = id.substr(colon + 1);
    if (what == "startEngine" || what == "stopEngine") {
        const Engine* e = EngineById(rest);
        if (!e) return;
        const bool start = what == "startEngine";
        if (!start) {
            // Stopping the engine stops every container in it.
            int running = 0;
            for (const Container& c : g_found[e->id].containers) running += c.running() ? 1 : 0;
            if (running > 0) {
                const std::wstring question = L"Stop " + Utf8ToWide(e->name) + L"? Its " + std::to_wstring(running) +
                                              (running == 1 ? L" running container stops" : L" running containers stop") +
                                              L" too, and shells open in them end.";
                if (MessageBoxW(plugin::MainWindow(), question.c_str(), L"Termi-nous", MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES)
                    return;
                e = EngineById(rest);  // the engines may have been looked for again meanwhile
                if (!e) return;
            }
        }
        std::wstring fallback;
        if (start && e->id == "docker") {
            const std::wstring desktop = Expand(L"%ProgramFiles%\\Docker\\Docker\\Docker Desktop.exe");
            if (IsFile(desktop)) fallback = desktop;
        }
        Act((start ? "Starting " : "Stopping ") + e->name + "...", e->name + (start ? " started" : " stopped"),
            EngineCommandLine(e->id, WideToUtf8(e->exe), start), e->id, start, fallback);
        return;
    }
    if (what == "start" || what == "stop") {
        const size_t colon2 = rest.find(':');
        if (colon2 == std::string::npos) return;
        const Engine* e = EngineById(rest.substr(0, colon2));
        const std::string name = rest.substr(colon2 + 1);
        if (!e || !IsContainerName(name)) return;
        const bool start = what == "start";
        Act((start ? "Starting " : "Stopping ") + name + "...", name + (start ? " started" : " stopped"),
            ContainerCommandLine(WideToUtf8(e->exe), start, name), {}, start);
    }
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand refresh{"refresh", "Look for Running Containers", nullptr};
    add(context, &refresh);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "refresh") Look();
}

void SettingsChanged() {
    FindEngines();
    Look();
}

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Detected engines", std::to_string(g_engines.size())});
    for (const Engine& e : g_engines) {
        auto it = g_found.find(e.id);
        std::string status = WideToUtf8(e.exe);
        if (it != g_found.end() && it->second.answered) {
            status = "Running (" + std::to_string(it->second.containers.size()) + " container(s))";
        } else if (g_looked) {
            status = "Installed (not running)";
        }
        items.push_back({"Engine: " + e.name, std::move(status)});
    }
    items.push_back({"Running containers", std::to_string(g_shown.size())});
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"refresh", "Refresh Containers"},
    };
    plugin::ProvideSettingsTab(
        context, provide, "Containers",
        "Docker and Podman container discovery, quick shell sessions, and engine start/stop controls.",
        "Start/stop individual containers or Docker Desktop / Podman machine from the Containers tab menu.",
        items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId) return 0;
    if (std::string(actionId) == "refresh") {
        FindEngines();
        Look();
        return 1;
    }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "containers",
    "Containers",
    "A tab of the Docker and Podman containers: a shell in each running one (bash if it has it, or sh), rows to "
    "start and stop them, and to start and stop Docker Desktop or Podman's machine.",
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
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
