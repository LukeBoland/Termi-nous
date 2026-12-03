// The Telnet plugin: sessions with saved telnet hosts.
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "Telnet.h"
#include "TelnetDialog.h"
#include "TelnetHosts.h"

namespace {

using namespace tn;

constexpr uint32_t kColor = 0x0E7490;

std::vector<TelnetHost> g_hosts;
bool g_legacy = false;  // some are still in the "hosts" list shared with SSH, which saving moves them out of

struct Running {
    std::unique_ptr<TelnetClient> client;
    TnSessionIo io{};
};
std::set<Running*> g_running;

std::string ProfileId(const TelnetHost& h) { return "host:" + h.name; }

const TelnetHost* FindHost(const std::string& profileId) {
    for (const TelnetHost& h : g_hosts)
        if (ProfileId(h) == profileId) return &h;
    return nullptr;
}

void Reload(bool tell) {
    std::vector<std::string> warnings;
    g_hosts = LoadTelnetHosts(plugin::Setting("telnetHosts"), plugin::Setting("hosts"), &warnings, &g_legacy);
    if (tell && !warnings.empty()) plugin::Banner(warnings.front(), 6000);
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
    if (!Save(error)) plugin::Banner("The telnet hosts couldn't be saved: " + error, 6000);
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "telnet");
}

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    Reload(true);
    return 1;
}

void Unload() {
    // The host closes the sessions first; any left are closed here. A connection thread still looking up a name keeps
    // the DLL loaded until it has finished, and calls nothing once closed.
    for (Running* r : std::vector<Running*>(g_running.begin(), g_running.end())) {
        r->client->Close();
        delete r;
    }
    g_running.clear();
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
        p.flags = TN_PROFILE_PLUGIN_SESSION;
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (std::string(section) != "Telnet") return;
    const TnMenuItem item{"add", "Add a host...", nullptr};
    add(context, &item);
}

void MenuItemChosen(const char* id) {
    if (std::string(id) == "add") EditHosts(plugin::MainWindow(), true);
}

int OpenSession(const char* profileId, const char*, int cols, int rows, const TnSessionIo* io, TnSession* out,
                char* error, size_t errorSize) {
    const TelnetHost* host = FindHost(profileId);
    if (!host) {
        plugin::CopyOut("That telnet host is no longer saved.", error, errorSize);
        return 0;
    }
    auto* r = new Running;
    r->io = *io;
    r->client = std::make_unique<TelnetClient>(
        host->host, host->port, [r](const char* data, size_t size) { r->io.Output(r->io.context, data, size); },
        [r](int code) { r->io.Exited(r->io.context, code); });
    if (!r->client->Start(cols, rows)) {
        delete r;
        plugin::CopyOut("The connection couldn't be started.", error, errorSize);
        return 0;
    }
    g_running.insert(r);
    out->self = r;
    out->Write = [](void* self, const char* data, size_t size) {
        static_cast<Running*>(self)->client->Write(std::string(data, size));
    };
    out->Resize = [](void* self, int c, int rw) { static_cast<Running*>(self)->client->Resize(c, rw); };
    out->Close = [](void* self) {
        auto* r = static_cast<Running*>(self);
        r->client->Close();
        g_running.erase(r);
        delete r;
    };
    return 1;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand hosts{"hosts", "Telnet Hosts...", nullptr};
    add(context, &hosts);
}

void RunCommand(const char* id) {
    if (std::string(id) == "hosts") EditHosts(plugin::MainWindow(), false);
}

void ShowSettings(void* owner) { EditHosts(static_cast<HWND>(owner), false); }

void SettingsChanged() { Reload(true); }

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "telnet",
    "Telnet",
    "Sessions with saved telnet hosts, for switches, routers and other equipment that doesn't speak SSH.",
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
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
