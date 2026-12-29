// The RCON plugin: interactive Source RCON game server consoles (Minecraft Java, Valve Source, CS2, Factorio, Ark,
// Palworld, etc.) inside Termi-nous terminal panes, with command history, colour-code translation, saved credentials,
// Production warnings, and remote timezone display.
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "RconClient.h"
#include "RconCore.h"
#include "RconDialog.h"

namespace {

using namespace tn;
using namespace tn::rcon;

constexpr char kSection[] = "RCON";
constexpr uint32_t kColor = 0x10B981;
constexpr char kAsk[] = "?ask";

std::vector<RconServer> g_servers;
std::vector<std::string> g_ids, g_names;  // kept alive for Profiles

void Reload(bool tell) {
    std::vector<std::string> warnings;
    g_servers = LoadRconServers(plugin::Hosts(), &warnings);
    if (tell) plugin::Warn(warnings);
}

void EditServers(bool addOne) {
    std::vector<RconServer> servers = g_servers;
    if (!EditRconServers(plugin::MainWindow(), servers, addOne)) return;
    Json list = Json::MakeArray();
    for (const RconServer& s : servers) list.push(RconServerToJson(s));
    std::string error;
    if (!plugin::SaveHosts(list, &error)) {
        plugin::ErrorBanner("The RCON servers couldn't be saved: " + error, 6000, kHelpSettingsFile);
        return;
    }
    g_servers = std::move(servers);
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "rcon");
}

struct Running {
    TnSessionIo io{};
    std::unique_ptr<RconClient> client;
};
std::set<Running*> g_running;

bool ParseVariantTarget(const std::string& variant, std::string& host, int& port) {
    if (variant.empty()) return false;
    auto digits = [](const std::string& p) {
        return !p.empty() && p.size() <= 5 && std::all_of(p.begin(), p.end(), [](char c) { return c >= '0' && c <= '9'; });
    };
    port = 25575;
    if (variant.front() == '[') {
        const size_t close = variant.find(']');
        if (close == std::string::npos || close == 1) return false;
        host = variant.substr(0, close + 1);  // the brackets stay: that's how an IPv6 host is checked and saved
        if (close + 1 < variant.size()) {
            if (variant[close + 1] != ':' || !digits(variant.substr(close + 2))) return false;
            port = std::atoi(variant.substr(close + 2).c_str());
        }
    } else {
        const size_t colon = variant.rfind(':');
        if (colon != std::string::npos && variant.find(':') == colon) {
            host = variant.substr(0, colon);
            if (!digits(variant.substr(colon + 1))) return false;
            port = std::atoi(variant.substr(colon + 1).c_str());
        } else if (colon != std::string::npos) {
            host = "[" + variant + "]";  // a bare IPv6 address, with no port
        } else {
            host = variant;
        }
    }
    RconServer probe;
    probe.name = host;
    probe.host = host;
    probe.port = port;
    return ValidateRconServer(probe).empty();
}

int StartSession(const RconServer server,  // a copy: asking for the password lets the list change
                  const TnSessionIo* io, TnSession* out, char* error, size_t errorSize) {
    std::string password;
    if (!server.passwordFrom.empty()) {
        std::string problem;
        if (!plugin::ReadSavedPassword(server.passwordFrom, "to connect to RCON server " + server.name, nullptr,
                                       password, problem)) {
            plugin::CopyOut(problem.empty() ? "Could not read the saved RCON password." : problem, error, errorSize);
            return 0;
        }
    } else {
        const std::string label = server.name + " (" + server.host + ":" + std::to_string(server.port) + ")";
        if (!AskRconPassword(plugin::MainWindow(), label, password)) {
            plugin::CopyOut("Connection cancelled.", error, errorSize);
            return 0;
        }
    }

    auto* r = new Running;
    r->io = *io;
    r->client = std::make_unique<RconClient>(
        server, std::move(password),
        [r](const char* data, size_t size) {
            if (r->io.Output) r->io.Output(r->io.context, data, size);
        },
        [r](int code) {
            if (r->io.Exited) r->io.Exited(r->io.context, code);
        });
    r->client->Start();
    g_running.insert(r);

    out->self = r;
    out->Write = [](void* self, const char* data, size_t size) {
        auto* r = static_cast<Running*>(self);
        if (r && r->client && data) r->client->Write(data, size);
    };
    out->Resize = [](void*, int, int) {};
    out->Close = [](void* self) {
        auto* r = static_cast<Running*>(self);
        if (!r) return;
        if (r->client) r->client->Close();
        r->client.reset();
        g_running.erase(r);
        delete r;
    };
    return 1;
}

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    Reload(true);
    return 1;
}

void Unload() {
    for (Running* r : std::vector<Running*>(g_running.begin(), g_running.end())) {
        if (r->client) r->client->Close();
        r->client.reset();
        delete r;
    }
    g_running.clear();
    g_servers.clear();
    g_ids.clear();
    g_names.clear();
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    if (!add) return;
    const TnSection s{kSection, kColor, "Connect to Minecraft, Source, Factorio, CS2, or Ark RCON consoles"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    if (!add) return;
    g_ids.clear();
    g_names.clear();
    for (const RconServer& s : g_servers) {
        g_ids.push_back("server:" + s.name);
        g_names.push_back(s.name);
    }
    g_ids.push_back("connect");
    g_names.push_back("RCON Connection");

    for (size_t i = 0; i < g_ids.size(); ++i) {
        const bool connect = g_ids[i] == "connect";
        const RconServer* srv = (!connect && i < g_servers.size()) ? &g_servers[i] : nullptr;
        TnProfile p{};
        p.id = g_ids[i].c_str();
        p.name = g_names[i].c_str();
        p.section = kSection;
        p.kind = "rcon";
        p.icon = "\xF0\x9F\x8E\xAE";  // 🎮
        p.color = kColor;
        p.sessionName = connect ? "RCON" : g_names[i].c_str();
        p.flags = TN_PROFILE_PLUGIN_SESSION | (connect ? TN_PROFILE_CHOOSE_VARIANT : 0) |
                  (srv && srv->production ? TN_PROFILE_PRODUCTION : 0);
        p.timezone = srv && !srv->timezone.empty() ? srv->timezone.c_str() : nullptr;
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;
    if (std::string(section) != kSection) return;
    const TnMenuItem addSrv{"add", "Add an RCON server...", nullptr};
    add(context, &addSrv);
    const TnMenuItem manage{"manage", "RCON Servers...", nullptr};
    add(context, &manage);
}

void MenuItemChosen(const char* id) {
    if (!id) return;
    const std::string s = id;
    if (s == "add") EditServers(true);
    else if (s == "manage") EditServers(false);
}

void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!add) return;
    const TnMenuItem ask{kAsk, "Another game server...", nullptr};
    add(context, &ask);
}

int VariantChosen(const char*, char* variant, size_t size) {
    if (!variant) return 0;
    if (std::string(variant) != kAsk) return 1;
    std::string host;
    int port = 25575;
    if (!AskRconAddress(plugin::MainWindow(), host, port)) return 0;
    const std::string addr =
        (host.find(':') != std::string::npos ? "[" + host + "]" : host) + ":" + std::to_string(port);
    plugin::CopyOut(addr, variant, size);
    return 1;
}

int OpenSession(const char* profileId, const char* variant, int, int, const TnSessionIo* io, TnSession* out,
                char* error, size_t errorSize) {
    if (!profileId || !io || !out) return 0;
    const std::string id = profileId;
    if (id == "connect") {
        std::string host;
        int port = 25575;
        if (!variant || !ParseVariantTarget(variant, host, port)) {
            plugin::CopyOut("Choose a game server address (host:port) to connect to.", error, errorSize);
            return 0;
        }
        RconServer s;
        s.name = host + ":" + std::to_string(port);
        s.host = host;
        s.port = port;
        s.game = (port == 27015) ? "source" : "minecraft";
        s.colorCodes = true;
        return StartSession(s, io, out, error, errorSize);
    }
    for (const RconServer& s : g_servers) {
        if (id == "server:" + s.name) return StartSession(s, io, out, error, errorSize);
    }
    plugin::CopyOut("That RCON server is no longer saved.", error, errorSize);
    return 0;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    if (!add) return;
    const TnCommand servers{"servers", "RCON Servers...", nullptr};
    add(context, &servers);
}

void RunCommand(const char* id) {
    if (!id) return;
    if (std::string(id) == "servers") EditServers(false);
}

void ShowSettings(void*) { EditServers(false); }

void SettingsChanged() { Reload(true); }

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Saved RCON servers", std::to_string(g_servers.size())});
    for (const RconServer& s : g_servers) {
        std::string v = s.host + ":" + std::to_string(s.port) + "  (" + s.game + ")";
        if (s.production) v += "  [PROD]";
        if (!s.timezone.empty()) v += "  (" + s.timezone + ")";
        items.push_back({"Server: " + s.name, std::move(v)});
    }
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"manage", "Manage RCON Servers..."},
        {"add", "Add RCON Server..."},
    };
    plugin::ProvideSettingsTab(
        context, provide, "RCON",
        "Saved Source RCON game servers (Minecraft, CS2, Valve Source, Factorio, Ark, Palworld) with colour translation, Production warnings, and per-server timezones.",
        "Stored under \"rconServers\" in settings.json; passwords stay in Secret Vault or Credential Manager.",
        items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId) return 0;
    const std::string id(actionId);
    if (id == "manage") { EditServers(false); return 1; }
    if (id == "add") { EditServers(true); return 1; }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "rcon",
    "RCON",
    "Interactive Source RCON consoles for game servers (Minecraft, Valve Source, CS2, Factorio, Ark, Palworld), "
    "with command history, colour-code translation, saved passwords, Production warnings, and remote timezones.",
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
    nullptr,  // BarMarkClicked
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
