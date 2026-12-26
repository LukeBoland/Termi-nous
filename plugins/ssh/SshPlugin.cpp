// The SSH plugin: saved SSH hosts and those in ~/.ssh/config, and tunnels (port forwards) kept open in the background.
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <shlobj.h>

#include "../PluginKit.h"
#include "AskPassBroker.h"
#include "FilesPanel.h"
#include "PrSyncDialog.h"
#include "Sftp.h"
#include "SshConfig.h"
#include "SshDialog.h"
#include "SshKeys.h"
#include "SshKeysDialog.h"
#include "Tunnels.h"
#include "Utf.h"

namespace {

using namespace tn;

constexpr uint32_t kColor = 0xC0392B;
constexpr UINT_PTR kTimerPoll = 1, kTimerFiles = 2;
constexpr WPARAM kWakeTunnels = 0, kWakeFiles = 1;

SshSettings g_settings;
std::vector<std::string> g_configHosts;  // from ~/.ssh/config
std::unique_ptr<TunnelManager> g_tunnels;
std::string g_states;  // the tunnels' states as last shown
plugin::Mailbox g_mailbox;

std::wstring ConfiguredSshDirectory() {
    const Json dir = plugin::Setting("sshDirectory");
    const std::string text = dir.asString();
    return text.empty() ? DefaultSshDirectory() : Utf8ToWide(text);
}

// The hosts in one config file, then in the files its Include lines name: ~ is the home folder, a relative path is
// in ~/.ssh, and the last part may be a pattern (its files in name order, as ssh takes them).
void ReadConfigFile(const std::wstring& path, const std::wstring& home, int depth, std::vector<std::string>& hosts,
                    int& files) {
    if (depth > 8 || ++files > 64) return;  // an Include that names itself, or far too many
    std::ifstream in(path, std::ios::binary);
    if (!in) return;
    std::ostringstream text;
    text << in.rdbuf();
    for (std::string& h : SshConfigHosts(text.str()))
        if (std::find(hosts.begin(), hosts.end(), h) == hosts.end()) hosts.push_back(std::move(h));
    for (const std::string& include : SshConfigIncludes(text.str())) {
        std::wstring pattern = Utf8ToWide(include);
        for (wchar_t& c : pattern)
            if (c == L'/') c = L'\\';
        if (pattern.rfind(L"~\\", 0) == 0) pattern = home + pattern.substr(1);
        else if (!(pattern.size() > 2 && pattern[1] == L':') && pattern.rfind(L"\\", 0) != 0)
            pattern = home + L"\\.ssh\\" + pattern;
        const size_t slash = pattern.find_last_of(L'\\');
        const std::wstring folder = slash == std::wstring::npos ? std::wstring() : pattern.substr(0, slash + 1);
        std::vector<std::wstring> matches;
        WIN32_FIND_DATAW found{};
        HANDLE find = FindFirstFileW(pattern.c_str(), &found);
        if (find == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) matches.push_back(folder + found.cFileName);
        } while (FindNextFileW(find, &found));
        FindClose(find);
        std::sort(matches.begin(), matches.end());
        for (const std::wstring& m : matches) ReadConfigFile(m, home, depth + 1, hosts, files);
    }
}

std::vector<std::string> ReadConfigHosts() {
    PWSTR home = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &home))) folder = home;
    CoTaskMemFree(home);
    if (folder.empty()) return {};
    std::vector<std::string> hosts;
    int files = 0;
    ReadConfigFile(folder + L"\\.ssh\\config", folder, 0, hosts, files);
    return hosts;
}

// ~/.ssh/config (and what it includes) read again every few seconds, so hosts added or removed there show in the SSH
// tab without restarting. The files are small; reading them is cheaper than watching each folder.
ULONGLONG g_configReadAt = 0;
void RereadConfigHosts() {
    const ULONGLONG now = GetTickCount64();
    if (now - g_configReadAt < 3000) return;
    g_configReadAt = now;
    std::vector<std::string> hosts = ReadConfigHosts();
    if (hosts == g_configHosts) return;
    g_configHosts = std::move(hosts);
    if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "ssh");
}

void Reload(bool tell) {
    std::vector<std::string> warnings;
    g_settings = LoadSshSettings(plugin::Setting("hosts"), plugin::Setting("tunnels"), &warnings);
    g_configHosts = ReadConfigHosts();
    g_configReadAt = GetTickCount64();
    if (g_tunnels) g_tunnels->Configure(g_settings.tunnels, g_settings.hosts);
    if (tell) plugin::Warn(warnings);
}

// Shows what the tunnels have to say, and updates the menu when one of them changes state.
void Poll() {
    RereadConfigHosts();
    if (!g_tunnels) return;
    const std::vector<std::string> news = g_tunnels->Poll();
    bool failed = false;
    for (const std::string& n : news)
        if (n.find(" is open: ") == std::string::npos) {
            LogError(n, "");
            failed = true;
        }
    if (!news.empty()) {
        const std::string text =
            news.front() + (news.size() > 1 ? " (" + std::to_string(news.size() - 1) + " more in the SSH menu)" : "");
        const int ms = news.size() > 1 ? 8000 : 6000;
        if (failed) plugin::HelpBanner(text, ms, kHelpTrouble);
        else plugin::Banner(text, ms);
    }
    std::string states;
    for (size_t i = 0; i < g_tunnels->size(); ++i) states += TunnelStateName(g_tunnels->state(i));
    if (states != g_states) {
        g_states = states;
        plugin::Host()->ContributionsChanged(plugin::Host()->host, "ssh");
    }
}

void EditSettings(HWND owner, SshDialogStart start) {
    SshSettings edited = g_settings;
    if (!EditSshSettings(owner, edited, start)) return;
    Json tunnels = Json::MakeArray();
    for (const Tunnel& t : edited.tunnels) tunnels.push(TunnelToJson(t));
    std::string error;
    if (!plugin::SaveSetting("hosts", HostsToJson(edited.hosts, plugin::Setting("hosts")), &error) ||
        !plugin::SaveSetting("tunnels", tunnels, &error)) {
        plugin::ErrorBanner("The SSH hosts and tunnels couldn't be saved: " + error, 6000, kHelpSettingsFile);
        return;
    }
    g_settings = edited;
    if (g_tunnels) g_tunnels->Configure(g_settings.tunnels, g_settings.hosts);
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "ssh");
}

void OpenPrSync() {
    prsync::PrSyncInitial init;
    plugin::Host()->GetActiveSession(plugin::Host()->host, &init, [](void* ctx, const TnActiveSession* s) {
        if (!s || !s->kind) return;
        auto* out = static_cast<prsync::PrSyncInitial*>(ctx);
        if (std::string(s->kind) == "ssh") {
            const std::string pid = s->profileId ? s->profileId : "";
            if (pid.rfind("host:", 0) == 0) out->activeHostName = pid.substr(5);
            else if (pid.rfind("config:", 0) == 0) out->activeHostName = pid.substr(7);
            else if (s->profileName) out->activeHostName = s->profileName;
            const std::string osc7 = s->workingDirectory ? s->workingDirectory : "";
            const std::string title = s->title ? s->title : "";
            const std::string remote = RemoteFolderFromTerminal(osc7, title, "~");
            if (!remote.empty()) out->activeRemoteDir = remote;
        } else if (s->workingDirectory && s->workingDirectory[0]) {
            out->activeLocalDir = s->workingDirectory;
        }
    });
    prsync::ShowPrSyncDialog(plugin::MainWindow(), g_settings.hosts, g_configHosts, init);
}

void ToggleTunnel(size_t i) {
    if (!g_tunnels || i >= g_tunnels->size()) return;
    const std::string name = g_tunnels->tunnel(i).name;
    if (g_tunnels->running(i)) {
        g_tunnels->Stop(i);
        plugin::Banner("Tunnel " + name + " stopped", 4000);
    } else {
        g_tunnels->Start(i);
        if (g_tunnels->state(i) == TunnelState::Failed)
            plugin::ErrorBanner("Tunnel " + name + " couldn't start. " + g_tunnels->message(i), 5000);
        else
            plugin::Banner("Opening tunnel " + name + "...", 5000);
    }
    Poll();
}

int Load(const TnHostApi* host, char* error, size_t errorSize) {
    plugin::Host() = host;
    SetAskPassProgram(host->ProgramPath(host->host));
    if (askpass::OpenBroker()) SetAskPassBroker(askpass::Grant);
    if (!g_mailbox.Open(L"TermiNousSshPlugin", [](WPARAM what, LPARAM) { what == kWakeFiles ? files::Poll() : Poll(); }) ||
        !files::Open([] { g_mailbox.Post(kWakeFiles); })) {
        files::Close();
        g_mailbox.Close();
        plugin::CopyOut("Its window couldn't be made.", error, errorSize);
        plugin::Host() = nullptr;
        return 0;
    }
    files::SetSavedPasswordLookup([](const std::string& name) {
        for (const Host& h : g_settings.hosts)
            if (h.name == name) return h.passwordFrom;
        return std::string();
    });
    // Tunnels run in the background, whether or not their host has a tab open.
    g_tunnels = std::make_unique<TunnelManager>([] { g_mailbox.Post(kWakeTunnels); });
    Reload(true);
    SetTimer(g_mailbox.hwnd(), kTimerPoll, 1000, [](HWND, UINT, UINT_PTR, DWORD) { Guarded("Looking after the tunnels", Poll); });
    // The files sidebar follows the session in use, and the folder its shell is in.
    SetTimer(g_mailbox.hwnd(), kTimerFiles, 200, [](HWND, UINT, UINT_PTR, DWORD) { Guarded("The files sidebar", files::Tick); });
    return 1;
}

void Unload() {
    if (g_mailbox.hwnd()) {
        KillTimer(g_mailbox.hwnd(), kTimerPoll);
        KillTimer(g_mailbox.hwnd(), kTimerFiles);
    }
    files::Close();  // ends the sidebar's connections
    g_tunnels.reset();  // ends their ssh processes, and the threads reading them
    g_mailbox.Close();
    g_settings = {};
    g_configHosts.clear();
    g_states.clear();
    SetAskPassProgram(L"");
    SetAskPassBroker(nullptr);
    askpass::CloseBroker();
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    const TnSection s{"SSH", kColor, "No SSH hosts"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    auto offer = [&](const std::string& id, const std::string& name, const std::string& commandLine,
                     const char* icon, bool production, const std::string& timezone) {
        const std::string full = "SSH: " + name;
        TnProfile p{};
        p.id = id.c_str();
        p.name = full.c_str();
        p.section = "SSH";
        p.kind = "ssh";
        p.icon = icon;
        p.color = kColor;
        p.commandLine = commandLine.c_str();
        p.sessionName = name.c_str();
        p.flags = production ? TN_PROFILE_PRODUCTION : 0;
        p.timezone = timezone.empty() ? nullptr : timezone.c_str();
        add(context, &p);
    };
    for (const Host& h : g_settings.hosts)
        offer("host:" + h.name, h.name, HostCommandLine(h), nullptr, h.production, h.timezone);
    for (const std::string& alias : g_configHosts) {
        // A saved host of the same name is the one to use.
        if (std::any_of(g_settings.hosts.begin(), g_settings.hosts.end(), [&](const Host& h) { return h.name == alias; }))
            continue;
        offer("config:" + alias, alias, "ssh.exe " + alias, "\xF0\x9F\x94\x90", false, {});
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;  // null: nothing to do
    if (std::string(section) != "SSH") return;
    // Each tunnel, with how it is doing. Choosing one starts or stops it.
    for (size_t i = 0; g_tunnels && i < g_tunnels->size(); ++i) {
        const std::string id = "tunnel:" + std::to_string(i);
        const std::string label = "Tunnel " + g_tunnels->tunnel(i).name + ": " + DescribeTunnel(g_tunnels->tunnel(i));
        const TnMenuItem item{id.c_str(), label.c_str(), TunnelStateName(g_tunnels->state(i))};
        add(context, &item);
    }
    const TnMenuItem host{"addHost", "Add a host...", nullptr};
    add(context, &host);
    const TnMenuItem tunnel{"addTunnel", "Add a tunnel...", nullptr};
    add(context, &tunnel);
    const TnMenuItem keys{"keys", "SSH Keys & Known Hosts...", nullptr};
    add(context, &keys);
    const TnMenuItem prSync{"prSync", "Diff PR & Upload Changed Files...", nullptr};
    add(context, &prSync);
    // ssh.exe is Windows' OpenSSH client, added or removed among its optional features.
    const TnMenuItem windows{"windowsSettings", "OpenSSH Client in Optional Features...", "Windows"};
    add(context, &windows);
}

void MenuItemChosen(const char* id) {
    if (!id) return;  // null: nothing to do
    const std::string item = id;
    if (item == "addHost") EditSettings(plugin::MainWindow(), SshDialogStart::AddHost);
    else if (item == "addTunnel") EditSettings(plugin::MainWindow(), SshDialogStart::AddTunnel);
    else if (item == "keys") ShowSshKeysDialog(plugin::MainWindow(), ConfiguredSshDirectory());
    else if (item == "prSync") OpenPrSync();
    else if (item.rfind("tunnel:", 0) == 0) ToggleTunnel(std::strtoul(item.c_str() + 7, nullptr, 10));
    else if (item == "windowsSettings") plugin::OpenWindowsSettings(L"ms-settings:optionalfeatures", "Optional Features");
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand settings{"hosts", "SSH Hosts and Tunnels...", nullptr};
    add(context, &settings);
    const TnCommand keys{"keys", "SSH Keys and Known Hosts...", nullptr};
    add(context, &keys);
    const TnCommand stop{"stopTunnels", "Stop All SSH Tunnels", nullptr};
    add(context, &stop);
    const TnCommand files{"toggleFileSidebar", "Toggle Remote Files Sidebar (SFTP)", "ctrl+shift+l"};
    add(context, &files);
    const TnCommand prSync{"prSync", "SSH: Diff PR with Host & Upload Changed Files...", nullptr};
    add(context, &prSync);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    const std::string command = id;
    if (command == "toggleFileSidebar") {
        files::Toggle();
    } else if (command == "hosts") {
        EditSettings(plugin::MainWindow(), SshDialogStart::List);
    } else if (command == "keys") {
        ShowSshKeysDialog(plugin::MainWindow(), ConfiguredSshDirectory());
    } else if (command == "prSync") {
        OpenPrSync();
    } else if (command == "stopTunnels" && g_tunnels) {
        g_tunnels->StopAll();
        plugin::Banner("Stopped all tunnels", 4000);
        Poll();
    }
}

// Actions other plugins ask for. "upload": the payload is local paths, one a line, uploaded to the remote files
// sidebar's folder for the active SSH session (as Everything Search sends them).
int HandleAction(const char* actionId, const char* payload, char* error, size_t errorSize) {
    if (!actionId) return 0;  // null: nothing to do
    if (!payload) payload = "";
    if (std::string(actionId) != "upload") {
        plugin::CopyOut(std::string("The SSH plugin has no action called \"") + actionId + "\".", error, errorSize);
        return 0;
    }
    std::vector<std::filesystem::path> items;
    std::string list = payload ? payload : "", line;
    for (size_t start = 0; start <= list.size();) {
        const size_t end = list.find('\n', start);
        line = list.substr(start, end == std::string::npos ? std::string::npos : end - start);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) items.emplace_back(Utf8ToWide(line));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    std::string problem;
    if (files::UploadToActive(std::move(items), problem)) return 1;
    plugin::CopyOut(problem, error, errorSize);
    return 0;
}

void ShowSettings(void* owner) { EditSettings(static_cast<HWND>(owner), SshDialogStart::List); }

void SettingsChanged() { Reload(true); }

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Saved SSH hosts", std::to_string(g_settings.hosts.size())});
    for (const Host& h : g_settings.hosts) {
        std::string v = (h.user.empty() ? std::string() : h.user + "@") + h.host + ":" + std::to_string(h.port);
        if (h.production) v += "  [PROD]";
        if (!h.timezone.empty()) v += "  (" + h.timezone + ")";
        items.push_back({"Host: " + h.name, std::move(v)});
    }
    items.push_back({"~/.ssh/config hosts", std::to_string(g_configHosts.size())});
    items.push_back({"SSH tunnels", std::to_string(g_settings.tunnels.size())});
    for (size_t i = 0; g_tunnels && i < g_tunnels->size(); ++i) {
        const Tunnel& t = g_tunnels->tunnel(i);
        items.push_back({"Tunnel: " + t.name, DescribeTunnel(t) + " (" + TunnelStateName(g_tunnels->state(i)) + ")"});
    }
    items.push_back({"SSH keys folder", WideToUtf8(ConfiguredSshDirectory())});

    const std::vector<std::pair<std::string, std::string>> actions = {
        {"manage", "Manage Hosts & Tunnels..."},
        {"addHost", "Add Host..."},
        {"addTunnel", "Add Tunnel..."},
        {"keys", "SSH Keys..."},
        {"prSync", "PR Diff & Upload..."},
    };
    plugin::ProvideSettingsTab(
        context, provide, "SSH",
        "Saved SSH hosts, background port-forwarding tunnels, SSH keys, SFTP sidebar, and PR diff upload.",
        "Configure per-host Production warnings, remote timezones, jump hosts, and saved passwords from Manage Hosts.",
        items, actions);
}

int RunSettingsAction(const char* actionId, void* owner) {
    if (!actionId) return 0;
    HWND w = owner ? static_cast<HWND>(owner) : plugin::MainWindow();
    const std::string id(actionId);
    if (id == "manage") { EditSettings(w, SshDialogStart::List); return 1; }
    if (id == "addHost") { EditSettings(w, SshDialogStart::AddHost); return 1; }
    if (id == "addTunnel") { EditSettings(w, SshDialogStart::AddTunnel); return 1; }
    if (id == "keys") { ShowSshKeysDialog(w, ConfiguredSshDirectory()); return 1; }
    if (id == "prSync") { OpenPrSync(); return 0; }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "ssh",
    "SSH",
    "Sessions with saved SSH hosts and those in ~/.ssh/config, tunnels (port forwards) that stay open in the "
    "background, and a sidebar with the files on the host of the SSH session in use.",
    "1.0",
    Load,
    nullptr,
    Unload,
    Sections,
    Profiles,
    SectionMenu,
    MenuItemChosen,
    nullptr,
    nullptr,
    Commands,
    RunCommand,
    ShowSettings,
    nullptr,
    SettingsChanged,
    nullptr,
    HandleAction,
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
