// The RDP plugin: Remote Desktop sessions in an RDP tab, through Windows' own Remote Desktop control (mstscax.dll,
// what Remote Desktop Connection is built on), hosted in a window of the plugin's own that is shown in the session's
// pane. Saved hosts, and any other computer, with Remote Desktop's own recent list offered. Windows asks for the
// password and can save it; the plugin never sees it. Closing the tab disconnects, leaving the remote session.
#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "RdpControl.h"
#include "RdpDialog.h"
#include "RdpHosts.h"
#include "SecretVault.h"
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
    g_hosts = LoadRdpHosts(plugin::Hosts(), &warnings);
    if (tell) plugin::Warn(warnings);
}

void EditHosts(bool addOne) {
    std::vector<RdpHost> hosts = g_hosts;
    if (!EditRdpHosts(plugin::MainWindow(), hosts, addOne)) return;
    Json list = Json::MakeArray();
    for (const RdpHost& h : hosts) list.push(RdpHostToJson(h));
    std::string error;
    if (!plugin::SaveHosts(list, &error)) {
        plugin::ErrorBanner("The Remote Desktop hosts couldn't be saved: " + error, 6000, kHelpSettingsFile);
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

// --- Sessions

struct Running {
    TnSessionIo io{};
    std::unique_ptr<RdpControl> control;
};
std::set<Running*> g_running;

int Start(const std::string& name, const std::string& host, int port, const std::string& user, bool admin, bool nla,
          const std::string& passwordFrom, const TnSessionIo* io, TnSession* out, char* error, size_t errorSize) {
    auto* r = new Running;
    r->io = *io;
    RdpConnection c;
    c.host = host;
    c.port = port;
    c.user = user;
    c.admin = admin;
    c.nla = nla;
    c.title = Utf8ToWide("Remote Desktop - " + name);
    std::string note;
    std::string why;
    if (!passwordFrom.empty() &&
        !plugin::ReadSavedPassword(passwordFrom, "to connect to " + name, nullptr, c.password, why))
        note = why + " So the password is asked for instead.\r\n";
    const bool saved = !c.password.empty();
    const std::string address = RdpAddress(host, port);
    r->control = std::make_unique<RdpControl>(
        c,
        [r](const std::string& text) {
            const std::string line = "\x1b[90m" + text + "\x1b[0m\r\n";
            r->io.Output(r->io.context, line.data(), line.size());
        },
        [r](int reason) { r->io.Exited(r->io.context, reason); });
    SecureZeroMemory(c.password.data(), c.password.size());  // the control has its own copy
    std::string problem;
    if (!r->control->Start(plugin::MainWindow(), problem)) {
        delete r;
        plugin::CopyOut(problem, error, errorSize);
        return 0;
    }
    const std::string intro = "\x1b[90mRemote Desktop to " + address + (admin ? " (administrative session)" : "") +
                              (saved ? ", signing in with the password from " + passwordFrom + ".\r\n"
                               : nla ? ". Windows asks for the password if it hasn't saved it.\r\n"
                                     : ". The computer asks you to sign in.\r\n") +
                              note + "Closing this tab disconnects, leaving the remote session as it is.\x1b[0m\r\n";
    r->io.Output(r->io.context, intro.data(), intro.size());
    plugin::Host()->EmbedWindow(plugin::Host()->host, r->io.context, r->control->window());
    g_running.insert(r);
    out->self = r;
    out->Write = [](void*, const char*, size_t) {};  // the keyboard goes to the remote desktop itself
    out->Resize = [](void*, int, int) {};
    out->Close = [](void* self) {
        auto* r = static_cast<Running*>(self);
        r->control.reset();  // disconnects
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

// Not while a closed session's control waits for one of Remote Desktop's questions to go: its timer is in this DLL.
int CanUnload(char* why, size_t size) {
    if (!RdpControl::ClosingPending()) return 1;
    plugin::CopyOut("A closed Remote Desktop session is still waiting for Remote Desktop's question to be answered.",
                    why, size);
    return 0;
}

void Unload() {
    for (Running* r : std::vector<Running*>(g_running.begin(), g_running.end())) {
        r->control.reset();
        delete r;
    }
    g_running.clear();
    RdpControl::FinishClosing();  // as a last resort (Termi-nous closing): nothing of the DLL may be left waiting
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
        const RdpHost* host = !connect && i < g_hosts.size() ? &g_hosts[i] : nullptr;
        TnProfile p{};
        p.id = g_ids[i].c_str();
        p.name = g_names[i].c_str();
        p.section = kSection;
        p.kind = "rdp";
        p.icon = "\xF0\x9F\x96\xA5";
        p.color = kColor;
        p.sessionName = connect ? "Remote Desktop" : g_names[i].c_str();
        p.flags = TN_PROFILE_PLUGIN_SESSION | (connect ? TN_PROFILE_CHOOSE_VARIANT : 0) |
                  (host && host->production ? TN_PROFILE_PRODUCTION : 0);
        p.timezone = host && !host->timezone.empty() ? host->timezone.c_str() : nullptr;
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;  // null: nothing to do
    if (std::string(section) != kSection) return;
    const TnMenuItem item{"add", "Add a host...", nullptr};
    add(context, &item);
    // Whether this PC can be connected to.
    const TnMenuItem windows{"windowsSettings", "Remote Desktop on this PC...", "Windows"};
    add(context, &windows);
}

void MenuItemChosen(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "add") EditHosts(true);
    else if (std::string(id) == "windowsSettings")
        plugin::OpenWindowsSettings(L"ms-settings:remotedesktop", "Remote Desktop settings");
}

// Which computer, for Remote Desktop Connection: those it connected to lately, or another.
void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!add) return;  // null: nothing to do
    for (const std::string& address : RecentComputers()) {
        const std::string label = "Connect to " + address;
        const TnMenuItem item{address.c_str(), label.c_str(), "recent"};
        add(context, &item);
    }
    const TnMenuItem ask{kAsk, "Another computer...", nullptr};
    add(context, &ask);
}

int VariantChosen(const char*, char* variant, size_t size) {
    if (!variant) return 0;  // null: nothing to do
    if (std::string(variant) != kAsk) return 1;
    std::string address;
    if (!AskRdpAddress(plugin::MainWindow(), address)) return 0;
    plugin::CopyOut(address, variant, size);
    return 1;
}

int OpenSession(const char* profileId, const char* variant, int, int, const TnSessionIo* io, TnSession* out, char* error,
                size_t errorSize) {
    if (!profileId || !io || !out) return 0;  // null: nothing to do
    const std::string id = profileId;
    if (id == "connect") {
        std::string host;
        int port = 0;
        if (!variant || !ParseRdpAddress(variant, host, port)) {
            plugin::CopyOut("Choose a computer to connect to.", error, errorSize);
            return 0;
        }
        return Start(RdpAddress(host, port), host, port, "", false, true, "", io, out, error, errorSize);
    }
    for (const RdpHost h : g_hosts)  // a copy: asking for a password lets the settings, and so the list, change
        if (id == "host:" + h.name)
            return Start(h.name, h.host, h.port, h.user, h.admin, h.nla, h.passwordFrom, io, out, error, errorSize);
    plugin::CopyOut("That Remote Desktop host is no longer saved.", error, errorSize);
    return 0;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand hosts{"hosts", "Remote Desktop Hosts...", nullptr};
    add(context, &hosts);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "hosts") EditHosts(false);
}

void ShowSettings(void*) { EditHosts(false); }

void SettingsChanged() { Reload(true); }

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Saved RDP hosts", std::to_string(g_hosts.size())});
    for (const RdpHost& h : g_hosts) {
        std::string v = RdpAddress(h.host, h.port);
        if (!h.user.empty()) v = h.user + "@" + v;
        if (h.admin) v += "  (admin)";
        if (h.production) v += "  [PROD]";
        if (!h.timezone.empty()) v += "  (" + h.timezone + ")";
        items.push_back({"Host: " + h.name, std::move(v)});
    }
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"manage", "Manage RDP Hosts..."},
        {"add", "Add RDP Host..."},
    };
    plugin::ProvideSettingsTab(
        context, provide, "Remote Desktop",
        "Saved Windows Remote Desktop (RDP) hosts with NLA, saved credentials, Production warnings, and per-host timezones.",
        "Hosts are stored under \"rdpHosts\" in settings.json.", items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId) return 0;
    const std::string id(actionId);
    if (id == "manage") { EditHosts(false); return 1; }
    if (id == "add") { EditHosts(true); return 1; }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "rdp",
    "Remote Desktop",
    "Remote Desktop sessions in an RDP tab, through Windows' own Remote Desktop control, shown in their panes: saved "
    "hosts, and any other computer, with Remote Desktop's recent list.",
    "1.0",
    Load,
    CanUnload,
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
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
