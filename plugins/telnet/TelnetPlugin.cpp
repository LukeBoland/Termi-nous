// The Telnet plugin: sessions with saved telnet hosts.
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "Telnet.h"
#include "TelnetDialog.h"
#include "TelnetHosts.h"
#include "../transfer/TransferCommands.h"

namespace {

using namespace tn;

constexpr uint32_t kColor = 0x0E7490;

std::vector<TelnetHost> g_hosts;
bool g_legacy = false;  // some are still in the "hosts" list shared with SSH, which saving moves them out of

struct Running {
    std::unique_ptr<TelnetClient> client;
    TnSessionIo io{};
    std::unique_ptr<xfer::Runner> transfers;  // file transfers over the connection
    std::atomic<bool> hex{false};             // bytes received shown in hex
    std::atomic<bool> afterHex{false};        // the last thing shown was hex, so the next hex follows on
};
std::set<Running*> g_running;

void Arrived(Running* r, const char* data, size_t size) {
    if (r->transfers && r->transfers->Incoming(data, size)) return;
    if (r->hex) {
        // On a line of its own, after anything else shown, such as local echo.
        const std::string lines = (r->afterHex ? "" : "\r\n") + xfer::HexLines(data, size);
        r->afterHex = true;
        r->io.Output(r->io.context, lines.data(), lines.size());
    } else {
        r->afterHex = false;
        r->io.Output(r->io.context, data, size);
    }
}

Running* Active() {
    void* context = nullptr;
    if (!plugin::Host()->GetActiveSession(plugin::Host()->host, &context, [](void* c, const TnActiveSession* s) {
            *static_cast<void**>(c) = s->sessionContext;
        }))
        return nullptr;
    for (Running* r : g_running)
        if (context && r->io.context == context) return r;
    return nullptr;
}

std::string ProfileId(const TelnetHost& h) { return "host:" + h.name; }

const TelnetHost* FindHost(const std::string& profileId) {
    for (const TelnetHost& h : g_hosts)
        if (ProfileId(h) == profileId) return &h;
    return nullptr;
}

void Reload(bool tell) {
    std::vector<std::string> warnings;
    g_hosts = LoadTelnetHosts(plugin::Setting("telnetHosts"), plugin::Setting("hosts"), &warnings, &g_legacy);
    if (tell) plugin::Warn(warnings);
}

bool Save(std::string& error) {
    Json list = Json::MakeArray();
    for (const TelnetHost& h : g_hosts) list.push(TelnetHostToJson(h));
    if (!plugin::SaveSetting("telnetHosts", list, &error)) return false;
    if (g_legacy) {
        if (!plugin::SaveSetting("hosts", WithoutTelnetHosts(plugin::Setting("hosts")), &error)) return false;
        g_legacy = false;
    }
    return true;
}

void EditHosts(HWND owner, bool addOne) {
    std::vector<TelnetHost> hosts = g_hosts;
    if (!EditTelnetHosts(owner, hosts, addOne)) return;
    g_hosts = hosts;
    std::string error;
    if (!Save(error)) plugin::ErrorBanner("The telnet hosts couldn't be saved: " + error, 6000, kHelpSettingsFile);
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "telnet");
}

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    xfer::OpenFailures();
    Reload(true);
    return 1;
}

void Unload() {
    // The host closes the sessions first; any left are closed here. A connection thread still looking up a name keeps
    // the DLL loaded until it has finished, and calls nothing once closed.
    for (Running* r : std::vector<Running*>(g_running.begin(), g_running.end())) {
        r->transfers->Stop();
        r->client->Close();
        delete r;
    }
    g_running.clear();
    xfer::Failures().mailbox.Close();
    g_hosts.clear();
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    const TnSection s{"Telnet", kColor, "No telnet hosts"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    for (const TelnetHost& h : g_hosts) {
        const std::string id = ProfileId(h), name = "Telnet: " + h.name;
        TnProfile p{};
        p.id = id.c_str();
        p.name = name.c_str();
        p.section = "Telnet";
        p.kind = "telnet";
        p.color = kColor;
        p.sessionName = h.name.c_str();
        p.flags = TN_PROFILE_PLUGIN_SESSION | (h.production ? TN_PROFILE_PRODUCTION : 0);
        p.timezone = h.timezone.empty() ? nullptr : h.timezone.c_str();
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;  // null: nothing to do
    if (std::string(section) != "Telnet") return;
    const TnMenuItem item{"add", "Add a host...", nullptr};
    add(context, &item);
}

void MenuItemChosen(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "add") EditHosts(plugin::MainWindow(), true);
}

int OpenSession(const char* profileId, const char*, int cols, int rows, const TnSessionIo* io, TnSession* out,
                char* error, size_t errorSize) {
    if (!profileId || !io || !out) return 0;  // null: nothing to do
    const TelnetHost* host = FindHost(profileId);
    if (!host) {
        plugin::CopyOut("That telnet host is no longer saved.", error, errorSize);
        return 0;
    }
    auto* r = new Running;
    r->io = *io;
    r->transfers = std::make_unique<xfer::Runner>(
        [r](const std::string& bytes) { r->client->WriteRaw(bytes); },
        [r](const std::string& text) { r->io.Output(r->io.context, text.data(), text.size()); });
    if (xfer::AutoZmodem()) r->transfers->SetAutoReceive(xfer::ReceiveFolder());
    r->transfers->SetOnFailure(xfer::TellOfFailure);
    r->client = std::make_unique<TelnetClient>(
        host->host, host->port, [r](const char* data, size_t size) { Arrived(r, data, size); },
        [r](int code) {
            r->transfers->Cancel("The connection closed.");
            r->io.Exited(r->io.context, code);
        });
    r->client->SetNoticeHandler([r](const char* data, size_t size) {
        r->afterHex = false;
        r->io.Output(r->io.context, data, size);
    });
    if (!r->client->Start(cols, rows)) {
        delete r;
        plugin::CopyOut("The connection couldn't be started.", error, errorSize);
        return 0;
    }
    g_running.insert(r);
    out->self = r;
    out->Write = [](void* self, const char* data, size_t size) {
        auto* r = static_cast<Running*>(self);
        const std::string typed(data, size);
        if (r->transfers->Busy()) {
            if (typed.find('\x03') != std::string::npos || typed == "\x1b") r->transfers->Cancel("Cancelled.");
            return;
        }
        r->client->Write(typed);
    };
    out->Resize = [](void* self, int c, int rw) { static_cast<Running*>(self)->client->Resize(c, rw); };
    out->Close = [](void* self) {
        auto* r = static_cast<Running*>(self);
        r->transfers->Stop();
        r->client->Close();
        g_running.erase(r);
        delete r;
    };
    return 1;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand hosts{"hosts", "Telnet Hosts...", nullptr};
    add(context, &hosts);
    xfer::AddTransferCommands("Telnet", context, add);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "hosts") return EditHosts(plugin::MainWindow(), false);
    Running* r = Active();
    if (!r) return plugin::HelpBanner("Switch to a telnet session first.", 4000, HelpAt{"File transfers"});
    xfer::RunTransferCommand(id, *r->transfers, r->hex, r->client->alive());
}

void ShowSettings(void* owner) { EditHosts(static_cast<HWND>(owner), false); }

void SettingsChanged() {
    Reload(true);
    for (Running* r : g_running) r->transfers->SetAutoReceive(xfer::AutoZmodem() ? xfer::ReceiveFolder() : std::filesystem::path());
}

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Saved Telnet hosts", std::to_string(g_hosts.size())});
    for (const TelnetHost& h : g_hosts) {
        std::string v = h.host + ":" + std::to_string(h.port);
        if (h.production) v += "  [PROD]";
        if (!h.timezone.empty()) v += "  (" + h.timezone + ")";
        items.push_back({"Host: " + h.name, std::move(v)});
    }
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"manage", "Manage Telnet Hosts..."},
        {"add", "Add Telnet Host..."},
    };
    plugin::ProvideSettingsTab(
        context, provide, "Telnet",
        "Saved Telnet devices with X/Y/ZMODEM file transfers, hex view, Production warnings, and per-host timezones.",
        "Hosts are stored under \"telnetHosts\" in settings.json.", items, actions);
}

int RunSettingsAction(const char* actionId, void* owner) {
    if (!actionId) return 0;
    HWND w = owner ? static_cast<HWND>(owner) : plugin::MainWindow();
    const std::string id(actionId);
    if (id == "manage") { EditHosts(w, false); return 1; }
    if (id == "add") { EditHosts(w, true); return 1; }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "telnet",
    "Telnet",
    "Sessions with saved telnet hosts, for switches, routers and other equipment that doesn't speak SSH; files sent "
    "and received with XMODEM, YMODEM and ZMODEM; and bytes received shown in hex.",
    "1.0",
    Load,
    nullptr,
    Unload,
    Sections,
    Profiles,
    SectionMenu,
    MenuItemChosen,
    nullptr,
    OpenSession,
    Commands,
    RunCommand,
    ShowSettings,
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
