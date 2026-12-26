// The VNC plugin: VNC sessions in a VNC tab, through a client of its own (the RFB protocol), drawn in a window of the
// plugin's own that is shown in the session's pane. Saved hosts, and any other computer. The server's password is
// asked for when it wants one, and can be kept in Windows Credential Manager. Closing the tab disconnects.
#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "Utf.h"
#include "VncDialog.h"
#include "VncHosts.h"
#include "VncView.h"

namespace {

using namespace tn;

constexpr char kSection[] = "VNC";
constexpr uint32_t kColor = 0x2F855A;
constexpr char kAsk[] = "?ask";

std::vector<VncHost> g_hosts;
std::vector<std::string> g_ids, g_names;  // kept alive for Profiles

void Reload(bool tell) {
    std::vector<std::string> warnings;
    g_hosts = LoadVncHosts(plugin::Hosts(), &warnings);
    if (tell) plugin::Warn(warnings);
}

void EditHosts(bool addOne) {
    std::vector<VncHost> hosts = g_hosts;
    if (!EditVncHosts(plugin::MainWindow(), hosts, addOne)) return;
    Json list = Json::MakeArray();
    for (const VncHost& h : hosts) list.push(VncHostToJson(h));
    std::string error;
    if (!plugin::SaveHosts(list, &error)) {
        plugin::ErrorBanner("The VNC hosts couldn't be saved: " + error, 6000, kHelpSettingsFile);
        return;
    }
    g_hosts = hosts;
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "vnc");
}

// --- Sessions

struct Running {
    TnSessionIo io{};
    std::unique_ptr<VncView> view;
};
std::set<Running*> g_running;

int Start(const std::string& name, const std::string& host, int port, bool viewOnly, const std::string& passwordFrom,
          const TnSessionIo* io, TnSession* out, char* error, size_t errorSize) {
    auto* r = new Running;
    r->io = *io;
    VncConnection c;
    c.host = host;
    c.port = port;
    c.viewOnly = viewOnly;
    c.passwordFrom = passwordFrom;
    // Read here, on the window's thread (a password manager may ask for its master password), and tried first.
    if (!passwordFrom.empty() &&
        !plugin::ReadSavedPassword(passwordFrom, "to connect to " + name, nullptr, c.fromSecret, c.fromProblem))
        c.fromSecret.clear();
    c.title = Utf8ToWide("VNC - " + name);
    r->view = std::make_unique<VncView>(
        c,
        [r](const std::string& text) {
            const std::string line = "\x1b[90m" + text + "\x1b[0m\r\n";
            r->io.Output(r->io.context, line.data(), line.size());
        },
        [r](int code) { r->io.Exited(r->io.context, code); },
        [](HWND owner, const std::string& address, bool retry, std::string& password, bool& remember) {
            return AskVncPassword(owner, address, retry, password, remember);
        });
    SecureZeroMemory(c.fromSecret.data(), c.fromSecret.size());  // the view has its own copy
    std::string problem;
    if (!r->view->Start(plugin::MainWindow(), problem)) {
        delete r;
        plugin::CopyOut(problem, error, errorSize);
        return 0;
    }
    const std::string intro = "\x1b[90mVNC to " + VncAddress(host, port) + (viewOnly ? ", view only" : "") +
                              ". Closing this tab disconnects.\x1b[0m\r\n";
    r->io.Output(r->io.context, intro.data(), intro.size());
    plugin::Host()->EmbedWindow(plugin::Host()->host, r->io.context, r->view->window());
    g_running.insert(r);
    out->self = r;
    out->Write = [](void*, const char*, size_t) {};  // the keyboard goes to the remote screen itself
    out->Resize = [](void*, int, int) {};
    out->Close = [](void* self) {
        auto* r = static_cast<Running*>(self);
        r->view.reset();  // disconnects
        g_running.erase(r);
        delete r;
    };
    return 1;
}

// The session in the active pane, if it is one of these.
Running* ActiveRunning() {
    void* context = nullptr;
    plugin::Host()->GetActiveSession(plugin::Host()->host, &context, [](void* c, const TnActiveSession* s) {
        if (s && std::string(s->pluginId) == "vnc") *static_cast<void**>(c) = s->sessionContext;
    });
    for (Running* r : g_running)
        if (context && r->io.context == context) return r;
    return nullptr;
}

// --- The plugin

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    Reload(true);
    return 1;
}

void Unload() {
    for (Running* r : std::vector<Running*>(g_running.begin(), g_running.end())) {
        r->view.reset();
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
    for (const VncHost& h : g_hosts) {
        g_ids.push_back("host:" + h.name);
        g_names.push_back(h.name);
    }
    g_ids.push_back("connect");
    g_names.push_back("VNC Connection");
    for (size_t i = 0; i < g_ids.size(); ++i) {
        const bool connect = g_ids[i] == "connect";
        const VncHost* host = !connect && i < g_hosts.size() ? &g_hosts[i] : nullptr;
        TnProfile p{};
        p.id = g_ids[i].c_str();
        p.name = g_names[i].c_str();
        p.section = kSection;
        p.kind = "vnc";
        p.icon = "\xF0\x9F\x93\xBA";
        p.color = kColor;
        p.sessionName = connect ? "VNC" : g_names[i].c_str();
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
}

void MenuItemChosen(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "add") EditHosts(true);
}

void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!add) return;  // null: nothing to do
    const TnMenuItem ask{kAsk, "Another computer...", nullptr};
    add(context, &ask);
}

int VariantChosen(const char*, char* variant, size_t size) {
    if (!variant) return 0;  // null: nothing to do
    if (std::string(variant) != kAsk) return 1;
    std::string address;
    if (!AskVncAddress(plugin::MainWindow(), address)) return 0;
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
        if (!variant || !ParseVncAddress(variant, host, port)) {
            plugin::CopyOut("Choose a computer to connect to.", error, errorSize);
            return 0;
        }
        return Start(VncAddress(host, port), host, port, false, "", io, out, error, errorSize);
    }
    for (const VncHost& h : g_hosts)
        if (id == "host:" + h.name) {
            const VncHost host = h;  // the list can be read again while a password is asked for
            return Start(host.name, host.host, host.port, host.viewOnly, host.passwordFrom, io, out, error, errorSize);
        }
    plugin::CopyOut("That VNC host is no longer saved.", error, errorSize);
    return 0;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand hosts{"hosts", "VNC Hosts...", nullptr};
    add(context, &hosts);
    const TnCommand cad{"cad", "VNC: Send Ctrl+Alt+Del", nullptr};
    add(context, &cad);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    const std::string which = id;
    if (which == "hosts") {
        EditHosts(false);
    } else if (which == "cad") {
        if (Running* r = ActiveRunning()) r->view->SendCtrlAltDel();
        else plugin::HelpBanner("The active pane isn't a VNC session.", 4000, HelpAt{"How to use each function"});
    }
}

void ShowSettings(void*) { EditHosts(false); }

void SettingsChanged() { Reload(true); }

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Saved VNC hosts", std::to_string(g_hosts.size())});
    for (const VncHost& h : g_hosts) {
        std::string v = VncAddress(h.host, h.port);
        if (h.viewOnly) v += "  (view only)";
        if (h.production) v += "  [PROD]";
        if (!h.timezone.empty()) v += "  (" + h.timezone + ")";
        items.push_back({"Host: " + h.name, std::move(v)});
    }
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"manage", "Manage VNC Hosts..."},
        {"add", "Add VNC Host..."},
    };
    plugin::ProvideSettingsTab(
        context, provide, "VNC",
        "Saved VNC / RFB servers with view-only mode, saved credentials, Production warnings, and per-host timezones.",
        "Hosts are stored under \"vncHosts\" in settings.json.", items, actions);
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
    "vnc",
    "VNC",
    "VNC sessions in a VNC tab, shown in their panes: saved hosts and any other computer, the screen scaled to fit, "
    "the keyboard, mouse and clipboard shared.",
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
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
