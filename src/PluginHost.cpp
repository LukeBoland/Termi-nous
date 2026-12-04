// AppWindow as the host of plugins: what they add to the window, and loading and unloading them on request.
#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

#include "AppWindow.h"
#include "Utf.h"

namespace tn {

std::vector<SessionSection> AppWindow::PluginSections() const {
    std::vector<SessionSection> out;
    if (!plugins_) return out;
    for (const auto& s : plugins_->Sections()) out.push_back({s.name, s.color, s.emptyHint, {}, false});
    // The usual ones in their usual order, then any others by name; the user's own order comes on top of this.
    static const char* kUsual[] = {"Git Bash", "Serial", "Telnet", "SSH"};
    auto rank = [](const SessionSection& s) {
        for (size_t i = 0; i < std::size(kUsual); ++i)
            if (s.name == kUsual[i]) return i;
        return std::size(kUsual);
    };
    std::stable_sort(out.begin(), out.end(), [&](const SessionSection& a, const SessionSection& b) {
        return rank(a) != rank(b) ? rank(a) < rank(b) : a.name < b.name;
    });
    return out;
}

bool AppWindow::TypeIntoActiveSession(const std::string& text, bool pressEnter) {
    PaneSession* pane = ActivePane();
    if (!pane) return false;
    std::string bytes = pane->terminal().bracketedPaste() ? "\x1b[200~" + text + "\x1b[201~" : text;
    if (pressEnter) bytes += "\r";
    pane->SendInput(bytes);  // only the pane in use, even while typing into all panes
    SummonPanel();
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    return true;
}

bool AppWindow::TypeSecretIntoActiveSession(const char* secret, bool pressEnter, std::string& why) {
    PaneSession* pane = ActivePane();
    if (!pane) {
        why = "There is no session to type it into.";
        return false;
    }
    if (Tab* tab = ActiveTab(); tab && tab->broadcastInput) {
        why = "Typing goes to all the panes of this tab. Turn that off first (Ctrl+Shift+B).";
        return false;
    }
    // Keystrokes, not a paste: a password prompt reads them one by one. Written in place, without copying it.
    pane->SendSecret(secret);
    if (pressEnter) pane->SendSecret("\r");
    SummonPanel();
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    return true;
}

void AppWindow::OpenShellIn(const std::string& folder) {
    Profile profile = settings_.DefaultProfile();
    profile.startingDirectory = folder;
    SummonPanel();
    CreateNewTab(profile);
}

void AppWindow::OpenPluginProfileElevated(const std::string& pluginId, const std::string& profileId) {
    for (const Profile& p : settings_.profiles) {
        if (p.plugin != pluginId || p.pluginProfile != profileId || p.elevatable == ElevatedShell::None) continue;
        SummonPanel();
        CreateElevatedTab(p.elevatable);
        return;
    }
}

void AppWindow::ApplyPluginContributions() {
    if (!plugins_) return;
    // Profiles: the settings' and discovered ones, then the plugins', unless one by that name is there already.
    settings_.profiles = baseProfiles_;
    for (Profile& p : plugins_->Profiles()) {
        if (settings_.FindProfile(p.name)) continue;
        settings_.profiles.push_back(std::move(p));
    }
    // Shortcuts: the plugins' defaults, unless settings.json says otherwise for that command, even "none".
    settings_.keybindings = baseKeybindings_;
    std::set<std::string> configured;
    {
        std::ifstream in(SettingsPath(), std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        Json root;
        if (Json::Parse(text.str(), root)) {
            const Json& keys = root["keybindings"];
            for (size_t i = 0; keys.isObject() && i < keys.objectSize(); ++i) configured.insert(keys.keyAt(i));
        }
    }
    for (const auto& c : plugins_->Commands()) {
        KeyChord chord;
        if (!c.shortcut.empty() && !configured.count(c.action()) && ParseKeyChord(c.shortcut, chord))
            settings_.keybindings[c.action()] = chord;
    }
    RefreshSections();
    if (renderState_.overlay == OverlayMode::SectionMenu) {
        renderState_.menuHits.clear();
        RebuildOverlayItems();
    }
    ApplyHotkeys();  // the number of sections, and so of F keys, may have changed
    InvalidateBar();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::PluginContributionsChanged() {
    if (!applyingPlugins_) ApplyPluginContributions();
}

void AppWindow::PluginMarksChanged() {
    if (!plugins_) return;
    renderState_.barMarks.clear();
    for (const auto& m : plugins_->marks()) renderState_.barMarks.push_back({m.pluginId, m.id, Utf8ToWide(m.label), m.color, {}});
    InvalidateBar();
    const float before = renderState_.reservedRight;
    renderState_.reservedRight = plugins_->sidePanel().hwnd ? static_cast<float>(plugins_->sidePanel().width) : 0.0f;
    if (before != renderState_.reservedRight) ResizeAllPanesToLayout();
    LayoutSidePanel();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// Keeps the plugin's side panel along the right of the terminals.
void AppWindow::LayoutSidePanel() {
    if (!plugins_) return;
    const auto& panel = plugins_->sidePanel();
    if (!panel.hwnd || !IsWindow(panel.hwnd)) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int width = static_cast<int>(static_cast<float>(panel.width) * renderer_.dpiScale());
    SetWindowPos(panel.hwnd, HWND_TOP, rc.right - width, 0, width, rc.bottom, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

HMONITOR AppWindow::ActiveMonitorForPlugins() { return IsPanelFocused() && barMonitor_ ? barMonitor_ : ActiveMonitor(); }

bool AppWindow::ActiveSessionForPlugins(ActiveSession& out) {
    PaneSession* pane = ActivePane();
    if (!pane) return false;
    const Profile& p = pane->profile();
    out.pluginId = p.plugin;
    out.profileId = p.pluginProfile;
    out.profileName = p.name;
    out.kind = p.kind;
    out.commandLine = p.commandLine;
    out.workingDirectory = pane->terminal().workingDirectory();
    out.title = pane->terminal().title();
    return true;
}

void AppWindow::OpenPluginProfile(const std::string& pluginId, const std::string& profileId, const std::string& variant) {
    for (const Profile& p : settings_.profiles) {
        if (p.plugin != pluginId || p.pluginProfile != profileId) continue;
        Profile copy = p;
        if (!variant.empty()) copy.variant = variant;
        SummonPanel();
        CreateNewTab(copy);
        return;
    }
}

bool AppWindow::SetPluginLoaded(const std::string& id, bool loaded, std::string& error) {
    if (!plugins_) return false;
    const PluginManager::Entry* entry = plugins_->Find(id);
    if (!entry) {
        error = "There is no plugin called " + id + ".";
        return false;
    }
    if (loaded) {
        if (!plugins_->Load(id, error)) return false;
    } else if (entry->loaded) {
        if (!plugins_->CanUnload(id, error)) return false;
        // Sessions the plugin runs itself end with it; others, such as an ssh it started, carry on.
        std::vector<size_t> closing;
        for (size_t i = 0; i < tabs_.size(); ++i) {
            std::vector<PaneSession*> panes;
            CollectPanes(tabs_[i]->root.get(), panes);
            if (std::any_of(panes.begin(), panes.end(), [&](PaneSession* p) {
                    return p->profile().plugin == id && p->profile().type == ProfileType::Plugin;
                }))
                closing.push_back(i);
        }
        if (!closing.empty()) {
            const std::wstring question = Utf8ToWide(entry->name) + L" has " + std::to_wstring(closing.size()) +
                                          (closing.size() == 1 ? L" session" : L" sessions") +
                                          L" open, which will close. Unload it?";
            if (MessageBoxW(settingsDialog_.hwnd() ? settingsDialog_.hwnd() : hwnd_, question.c_str(), L"Termi-nous",
                            MB_ICONQUESTION | MB_YESNO) != IDYES) {
                error = "Kept loaded.";
                return false;
            }
            // Closing the last tab would close Termi-nous, so keep a shell open.
            if (closing.size() == tabs_.size()) CreateNewTab(settings_.DefaultProfile());
            for (auto it = closing.rbegin(); it != closing.rend(); ++it) CloseTab(*it);
        }
        if (!plugins_->Unload(id, error)) return false;
    }
    // Remember it for next time.
    std::vector<std::string> disabled;
    for (const auto& e : plugins_->plugins())
        if (!e.loaded) disabled.push_back(e.id);
    Json list = Json::MakeArray();
    for (const auto& d : disabled) list.push(d);
    std::string saveError;
    if (!UpdateSettingsFile({{"disabledPlugins", list}}, &saveError)) ShowStatusBanner("Couldn't save which plugins are loaded: " + saveError, 5000);
    settings_.disabledPlugins = disabled;
    return true;
}

}  // namespace tn
