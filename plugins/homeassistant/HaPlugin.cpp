// The Home Assistant Dashboards plugin: embeds interactive Home Assistant Lovelace dashboards directly inside
// Termi-nous panes using Edge WebView2 (persistent login cookies, Back/Reload/Home toolbar), plus REST API
// Quick Control for entities via a saved Long-Lived Access Token, Production warnings, and remote timezones.
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "HaCore.h"
#include "HaDialog.h"
#include "HaView.h"

namespace {

using namespace tn;
using namespace tn::ha;

constexpr char kSection[] = "Home Assistant";
constexpr uint32_t kColor = 0x18BCF2;
constexpr char kAsk[] = "?ask";

std::vector<HaDashboard> g_dashboards;
std::vector<std::string> g_ids, g_names;  // kept alive for Profiles

void Reload(bool tell) {
    std::vector<std::string> warnings;
    g_dashboards = LoadHaDashboards(plugin::Setting("homeAssistantDashboards"), &warnings);
    if (tell && !warnings.empty()) plugin::Banner(warnings.front(), 6000);
}

void EditDashboards(bool addOne) {
    std::vector<HaDashboard> list = g_dashboards;
    if (!EditHaDashboards(plugin::MainWindow(), list, addOne)) return;
    Json arr = Json::MakeArray();
    for (const HaDashboard& d : list) arr.push(HaDashboardToJson(d));
    std::string error;
    if (!plugin::SaveSetting("homeAssistantDashboards", arr, &error)) {
        plugin::Banner("The Home Assistant dashboards couldn't be saved: " + error, 6000);
        return;
    }
    g_dashboards = std::move(list);
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "homeassistant");
}

void OpenQuickControlFor(const HaDashboard& d) {
    std::string token;
    if (!d.token.empty()) {
        token = d.token;
    } else if (!d.tokenFrom.empty()) {
        std::string problem;
        if (!plugin::ReadSavedPassword(d.tokenFrom, "for Home Assistant (" + d.name + ")", nullptr, token, problem)) {
            plugin::Banner(problem.empty() ? "Could not read the Home Assistant access token." : problem, 6000);
            return;
        }
    } else {
        plugin::Banner("Configure a Long-Lived Access Token on \"" + d.name + "\" to use Quick Control.", 6000);
        return;
    }
    ShowHaQuickControl(plugin::MainWindow(), d, token);
    SecureZeroMemory(token.data(), token.size());
}

struct Running {
    TnSessionIo io{};
    HaDashboard dashboard;
    std::unique_ptr<HaView> view;
};
std::set<Running*> g_running;

Running* ActiveRunning() {
    void* context = nullptr;
    plugin::Host()->GetActiveSession(plugin::Host()->host, &context, [](void* c, const TnActiveSession* s) {
        if (s && s->pluginId && std::string(s->pluginId) == "homeassistant") *static_cast<void**>(c) = s->sessionContext;
    });
    for (Running* r : g_running)
        if (context && r->io.context == context) return r;
    return nullptr;
}

int StartDashboard(const HaDashboard& d, const TnSessionIo* io, TnSession* out, char* error, size_t errorSize) {
    auto* r = new Running;
    r->io = *io;
    r->dashboard = d;
    r->view = std::make_unique<HaView>(
        d,
        [r](const std::string& text) {
            if (r->io.Output) {
                const std::string line = "\x1b[90m" + text + "\x1b[0m\r\n";
                r->io.Output(r->io.context, line.data(), line.size());
            }
        },
        [d]() { OpenQuickControlFor(d); });

    std::string problem;
    if (!r->view->Start(plugin::MainWindow(), problem)) {
        delete r;
        plugin::CopyOut(problem, error, errorSize);
        return 0;
    }
    plugin::Host()->EmbedWindow(plugin::Host()->host, r->io.context, r->view->window());
    g_running.insert(r);

    out->self = r;
    out->Write = [](void*, const char*, size_t) {};
    out->Resize = [](void*, int, int) {};
    out->Close = [](void* self) {
        auto* r = static_cast<Running*>(self);
        if (!r) return;
        if (r->view) r->view->Close();
        r->view.reset();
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
        if (r->view) r->view->Close();
        r->view.reset();
        delete r;
    }
    g_running.clear();
    for (HaDashboard& d : g_dashboards) SecureZeroMemory(d.token.data(), d.token.size());
    g_dashboards.clear();
    g_ids.clear();
    g_names.clear();
    HaView::UnregisterWindowClass();
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    if (!add) return;
    const TnSection s{kSection, kColor, "Open embedded Home Assistant Lovelace dashboards and quick entity controls"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    if (!add) return;
    g_ids.clear();
    g_names.clear();
    for (const HaDashboard& d : g_dashboards) {
        g_ids.push_back("dashboard:" + d.name);
        g_names.push_back(d.name);
    }
    g_ids.push_back("open");
    g_names.push_back("Home Assistant Dashboard");

    for (size_t i = 0; i < g_ids.size(); ++i) {
        const bool isQuick = g_ids[i] == "open";
        const HaDashboard* dash = (!isQuick && i < g_dashboards.size()) ? &g_dashboards[i] : nullptr;
        TnProfile p{};
        p.id = g_ids[i].c_str();
        p.name = g_names[i].c_str();
        p.section = kSection;
        p.kind = "homeassistant";
        p.icon = "\xF0\x9F\x8F\xA0";  // 🏠
        p.color = kColor;
        p.sessionName = isQuick ? "Home Assistant" : g_names[i].c_str();
        p.flags = TN_PROFILE_PLUGIN_SESSION | (isQuick ? TN_PROFILE_CHOOSE_VARIANT : 0) |
                  (dash && dash->production ? TN_PROFILE_PRODUCTION : 0);
        p.timezone = dash && !dash->timezone.empty() ? dash->timezone.c_str() : nullptr;
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;
    if (std::string(section) != kSection) return;
    const TnMenuItem addDash{"add", "Add a dashboard...", nullptr};
    add(context, &addDash);
    const TnMenuItem manage{"manage", "Home Assistant Dashboards...", nullptr};
    add(context, &manage);
    const TnMenuItem quick{"quick", "Quick Control (Entities)...", nullptr};
    add(context, &quick);
}

void MenuItemChosen(const char* id) {
    if (!id) return;
    const std::string s = id;
    if (s == "add") EditDashboards(true);
    else if (s == "manage") EditDashboards(false);
    else if (s == "quick") {
        if (Running* r = ActiveRunning()) {
            OpenQuickControlFor(r->dashboard);
        } else if (!g_dashboards.empty()) {
            OpenQuickControlFor(g_dashboards.front());
        } else {
            plugin::Banner("Add a Home Assistant dashboard with an access token first.", 5000);
        }
    }
}

void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!add) return;
    const TnMenuItem ask{kAsk, "Open a Home Assistant URL...", nullptr};
    add(context, &ask);
}

int VariantChosen(const char*, char* variant, size_t size) {
    if (!variant) return 0;
    if (std::string(variant) != kAsk) return 1;
    std::string url;
    if (!AskHaUrl(plugin::MainWindow(), url)) return 0;
    plugin::CopyOut(url, variant, size);
    return 1;
}

int OpenSession(const char* profileId, const char* variant, int, int, const TnSessionIo* io, TnSession* out,
                char* error, size_t errorSize) {
    if (!profileId || !io || !out) return 0;
    const std::string id = profileId;
    if (id == "open") {
        HaDashboard d;
        d.url = variant ? NormalizeBaseUrl(variant) : std::string();
        d.name = d.url;
        d.dashboardPath = "/lovelace/0";
        const std::string err = ValidateHaDashboard(d);
        if (!err.empty()) {
            plugin::CopyOut(err, error, errorSize);
            return 0;
        }
        return StartDashboard(d, io, out, error, errorSize);
    }
    for (const HaDashboard& d : g_dashboards) {
        if (id == "dashboard:" + d.name) return StartDashboard(d, io, out, error, errorSize);
    }
    plugin::CopyOut("That Home Assistant dashboard is no longer saved.", error, errorSize);
    return 0;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    if (!add) return;
    const TnCommand manage{"dashboards", "Home Assistant Dashboards...", nullptr};
    add(context, &manage);
    const TnCommand quick{"quick", "Home Assistant: Quick Control (Entities)...", nullptr};
    add(context, &quick);
    const TnCommand reload{"reload", "Home Assistant: Reload Active Dashboard", nullptr};
    add(context, &reload);
}

void RunCommand(const char* id) {
    if (!id) return;
    const std::string s = id;
    if (s == "dashboards") {
        EditDashboards(false);
    } else if (s == "quick") {
        if (Running* r = ActiveRunning()) {
            OpenQuickControlFor(r->dashboard);
        } else if (!g_dashboards.empty()) {
            OpenQuickControlFor(g_dashboards.front());
        } else {
            plugin::Banner("Add a Home Assistant dashboard with an access token first.", 5000);
        }
    } else if (s == "reload") {
        if (Running* r = ActiveRunning()) r->view->Reload();
        else plugin::Banner("The active pane isn't a Home Assistant dashboard.", 4000);
    }
}

void ShowSettings(void*) { EditDashboards(false); }

void SettingsChanged() { Reload(true); }

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Saved dashboards", std::to_string(g_dashboards.size())});
    for (const HaDashboard& d : g_dashboards) {
        std::string v = BuildDashboardUrl(d);
        if (!d.token.empty() || !d.tokenFrom.empty()) v += "  [token]";
        if (d.production) v += "  [PROD]";
        if (!d.timezone.empty()) v += "  (" + d.timezone + ")";
        items.push_back({"Dashboard: " + d.name, std::move(v)});
    }
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"manage", "Manage Dashboards..."},
        {"add", "Add Dashboard..."},
        {"quick", "Quick Control..."},
    };
    plugin::ProvideSettingsTab(
        context, provide, "Home Assistant",
        "Embedded Home Assistant Lovelace dashboards (Edge WebView2) and REST API Quick Control with per-dashboard Production flags and timezones.",
        "Stored under \"homeAssistantDashboards\" in settings.json; Long-Lived Access Tokens can be saved directly or referenced from Secret Vault / Credential Manager.",
        items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId) return 0;
    const std::string id(actionId);
    if (id == "manage") { EditDashboards(false); return 1; }
    if (id == "add") { EditDashboards(true); return 1; }
    if (id == "quick") {
        if (Running* r = ActiveRunning()) OpenQuickControlFor(r->dashboard);
        else if (!g_dashboards.empty()) OpenQuickControlFor(g_dashboards.front());
        else plugin::Banner("Add a Home Assistant dashboard with an access token first.", 5000);
        return 0;
    }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "homeassistant",
    "Home Assistant",
    "Embedded Home Assistant Lovelace dashboards (Edge WebView2) and REST API Quick Control for entities, "
    "with saved Long-Lived Access Tokens, Production warnings, and remote timezones.",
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
