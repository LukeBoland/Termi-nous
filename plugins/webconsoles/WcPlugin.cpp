// The Web Consoles plugin: saved web pages, for quick access to the management pages of routers, NAS boxes,
// hypervisors, iLO/iDRAC, Home Assistant and the like, each opened in a Termi-nous pane with Edge WebView2 (sign-ins
// remembered, Back/Reload/Home toolbar). Pages can be marked Production, have a timezone, and accept their own
// server's untrusted certificate. Replaces the Home Assistant plugin, whose dashboards it takes over.
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "WcCore.h"
#include "WcDialog.h"
#include "WcView.h"

namespace {

using namespace tn;
using namespace tn::wc;

constexpr char kPluginId[] = "webconsoles";
constexpr char kSection[] = "Web Consoles";
constexpr uint32_t kColor = 0x18BCF2;
constexpr char kAsk[] = "?ask";
constexpr char kPagePrefix[] = "page:";

std::vector<WebConsole> g_pages;
std::vector<std::string> g_ids, g_names;  // kept alive for Profiles

bool SavePages(const std::vector<WebConsole>& pages, std::string* error) {
    Json arr = Json::MakeArray();
    for (const WebConsole& p : pages) arr.push(WebConsoleToJson(p));
    return plugin::SaveSetting(kSettingsKey, arr, error);
}

void Reload(bool tell) {
    std::vector<std::string> warnings;
    const Json saved = plugin::Setting(kSettingsKey);
    if (saved.isNull()) {
        // First start since the Home Assistant plugin became Web Consoles: take its dashboards over, once.
        const Json old = plugin::Setting(kLegacySettingsKey);
        g_pages = MigrateHomeAssistantDashboards(old, &warnings);
        if (!g_pages.empty()) {
            std::string error;
            if (SavePages(g_pages, &error))
                warnings.insert(warnings.begin(), "Your Home Assistant dashboards are now listed under Web Consoles.");
            else
                warnings.insert(warnings.begin(), "The Home Assistant dashboards couldn't be saved as web consoles: " +
                                                      error);
        }
    } else {
        g_pages = LoadWebConsoles(saved, &warnings);
    }
    if (tell && !warnings.empty()) plugin::Banner(warnings.front(), 6000);
}

void EditPages(bool addOne) {
    std::vector<WebConsole> list = g_pages;
    if (!EditWebConsoles(plugin::MainWindow(), list, addOne)) return;
    std::string error;
    if (!SavePages(list, &error)) {
        plugin::Banner("The web consoles couldn't be saved: " + error, 6000);
        return;
    }
    g_pages = std::move(list);
    plugin::Host()->ContributionsChanged(plugin::Host()->host, kPluginId);
}

struct Running {
    TnSessionIo io{};
    std::unique_ptr<WebConsoleView> view;
};
std::set<Running*> g_running;

Running* ActiveRunning() {
    void* context = nullptr;
    plugin::Host()->GetActiveSession(plugin::Host()->host, &context, [](void* c, const TnActiveSession* s) {
        if (s && s->pluginId && std::string(s->pluginId) == kPluginId) *static_cast<void**>(c) = s->sessionContext;
    });
    for (Running* r : g_running)
        if (context && r->io.context == context) return r;
    return nullptr;
}

int StartPage(const WebConsole& page, const TnSessionIo* io, TnSession* out, char* error, size_t errorSize) {
    auto* r = new Running;
    r->io = *io;
    r->view = std::make_unique<WebConsoleView>(page, [r](const std::string& text) {
        if (r->io.Output) {
            const std::string line = "\x1b[90m" + text + "\x1b[0m\r\n";
            r->io.Output(r->io.context, line.data(), line.size());
        }
    });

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
    g_pages.clear();
    g_ids.clear();
    g_names.clear();
    WebConsoleView::UnregisterWindowClass();
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    if (!add) return;
    const TnSection s{kSection, kColor, "Save the web pages you manage things with: routers, NAS, hypervisors, iLO/iDRAC"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    if (!add) return;
    g_ids.clear();
    g_names.clear();
    for (const WebConsole& p : g_pages) {
        g_ids.push_back(kPagePrefix + p.name);
        g_names.push_back(p.name);
    }
    g_ids.push_back("open");
    g_names.push_back("Web Page");

    for (size_t i = 0; i < g_ids.size(); ++i) {
        const bool isQuick = g_ids[i] == "open";
        const WebConsole* page = (!isQuick && i < g_pages.size()) ? &g_pages[i] : nullptr;
        TnProfile p{};
        p.id = g_ids[i].c_str();
        p.name = g_names[i].c_str();
        p.section = kSection;
        p.kind = "web";  // the pane badge says WEB
        p.icon = "\xF0\x9F\x8C\x90";  // 🌐
        p.color = kColor;
        p.sessionName = isQuick ? "Web Page" : g_names[i].c_str();
        p.flags = TN_PROFILE_PLUGIN_SESSION | (isQuick ? TN_PROFILE_CHOOSE_VARIANT : 0) |
                  (page && page->production ? TN_PROFILE_PRODUCTION : 0);
        p.timezone = page && !page->timezone.empty() ? page->timezone.c_str() : nullptr;
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;
    if (std::string(section) != kSection) return;
    const TnMenuItem addPage{"add", "Add a web console...", nullptr};
    add(context, &addPage);
    const TnMenuItem manage{"manage", "Web Consoles...", nullptr};
    add(context, &manage);
}

void MenuItemChosen(const char* id) {
    if (!id) return;
    const std::string s = id;
    if (s == "add") EditPages(true);
    else if (s == "manage") EditPages(false);
}

void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!add) return;
    const TnMenuItem ask{kAsk, "Open a web page...", nullptr};
    add(context, &ask);
}

int VariantChosen(const char*, char* variant, size_t size) {
    if (!variant) return 0;
    if (std::string(variant) != kAsk) return 1;
    std::string url;
    if (!AskWebConsoleUrl(plugin::MainWindow(), url)) return 0;
    plugin::CopyOut(url, variant, size);
    return 1;
}

int OpenSession(const char* profileId, const char* variant, int, int, const TnSessionIo* io, TnSession* out,
                char* error, size_t errorSize) {
    if (!profileId || !io || !out) return 0;
    const std::string id = profileId;
    if (id == "open") {
        WebConsole page;
        page.url = variant ? NormalizeUrl(variant) : std::string();
        page.name = page.url;
        const std::string err = ValidateWebConsole(page);
        if (!err.empty()) {
            plugin::CopyOut(err, error, errorSize);
            return 0;
        }
        return StartPage(page, io, out, error, errorSize);
    }
    for (const WebConsole& page : g_pages) {
        if (id == kPagePrefix + page.name) return StartPage(page, io, out, error, errorSize);
    }
    plugin::CopyOut("That web console is no longer saved.", error, errorSize);
    return 0;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    if (!add) return;
    const TnCommand manage{"manage", "Web Consoles...", nullptr};
    add(context, &manage);
    const TnCommand reload{"reload", "Web Consoles: Reload Active Page", nullptr};
    add(context, &reload);
}

void RunCommand(const char* id) {
    if (!id) return;
    const std::string s = id;
    if (s == "manage") {
        EditPages(false);
    } else if (s == "reload") {
        if (Running* r = ActiveRunning()) r->view->Reload();
        else plugin::Banner("The active pane isn't a web console.", 4000);
    }
}

void ShowSettings(void*) { EditPages(false); }

void SettingsChanged() { Reload(true); }

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Saved pages", std::to_string(g_pages.size())});
    for (const WebConsole& p : g_pages) {
        std::string v = p.url;
        if (p.acceptUntrustedCertificate) v += "  [untrusted certificate allowed]";
        if (p.production) v += "  [PROD]";
        if (!p.timezone.empty()) v += "  (" + p.timezone + ")";
        items.push_back({p.name, std::move(v)});
    }
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"manage", "Manage Web Consoles..."},
        {"add", "Add Web Console..."},
    };
    plugin::ProvideSettingsTab(
        context, provide, "Web Consoles",
        "Web pages for managing things (routers, NAS, hypervisors, iLO/iDRAC, Home Assistant), each opened in a pane "
        "with Edge WebView2, with Production flags, timezones and an opt-in for self-signed certificates.",
        "Stored under \"webConsoles\" in settings.json.", items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId) return 0;
    const std::string id(actionId);
    if (id == "manage") { EditPages(false); return 1; }
    if (id == "add") { EditPages(true); return 1; }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    kPluginId,
    "Web Consoles",
    "Saved web pages for quick access to web management systems, each opened in a pane with Edge WebView2, "
    "with Production warnings, remote timezones and an opt-in for self-signed certificates.",
    "2.0",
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
