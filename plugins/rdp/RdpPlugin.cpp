// The RDP plugin: Remote Desktop sessions in an RDP tab, through Windows' own client (mstsc), whose window is shown in
// the session's pane. Saved hosts, and any other computer, with Remote Desktop's own recent list offered. The
// connection uses your Remote Desktop defaults (Default.rdp); it is started without a connection file, so Windows
// doesn't warn about an unsigned one. Closing the tab disconnects, leaving the remote session as it is.
#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "RdpDialog.h"
#include "RdpHosts.h"
#include "Utf.h"

namespace {

using namespace tn;

constexpr char kSection[] = "RDP";
constexpr uint32_t kColor = 0x2B6CB0;
constexpr char kAsk[] = "?ask";
constexpr wchar_t kClientKey[] = L"Software\\Microsoft\\Terminal Server Client";

std::vector<RdpHost> g_hosts;
std::vector<std::string> g_ids, g_names;  // kept alive for Profiles

void Reload(bool tell) {
    std::vector<std::string> warnings;
    g_hosts = LoadRdpHosts(plugin::Setting("rdpHosts"), &warnings);
    if (tell && !warnings.empty()) plugin::Banner(warnings.front(), 6000);
}

void EditHosts(bool addOne) {
    std::vector<RdpHost> hosts = g_hosts;
    if (!EditRdpHosts(plugin::MainWindow(), hosts, addOne)) return;
    Json list = Json::MakeArray();
    for (const RdpHost& h : hosts) list.push(RdpHostToJson(h));
    std::string error;
    if (!plugin::SaveSetting("rdpHosts", list, &error)) {
        plugin::Banner("The Remote Desktop hosts couldn't be saved: " + error, 6000);
        return;
    }
    g_hosts = hosts;
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "rdp");
}

// Remote Desktop's own list of the computers connected to lately.
std::vector<std::string> RecentComputers() {
    std::vector<std::string> out;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, (std::wstring(kClientKey) + L"\\Default").c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return out;
    for (int i = 0; i < 10; ++i) {
        wchar_t value[512] = {};
        DWORD size = sizeof(value);
        const std::wstring name = L"MRU" + std::to_wstring(i);
        if (RegGetValueW(key, nullptr, name.c_str(), RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS) continue;
        std::string host;
        int port = 0;
        if (ParseRdpAddress(WideToUtf8(value), host, port)) out.push_back(RdpAddress(host, port));
    }
    RegCloseKey(key);
    return out;
}

// The user name Remote Desktop suggests for a computer, where it keeps it itself.
void SuggestUser(const std::string& address, const std::string& user) {
    if (user.empty()) return;
    HKEY key = nullptr;
    const std::wstring path = std::wstring(kClientKey) + L"\\Servers\\" + Utf8ToWide(address);
    if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return;
    const std::wstring value = Utf8ToWide(user);
    RegSetValueExW(key, L"UsernameHint", 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                   static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
}

// --- Sessions

struct Running {
    TnSessionIo io{};
    HANDLE process = nullptr, job = nullptr, stop = nullptr;
    DWORD pid = 0;
    std::mutex mutex;
    bool closing = false;
    std::thread waiter;
    UINT_PTR timer = 0;
    ULONGLONG started = 0;
    bool embedded = false;
    std::set<HWND> moved;  // its dialogs already brought over to the terminal
};
std::set<Running*> g_running;
std::map<UINT_PTR, Running*> g_timers;

void Say(Running* r, const std::string& text) {
    std::lock_guard<std::mutex> lock(r->mutex);
    if (!r->closing) r->io.Output(r->io.context, text.data(), text.size());
}

// Remote Desktop's own window: made hidden at once, and shown when connected.
HWND SessionWindowOf(DWORD pid) {
    struct Find {
        DWORD pid;
        HWND found = nullptr;
    } find{pid};
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            auto* f = reinterpret_cast<Find*>(l);
            DWORD owner = 0;
            GetWindowThreadProcessId(w, &owner);
            wchar_t cls[64] = {};
            GetClassNameW(w, cls, 64);
            if (owner == f->pid && wcscmp(cls, L"TscShellContainerClass") == 0) {
                f->found = w;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&find));
    return find.found;
}

void StopLooking(Running* r) {
    if (!r->timer) return;
    KillTimer(nullptr, r->timer);
    g_timers.erase(r->timer);
    r->timer = 0;
}

// Remote Desktop's own boxes (connecting, can't connect, the certificate) open where Windows puts them: each is
// brought over the terminal once, so that it is where the session is.
void BringDialogsOver(Running* r) {
    struct Ctx {
        Running* r;
        RECT over{};
    } ctx{r};
    GetWindowRect(plugin::MainWindow(), &ctx.over);
    EnumWindows(
        [](HWND w, LPARAM l) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(l);
            DWORD owner = 0;
            GetWindowThreadProcessId(w, &owner);
            wchar_t cls[16] = {};
            GetClassNameW(w, cls, 16);
            if (owner != c->r->pid || wcscmp(cls, L"#32770") != 0 || !IsWindowVisible(w) || c->r->moved.count(w))
                return TRUE;
            c->r->moved.insert(w);
            RECT box{};
            GetWindowRect(w, &box);
            const int width = box.right - box.left, height = box.bottom - box.top;
            const int x = (c->over.left + c->over.right - width) / 2, y = (c->over.top + c->over.bottom - height) / 2;
            SetWindowPos(w, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
}

// While it runs: its window put in the pane once there, and its boxes brought over.
void CALLBACK LookForWindow(HWND, UINT, UINT_PTR id, DWORD) {
    const auto it = g_timers.find(id);
    if (it == g_timers.end() || !plugin::Host()) {
        KillTimer(nullptr, id);
        return;
    }
    Running* r = it->second;
    if (!r->embedded) {
        if (HWND window = SessionWindowOf(r->pid)) {
            r->embedded = true;
            plugin::Host()->EmbedWindow(plugin::Host()->host, r->io.context, window);
        }
    }
    BringDialogsOver(r);
}

void BringForward(DWORD pid) {
    if (HWND w = SessionWindowOf(pid); w && !GetParent(w) && IsWindowVisible(w)) {
        if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
    }
}

int Start(const std::string& host, int port, const std::string& user, bool admin, const TnSessionIo* io, TnSession* out,
          char* error, size_t errorSize) {
    const std::string address = RdpAddress(host, port);
    SuggestUser(address, user);
    wchar_t system[MAX_PATH] = {};
    GetSystemDirectoryW(system, MAX_PATH);
    // Started at about the size of the terminal; Remote Desktop follows the pane's size after that, when it can.
    RECT client{};
    GetClientRect(plugin::MainWindow(), &client);
    std::wstring cmd = L"\"" + std::wstring(system) + L"\\mstsc.exe\" " +
                       MstscArguments(host, port, client.right - 12, client.bottom - 36, admin);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, system, &si, &pi)) {
        plugin::CopyOut("Remote Desktop (mstsc) couldn't be started.", error, errorSize);
        return 0;
    }
    auto* r = new Running;
    r->io = *io;
    r->process = pi.hProcess;
    r->pid = pi.dwProcessId;
    r->job = plugin::MakeKillJob();  // closing Termi-nous closes it too
    if (r->job) AssignProcessToJobObject(r->job, pi.hProcess);
    r->stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    AllowSetForegroundWindow(pi.dwProcessId);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    g_running.insert(r);
    r->started = GetTickCount64();
    Say(r, "\x1b[90mConnecting to " + address + " with Remote Desktop" + (admin ? " (administrative session)" : "") +
               "...\r\nIt shows here once connected; Remote Desktop asks for the password if it hasn't saved it.\r\n"
               "Closing this tab disconnects, leaving the remote session as it is.\x1b[0m\r\n");
    r->timer = SetTimer(nullptr, 0, 100, LookForWindow);
    if (r->timer) g_timers[r->timer] = r;
    r->waiter = std::thread([r] {
        HANDLE waits[] = {r->process, r->stop};
        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0) return;
        DWORD code = 0;
        GetExitCodeProcess(r->process, &code);
        std::lock_guard<std::mutex> lock(r->mutex);
        if (r->closing) return;
        r->io.Exited(r->io.context, static_cast<int>(code));
    });
    out->self = r;
    out->Write = [](void* self, const char* data, size_t size) {
        auto* r = static_cast<Running*>(self);
        if (std::string(data, size).find('\r') != std::string::npos) BringForward(r->pid);
    };
    out->Resize = [](void*, int, int) {};
    out->Close = [](void* self) {
        auto* r = static_cast<Running*>(self);
        {
            std::lock_guard<std::mutex> lock(r->mutex);
            r->closing = true;
        }
        StopLooking(r);
        // Its own close asks whether to disconnect: ending it disconnects without asking, as the tab was closed.
        if (WaitForSingleObject(r->process, 0) == WAIT_TIMEOUT) TerminateProcess(r->process, 0);
        SetEvent(r->stop);
        if (r->waiter.joinable()) r->waiter.join();
        for (HANDLE h : {r->process, r->job, r->stop})
            if (h) CloseHandle(h);
        g_running.erase(r);
        delete r;
    };
    return 1;
}

// --- The plugin

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    Reload(true);
    return 1;
}

void Unload() {
    for (Running* r : std::vector<Running*>(g_running.begin(), g_running.end())) {
        {
            std::lock_guard<std::mutex> lock(r->mutex);
            r->closing = true;
        }
        StopLooking(r);
        if (r->process) TerminateProcess(r->process, 0);
        SetEvent(r->stop);
        if (r->waiter.joinable()) r->waiter.join();
        for (HANDLE h : {r->process, r->job, r->stop})
            if (h) CloseHandle(h);
        delete r;
    }
    g_running.clear();
    g_hosts.clear();
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    const TnSection s{kSection, kColor, "Add a host, or connect to any computer"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    g_ids.clear();
    g_names.clear();
    for (const RdpHost& h : g_hosts) {
        g_ids.push_back("host:" + h.name);
        g_names.push_back(h.name);
    }
    g_ids.push_back("connect");
    g_names.push_back("Remote Desktop Connection");
    for (size_t i = 0; i < g_ids.size(); ++i) {
        const bool connect = g_ids[i] == "connect";
        TnProfile p{};
        p.id = g_ids[i].c_str();
        p.name = g_names[i].c_str();
        p.section = kSection;
        p.kind = "rdp";
        p.icon = "\xF0\x9F\x96\xA5";
        p.color = kColor;
        p.sessionName = connect ? "Remote Desktop" : g_names[i].c_str();
        p.flags = TN_PROFILE_PLUGIN_SESSION | (connect ? TN_PROFILE_CHOOSE_VARIANT : 0);
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (std::string(section) != kSection) return;
    const TnMenuItem item{"add", "Add a host...", nullptr};
    add(context, &item);
}

void MenuItemChosen(const char* id) {
    if (std::string(id) == "add") EditHosts(true);
}

// Which computer, for Remote Desktop Connection: those it connected to lately, or another.
void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
    for (const std::string& address : RecentComputers()) {
        const std::string label = "Connect to " + address;
        const TnMenuItem item{address.c_str(), label.c_str(), "recent"};
        add(context, &item);
    }
    const TnMenuItem ask{kAsk, "Another computer...", nullptr};
    add(context, &ask);
}

int VariantChosen(const char*, char* variant, size_t size) {
    if (std::string(variant) != kAsk) return 1;
    std::string address;
    if (!AskRdpAddress(plugin::MainWindow(), address)) return 0;
    plugin::CopyOut(address, variant, size);
    return 1;
}

int OpenSession(const char* profileId, const char* variant, int, int, const TnSessionIo* io, TnSession* out, char* error,
                size_t errorSize) {
    const std::string id = profileId;
    if (id == "connect") {
        std::string host;
        int port = 0;
        if (!variant || !ParseRdpAddress(variant, host, port)) {
            plugin::CopyOut("Choose a computer to connect to.", error, errorSize);
            return 0;
        }
        return Start(host, port, "", false, io, out, error, errorSize);
    }
    for (const RdpHost& h : g_hosts)
        if (id == "host:" + h.name) return Start(h.host, h.port, h.user, h.admin, io, out, error, errorSize);
    plugin::CopyOut("That Remote Desktop host is no longer saved.", error, errorSize);
    return 0;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand hosts{"hosts", "Remote Desktop Hosts...", nullptr};
    add(context, &hosts);
}

void RunCommand(const char* id) {
    if (std::string(id) == "hosts") EditHosts(false);
}

void ShowSettings(void*) { EditHosts(false); }

void SettingsChanged() { Reload(true); }

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "rdp",
    "Remote Desktop",
    "Remote Desktop sessions in an RDP tab, through Windows' own client, shown in their panes: saved hosts, and any "
    "other computer, with Remote Desktop's recent list.",
    "1.0",
    Load,
    nullptr,
    Unload,
    Sections,
    Profiles,
    SectionMenu,
    MenuItemChosen,
    Variants,
    OpenSession,
    Commands,
    RunCommand,
    ShowSettings,
    nullptr,
    SettingsChanged,
    VariantChosen,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
