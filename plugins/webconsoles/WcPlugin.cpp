// The Web Consoles plugin: saved web pages, for quick access to the management pages of routers, NAS boxes,
// hypervisors, iLO/iDRAC, Home Assistant and the like, each opened in a Termi-nous pane with Edge WebView2 (sign-ins
// remembered, Back/Reload/Home toolbar). Pages can be marked Production, have a timezone, and accept their own
// server's untrusted certificate; a server on the local network has its untrusted certificate accepted anyway (unless
// that is turned off). Each page's favicon is saved when it loads and shown beside it in the section's menu.
#include <windows.h>
#include <shlobj.h>

#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "WcCore.h"
#include "WcDialog.h"
#include "WcView.h"
#include "Utf.h"

namespace {

using namespace tn;
using namespace tn::wc;

constexpr char kPluginId[] = "webconsoles";
constexpr char kSection[] = "Web Consoles";
constexpr uint32_t kColor = 0x18BCF2;
constexpr char kAsk[] = "?ask";
constexpr char kPagePrefix[] = "page:";

std::vector<WebConsole> g_pages;
bool g_acceptLocalNetwork = true;
std::vector<std::string> g_ids, g_names, g_icons;  // kept alive for Profiles

// %LOCALAPPDATA%\Termi-nous\WebConsoles\Favicons, made when first needed; empty if there's no such folder.
std::wstring FaviconFolder() {
    wchar_t local[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return {};
    std::wstring dir = std::wstring(local) + L"\\Termi-nous\\WebConsoles\\Favicons";
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    return dir;
}

std::wstring FaviconPath(const WebConsole& page) {
    const std::wstring dir = FaviconFolder();
    return dir.empty() ? std::wstring() : dir + L"\\" + Utf8ToWide(FaviconFileName(page));
}

// Saves a page's favicon unless it's already the one saved, then has the menus show it.
void SaveFavicon(const WebConsole& page, const std::string& png) {
    const std::wstring path = FaviconPath(page);
    if (path.empty()) return;
    {
        std::ifstream in(path, std::ios::binary);
        const std::string saved((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (in.good() || in.eof())
            if (saved == png) return;
    }
    const std::wstring temp = path + L".part";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(png.data(), static_cast<std::streamsize>(png.size()));
        if (!out) return;
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(temp.c_str());
        return;
    }
    if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, kPluginId);
}

bool SavePages(const std::vector<WebConsole>& pages, std::string* error) {
    Json arr = Json::MakeArray();
    for (const WebConsole& p : pages) arr.push(WebConsoleToJson(p));
    return plugin::SaveSetting(kSettingsKey, arr, error);
}

void Reload(bool tell) {
    std::vector<std::string> warnings;
    g_pages = LoadWebConsoles(plugin::Setting(kSettingsKey), &warnings);
    g_acceptLocalNetwork = plugin::Setting(kAcceptLocalNetworkKey).asBool(true);
    if (tell) plugin::Warn(warnings);
}

void EditPages(bool addOne) {
    std::vector<WebConsole> list = g_pages;
    bool acceptLocalNetwork = g_acceptLocalNetwork;
    if (!EditWebConsoles(plugin::MainWindow(), list, acceptLocalNetwork, addOne)) return;
    std::string error;
    if (!SavePages(list, &error)) {
        plugin::ErrorBanner("The web consoles couldn't be saved: " + error, 6000, kHelpSettingsFile);
        return;
    }
    if (acceptLocalNetwork != g_acceptLocalNetwork &&
        !plugin::SaveSetting(kAcceptLocalNetworkKey, Json(acceptLocalNetwork), &error)) {
        plugin::ErrorBanner("The web consoles' certificate setting couldn't be saved: " + error, 6000, kHelpSettingsFile);
        return;
    }
    g_acceptLocalNetwork = acceptLocalNetwork;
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

// `saved`: one of the saved pages, whose favicon is kept for its menu entry (not an address opened once).
int StartPage(const WebConsole& page, bool saved, const TnSessionIo* io, TnSession* out, char* error,
              size_t errorSize) {
    auto* r = new Running;
    r->io = *io;
    WebConsoleView::OnFavicon onFavicon;
    if (saved) onFavicon = [page](const std::string& png) { SaveFavicon(page, png); };
    r->view = std::make_unique<WebConsoleView>(
        page,
        [r](const std::string& text) {
            if (r->io.Output) {
                const std::string line = "\x1b[90m" + text + "\x1b[0m\r\n";
                r->io.Output(r->io.context, line.data(), line.size());
            }
        },
        [] { return g_acceptLocalNetwork; }, std::move(onFavicon));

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
    g_icons.clear();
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
    g_icons.clear();
    for (const WebConsole& p : g_pages) {
        g_ids.push_back(kPagePrefix + p.name);
        g_names.push_back(p.name);
        const std::wstring icon = FaviconPath(p);
        g_icons.push_back(!icon.empty() && GetFileAttributesW(icon.c_str()) != INVALID_FILE_ATTRIBUTES
                              ? WideToUtf8(icon)
                              : std::string());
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
        p.iconFile = page && !g_icons[i].empty() ? g_icons[i].c_str() : nullptr;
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
        return StartPage(page, false, io, out, error, errorSize);
    }
    for (const WebConsole& page : g_pages) {
        if (id == kPagePrefix + page.name) return StartPage(page, true, io, out, error, errorSize);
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
        else plugin::HelpBanner("The active pane isn't a web console.", 4000, HelpAt{"How to use each function"});
    }
}

void ShowSettings(void*) { EditPages(false); }

void SettingsChanged() { Reload(true); }

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Saved pages", std::to_string(g_pages.size())});
    items.push_back({"Local network certificates",
                     g_acceptLocalNetwork ? "accepted without a warning" : "refused unless the page allows its own"});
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
        "Stored under \"webConsoles\" in settings.json; \"webConsolesAcceptLocalNetworkCertificates\": false stops "
        "accepting local network servers' untrusted certificates. Favicons are kept in "
        "%LOCALAPPDATA%\\Termi-nous\\WebConsoles\\Favicons.",
        items, actions);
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
