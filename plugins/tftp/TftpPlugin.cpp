// The TFTP server plugin: a window to serve a folder over TFTP, a mark on the tab bar while it runs, and banners
// when transfers end with the window closed.
#include <map>
#include <memory>

#include "../PluginKit.h"
#include "Tftp.h"
#include "TftpWindow.h"
#include "Utf.h"

namespace {

using namespace tn;

struct State {
    plugin::Mailbox mailbox;  // the server's threads wake the window thread through it
    std::unique_ptr<TftpServer> server;
    TftpWindow window;
    std::map<uint64_t, bool> told;  // transfers whose end has been shown
    bool marked = false;
};
State* g = nullptr;

TftpSettings LoadSettings() {
    TftpSettings s;
    const Json j = plugin::Setting("tftp");
    s.folder = Utf8ToWide(j["folder"].asString());
    s.address = j["address"].asString(s.address);
    s.port = j["port"].asInt(s.port);
    s.allowUploads = j["allowUploads"].asBool(s.allowUploads);
    s.allowOverwrite = j["allowOverwrite"].asBool(s.allowOverwrite);
    if (s.port < 1 || s.port > 65535) s.port = 69;
    return s;
}

void SaveSettings(const TftpSettings& s) {
    Json j = Json::MakeObject();
    j.set("folder", WideToUtf8(s.folder));
    j.set("address", s.address);
    j.set("port", s.port);
    j.set("allowUploads", s.allowUploads);
    j.set("allowOverwrite", s.allowOverwrite);
    std::string error;
    if (!plugin::SaveSetting("tftp", j, &error)) plugin::ErrorBanner("The TFTP settings couldn't be saved: " + error, 6000, kHelpSettingsFile);
}

// What the server is doing now: the mark on the tab bar, the window, and banners for transfers that ended.
void Poll(WPARAM, LPARAM) {
    if (!g) return;
    const bool running = g->server->running();
    if (running != g->marked) {
        g->marked = running;
        const TnHostApi* h = plugin::Host();
        h->SetBarMark(h->host, "tftp", "server", "TFTP", 0x15803D, running ? 1 : 0);
    }
    g->window.Refresh();
    HWND w = g->window.hwnd();
    const bool watching = w && IsWindowVisible(w) && !IsIconic(w);
    for (const TftpTransfer& t : g->server->Transfers()) {
        if (t.state == TftpTransfer::Running || g->told[t.id]) continue;
        g->told[t.id] = true;
        if (t.state == TftpTransfer::Failed) LogError("TFTP: " + t.file + " for " + t.peer, t.message);
        if (watching) continue;
        const std::string what = t.upload ? "received " + t.file + " from " + t.peer : "sent " + t.file + " to " + t.peer;
        if (t.state == TftpTransfer::Done) plugin::Banner("TFTP: " + what, 6000);
        else plugin::HelpBanner("TFTP: " + t.file + " for " + t.peer + " failed. " + t.message, 6000, kHelpTrouble);
    }
}

void OpenWindow() {
    if (!g) return;
    g->window.onOpenClose = [](HWND hwnd, bool open) {
        const TnHostApi* h = plugin::Host();
        if (!h) return;
        if (open) h->AddDialog(h->host, hwnd);
        else h->RemoveDialog(h->host, hwnd);
    };
    g->window.Show(plugin::ActiveMonitor(), *g->server, LoadSettings(), SaveSettings);
}

int Load(const TnHostApi* host, char* error, size_t errorSize) {
    plugin::Host() = host;
    g = new State;
    if (!g->mailbox.Open(L"TermiNousTftpPlugin", Poll)) {
        plugin::CopyOut("Couldn't make its message window.", error, errorSize);
        delete g;
        g = nullptr;
        return 0;
    }
    g->server = std::make_unique<TftpServer>([] {
        if (g) g->mailbox.Post();
    });
    return 1;
}

int CanUnload(char* why, size_t whySize) {
    int running = 0;
    for (const TftpTransfer& t : g->server->Transfers()) running += t.state == TftpTransfer::Running;
    if (running == 0) return 1;
    plugin::CopyOut(std::to_string(running) + (running == 1 ? " transfer is" : " transfers are") +
                        " still running. Wait for it to finish, or stop the server first.",
                    why, whySize);
    return 0;
}

void Unload() {
    if (!g) return;
    g->window.Close();
    g->server.reset();  // stops serving and waits for its threads
    g->mailbox.Close();
    delete g;
    g = nullptr;
    plugin::Host() = nullptr;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand open{"open", "TFTP Server...", nullptr};
    const TnCommand stop{"stop", "Stop TFTP Server", nullptr};
    add(context, &open);
    add(context, &stop);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (!g) return;
    if (std::string(id) == "open") {
        OpenWindow();
    } else if (std::string(id) == "stop" && g->server->running()) {
        g->server->Stop();
        plugin::Banner("Stopped the TFTP server", 3500);
    }
}

void ShowSettings(void*) { OpenWindow(); }
void BarMarkClicked(const char*) { OpenWindow(); }

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    const TftpSettings s = LoadSettings();
    const bool running = g && g->server && g->server->running();
    std::vector<std::pair<std::string, std::string>> items = {
        {"Server state", running ? "Running" : "Stopped"},
        {"Root folder", s.folder.empty() ? "(not set)" : WideToUtf8(s.folder)},
        {"Listen address", (s.address.empty() ? "0.0.0.0" : s.address) + ":" + std::to_string(s.port)},
        {"Allow uploads (WRQ)", s.allowUploads ? "Yes" : "No (read-only)"},
        {"Allow overwrite", s.allowOverwrite ? "Yes" : "No"},
    };
    std::vector<std::pair<std::string, std::string>> actions = {
        {"open", "Open TFTP Server..."},
    };
    if (running) actions.push_back({"stop", "Stop Server"});
    plugin::ProvideSettingsTab(
        context, provide, "TFTP Server",
        "Built-in TFTP server for serving firmware images and saving network device configurations.",
        "Stored under \"tftp\" in settings.json.", items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId || !g) return 0;
    const std::string id(actionId);
    if (id == "open") { OpenWindow(); return 1; }
    if (id == "stop" && g->server && g->server->running()) {
        g->server->Stop();
        plugin::Banner("Stopped the TFTP server", 3500);
        return 1;
    }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "tftp",
    "TFTP Server",
    "Serves a folder over TFTP, for loading firmware and configurations onto network devices and saving them back.",
    "1.0",
    Load,
    CanUnload,
    Unload,
    nullptr,  // sections
    nullptr,  // profiles
    nullptr,  // section menus
    nullptr,
    nullptr,  // variants
    nullptr,  // sessions
    Commands,
    RunCommand,
    ShowSettings,
    BarMarkClicked,
    nullptr,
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
