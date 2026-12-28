// AppWindow as the host of plugins: what they add to the window, and loading and unloading them on request.
#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

#include "AppWindow.h"
#include "ErrorLog.h"
#include "FindFiles.h"
#include "Theme.h"
#include "Timezone.h"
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

namespace {

// For finding out what embedding does: lines appended to the file TN_DEBUG_LOG names, if it is set.
void DebugLog(const std::string& line) {
    static const std::wstring path = [] {
        wchar_t buf[MAX_PATH] = {};
        return GetEnvironmentVariableW(L"TN_DEBUG_LOG", buf, MAX_PATH) ? std::wstring(buf) : std::wstring();
    }();
    if (path.empty()) return;
    HANDLE f = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    const std::string text = std::to_string(GetTickCount64() % 100000) + " " + line + "\r\n";
    DWORD written = 0;
    WriteFile(f, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    CloseHandle(f);
}

std::string Hex(HWND h) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h)));
    return buf;
}

}  // namespace

void AppWindow::EmbeddedWindowsChanged() {
    DebugLog("a plugin changed an embedded window");
    LayoutEmbedded();
}

namespace {

constexpr LONG_PTR kFrameStyles = WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
// Not WS_EX_TOPMOST, which a window owned by the panel has: SetWindowLongPtr can't take it away, so the window would look
// changed, and be placed again (flickering), every time.
constexpr LONG_PTR kFrameExStyles = WS_EX_APPWINDOW | WS_EX_WINDOWEDGE | WS_EX_DLGMODALFRAME | WS_EX_CLIENTEDGE;

// A child without a frame of its own, clipped to the terminal's window and moved with it. False if it already was.
bool MakeFramelessChild(HWND window) {
    const LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE), exStyle = GetWindowLongPtrW(window, GWL_EXSTYLE);
    const LONG_PTR newStyle = (style & ~kFrameStyles) | WS_CHILD | WS_CLIPSIBLINGS, newEx = exStyle & ~kFrameExStyles;
    if (newStyle == style && newEx == exStyle) return false;
    SetWindowLongPtrW(window, GWL_STYLE, newStyle);
    SetWindowLongPtrW(window, GWL_EXSTYLE, newEx);
    return true;
}

}  // namespace

void AppWindow::Adopt(HWND window, Embedded& e) {
    DebugLog("adopt " + Hex(window));
    e.style = GetWindowLongPtrW(window, GWL_STYLE);
    e.exStyle = GetWindowLongPtrW(window, GWL_EXSTYLE);
    MakeFramelessChild(window);
    SetParent(window, hwnd_);
    e.adopted = true;
    e.shown = false;
}

void AppWindow::Release(HWND window, Embedded& e) {
    if (!e.adopted) return;
    RECT r{};
    GetWindowRect(window, &r);  // where it is on the screen now
    SetParent(window, nullptr);
    SetWindowLongPtrW(window, GWL_STYLE, e.style);
    SetWindowLongPtrW(window, GWL_EXSTYLE, e.exStyle);
    // Windows keeps an owned window in front of its owner: the palette would open behind it.
    if (GetWindow(window, GW_OWNER) == hwnd_) SetWindowLongPtrW(window, GWLP_HWNDPARENT, 0);
    // As big as it was in the pane, with its frame around that.
    RECT frame = r;
    AdjustWindowRectEx(&frame, static_cast<DWORD>(e.style), FALSE, static_cast<DWORD>(e.exStyle));
    SetWindowPos(window, HWND_TOP, frame.left, frame.top, frame.right - frame.left, frame.bottom - frame.top,
                 SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);  // its buttons stayed black
    e.adopted = false;
    e.shown = false;
}

namespace {

// Whether the keyboard is in `window` or one of its children, which may be another process's (a web view's).
bool KeyboardInside(HWND window) {
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    HWND focus = GetGUIThreadInfo(GetWindowThreadProcessId(window, nullptr), &gti) ? gti.hwndFocus : nullptr;
    if (!focus) focus = GetFocus();
    return focus && (focus == window || IsChild(window, focus));
}

}  // namespace

// Hides an embedded window. If it had the keyboard, the keyboard goes back to the terminal: Windows leaves it with a
// hidden window, where typing would go unseen (into a web console or a remote computer). While another
// program is in front, the keyboard isn't moved; Termi-nous just doesn't give it back to the hidden window later.
void AppWindow::HideEmbedded(HWND window) {
    const bool hadKeyboard = KeyboardInside(window);
    ShowWindow(window, SW_HIDE);
    if (focusOnDeactivate_ && (focusOnDeactivate_ == window || IsChild(window, focusOnDeactivate_)))
        focusOnDeactivate_ = nullptr;
    if (hadKeyboard && GetForegroundWindow() == hwnd_) SetFocus(hwnd_);
}

// Keeps each embedded window over its pane's terminal area while its tab is in view, and hidden otherwise.
void AppWindow::LayoutEmbedded() {
    for (auto it = embedded_.begin(); it != embedded_.end();) {
        if (IsWindow(it->first)) {
            ++it;
        } else {
            if (it->second.poppedOut && plugins_ && plugins_->dialogs().contains(it->first)) {
                if (!IsWindowEnabled(hwnd_)) {  // a box of the plugin's is open, and may still need the session: later
                    ++it;
                    continue;
                }
                PostMessageW(hwnd_, WM_APP_POPOUT_CLOSED, reinterpret_cast<WPARAM>(it->first), 0);
            }
            DebugLog("gone " + Hex(it->first));
            it = embedded_.erase(it);
        }
    }
    std::vector<PaneSession*> all;
    for (const auto& tab : tabs_) CollectPanes(tab->root.get(), all);
    // Clocks of panes that have gone, or no longer have a window over them.
    for (auto it = embeddedClocks_.begin(); it != embeddedClocks_.end();) {
        const bool kept = std::any_of(all.begin(), all.end(), [&](PaneSession* p) {
            return p->id() == it->first && p->embeddedWindow() && !EffectiveTimezone(p->profile().timezone, {}).empty();
        });
        it = kept ? std::next(it) : embeddedClocks_.erase(it);
    }
    if (embedded_.empty() && std::none_of(all.begin(), all.end(), [](PaneSession* p) { return p->embeddedWindow(); })) return;

    // Only when the terminal is all the way down and nothing of this window's own is drawn over the panes.
    const bool inView = hwnd_ && IsWindowVisible(hwnd_) && !IsIconic(hwnd_) && slide_ >= 1.0f && tuck_ <= 0.0f &&
                        (renderState_.overlay == OverlayMode::None || renderState_.overlay == OverlayMode::SectionMenu);
    std::map<PaneSession*, RECT> where;
    if (Tab* tab = ActiveTab(); tab && inView) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        const float scale = renderer_.dpiScale();
        RectF area{0.0f, 0.0f, std::max(100.0f, static_cast<float>(rc.right) / scale - renderState_.reservedRight),
                   std::max(60.0f, static_cast<float>(rc.bottom) / scale)};
        std::vector<PaneLayout> layouts;
        std::vector<DividerHit> divs;
        ComputePaneLayout(tab->root.get(), tab->zoomedPane, area, Renderer::kPaneGap, layouts, divs);
        for (const auto& pl : layouts) {
            const RectF c = renderer_.PaneContentRect(pl.bounds, static_cast<float>(settings_.padding));
            where[pl.pane] = RECT{static_cast<LONG>(std::lround(c.left * scale)), static_cast<LONG>(std::lround(c.top * scale)),
                                  static_cast<LONG>(std::lround(c.right * scale)), static_cast<LONG>(std::lround(c.bottom * scale))};
        }
    }
    for (PaneSession* pane : all) {
        HWND window = static_cast<HWND>(pane->embeddedWindow());
        if (!window || !IsWindow(window)) continue;
        Embedded& e = embedded_[window];
        if (e.poppedOut) continue;
        if (!e.adopted) Adopt(window, e);
        const auto it = where.find(pane);
        const std::string tz = EffectiveTimezone(pane->profile().timezone, {});
        if (it == where.end()) {
            if (const auto clock = embeddedClocks_.find(pane->id()); clock != embeddedClocks_.end()) clock->second->Hide();
            if (e.shown) {
                DebugLog("hide " + Hex(window) + " inView=" + std::to_string(inView) + " slide=" + std::to_string(slide_) +
                         " tuck=" + std::to_string(tuck_) + " overlay=" + std::to_string(static_cast<int>(renderState_.overlay)));
                HideEmbedded(window);
            }
            e.shown = false;
            continue;
        }
        const RECT& r = it->second;
        // Some programs (DOSBox-X when it changes its screen mode) give their window its frame and size back.
        const bool reframed = MakeFramelessChild(window);
        RECT now{};
        GetWindowRect(window, &now);
        MapWindowPoints(nullptr, hwnd_, reinterpret_cast<POINT*>(&now), 2);
        if (reframed) DebugLog("frame taken away again " + Hex(window));
        if (!e.shown || reframed || !EqualRect(&r, &e.placed) || !EqualRect(&r, &now)) {
            DebugLog("place " + Hex(window) + " " + std::to_string(r.left) + "," + std::to_string(r.top) + "," +
                     std::to_string(r.right) + "," + std::to_string(r.bottom) + " parent=" + Hex(GetParent(window)));
            SetWindowPos(window, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW | (reframed ? SWP_FRAMECHANGED : 0));
        }
        e.placed = r;
        e.shown = true;
        // The host's clock over it (the renderer's is under it).
        if (!tz.empty()) {
            auto& clock = embeddedClocks_[pane->id()];
            if (!clock) clock = std::make_unique<HostClockWindow>();
            clock->Show(hwnd_, window, r, tz, pane->profile().production, UiPaletteFor(settings_.theme), renderer_.dpiScale());
        }
        // The terminal behind it can't use the keyboard, so the window in front gets it.
        if (pane == ActivePane() && GetForegroundWindow() == hwnd_ && GetFocus() == hwnd_) SetFocus(window);
    }
    // Windows no pane has any more (their sessions ended, but they are still there until the tab closes): hidden, so
    // the pane shows what the session said, and the keyboard back to the terminal.
    for (auto& [window, e] : embedded_) {
        if (std::any_of(all.begin(), all.end(), [&](PaneSession* p) { return p->embeddedWindow() == window; })) continue;
        if (!e.shown && !e.poppedOut) continue;
        DebugLog("no longer embedded " + Hex(window));
        HideEmbedded(window);
        e.shown = false;
        e.poppedOut = false;
    }
}

void AppWindow::TogglePopOut() {
    PaneSession* pane = ActivePane();
    HWND window = pane ? static_cast<HWND>(pane->embeddedWindow()) : nullptr;
    if (!window || !IsWindow(window)) {
        ShowStatusBanner("This session has no window of its own to pop out.", 4000);
        return;
    }
    Embedded& e = embedded_[window];
    if (!e.poppedOut) {
        Release(window, e);
        e.poppedOut = true;
        if (pane->profile().production) {
            wchar_t cur[512] = {};
            GetWindowTextW(window, cur, 512);
            std::wstring title(cur);
            if (title.rfind(L"[PRODUCTION]", 0) != 0) {
                SetWindowTextW(window, (L"[PRODUCTION] " + (title.empty() ? Utf8ToWide(pane->DisplayTitle()) : title)).c_str());
            }
        }
        // It comes out where the pane was: kept on top too while Termi-nous is, or it would be hidden behind it.
        if (GetWindowLongPtrW(hwnd_, GWL_EXSTYLE) & WS_EX_TOPMOST)
            SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetForegroundWindow(window);
        ShowStatusBanner("Popped out. Use the same command again to put it back in its tab.", 4000);
    } else {
        e.poppedOut = false;
        SetWindowPos(window, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetForegroundWindow(hwnd_);
        LayoutEmbedded();
    }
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

void AppWindow::ShowFindFilesWindow() {
    FindFilesHost h;
    h.owner = hwnd_;
    h.monitor = ActiveMonitorForPlugins();
    PluginHost::ActiveSession s;
    if (ActiveSessionForPlugins(s)) {
        h.haveSession = true;
        h.kind = s.kind;
        h.commandLine = s.commandLine;
        h.workingDirectory = s.workingDirectory;
    }
    h.typeIntoActive = [this](const std::string& text, bool enter) { return TypeIntoActiveSession(text, enter); };
    h.openShellIn = [this](const std::string& folder) { OpenShellIn(folder); };
    h.uploadToSsh = [this](const std::string& paths, std::string& error) {
        if (!plugins_) {
            error = "Plugins aren't loaded.";
            return false;
        }
        return plugins_->InvokePluginAction("ssh", "upload", paths, error);
    };
    h.pluginSearch = [this](const std::string& query, unsigned max, std::vector<std::pair<std::string, bool>>& matches,
                            std::string& provider) {
        return plugins_ && plugins_->SearchFiles(query, max, matches, provider);
    };
    h.activeSearchProvider = [this]() { return plugins_ ? plugins_->SearchProvider() : std::string(); };
    ShowFindFiles(std::move(h));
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
    struct JumpListAfter {  // the profiles as they end up, in the Jump List
        AppWindow* self;
        ~JumpListAfter() {
            if (!self->applyingPlugins_) self->RefreshJumpList();
        }
    } jumpList{this};
    // Profiles: the settings' and discovered ones, then the plugins', unless the settings have one by that name. Two
    // plugins may each have one by the same name (an RDP and a VNC host for one computer): both are kept, told apart
    // by their guids.
    settings_.profiles = baseProfiles_;
    for (Profile& p : plugins_->Profiles()) {
        const bool overridden = std::any_of(baseProfiles_.begin(), baseProfiles_.end(),
                                            [&](const Profile& b) { return b.name == p.name || b.guid == p.guid; });
        if (overridden) continue;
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
        if (c.shortcut.empty() || configured.count(c.action()) || !ParseKeyChord(c.shortcut, chord)) continue;
        // Not one that is used already: pressing it would do either.
        if (std::none_of(settings_.keybindings.begin(), settings_.keybindings.end(), [&](const auto& k) { return k.second == chord; }))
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
    AddAgentMarks();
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
    out.sessionContext = pane->pluginContext();
    out.sessionId = pane->id();
    out.production = p.production;
    out.timezone = EffectiveTimezone(p.timezone, std::string());
    return true;
}

PaneSession* AppWindow::FindPaneById(uint64_t sessionId, Tab** tabOut) {
    if (!sessionId) return nullptr;
    for (const auto& tab : tabs_) {
        std::vector<PaneSession*> panes;
        CollectPanes(tab->root.get(), panes);
        for (PaneSession* p : panes)
            if (p->id() == sessionId) {
                if (tabOut) *tabOut = tab.get();
                return p;
            }
    }
    for (const auto& win : detached_) {
        if (PaneSession* p = win->FindPane(sessionId)) {
            if (tabOut) *tabOut = win->tab();
            return p;
        }
    }
    return nullptr;
}

bool AppWindow::SessionStateForPlugins(uint64_t sessionId, SessionState& out) {
    Tab* tab = nullptr;
    PaneSession* pane = FindPaneById(sessionId, &tab);
    if (!pane) return false;
    const Terminal& term = pane->terminal();
    out.profileName = pane->profile().name;
    out.kind = pane->profile().kind;
    out.workingDirectory = term.workingDirectory();
    out.title = term.title();
    out.alive = pane->isAlive();
    out.prompts = term.promptCount();
    out.shellIntegration = out.prompts > 0;
    out.lastExitCode = term.lastExitCode();
    out.broadcast = tab && tab->broadcastInput;
    // At an empty prompt: the last mark's command hasn't started, and the cursor is where it would begin.
    const auto& marks = term.commandMarks();
    if (marks.empty() || marks.back().commandLine < 0) out.atPrompt = -1;
    else
        out.atPrompt = marks.back().outputLine < 0 && marks.back().endLine < 0 && marks.back().commandLine == term.screenTop() + term.cursorY() &&
                       marks.back().commandColumn == term.cursorX();
    return true;
}

bool AppWindow::TypeIntoSession(uint64_t sessionId, const std::string& text, bool pressEnter) {
    PaneSession* pane = FindPaneById(sessionId);
    if (!pane || !pane->isAlive()) return false;
    // No ESC: it could end a bracketed paste early, or type keys the text doesn't show.
    std::string clean;
    for (char c : text)
        if (c != '\x1b') clean += c;
    std::string bytes = pane->terminal().bracketedPaste() ? "\x1b[200~" + clean + "\x1b[201~" : clean;
    if (pressEnter) bytes += "\r";
    pane->SendInput(bytes);  // that pane alone, even while typing goes to all of its tab's panes
    return true;
}

bool AppWindow::SendKeyToSession(uint64_t sessionId, unsigned vk, unsigned tnMods, const std::string& text) {
    PaneSession* pane = FindPaneById(sessionId);
    if (!pane || !pane->isAlive()) return false;
    if (!text.empty()) {
        // Typed as keys, not pasted: a program such as vim takes them as commands. No control characters or ESC.
        std::string clean;
        for (char c : text)
            if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F) clean += c;
        if (clean.empty()) return false;
        pane->SendInput(clean);  // that pane alone, even while typing goes to all of its tab's panes
        return true;
    }
    uint8_t mods = 0;
    if (tnMods & TN_KEY_SHIFT) mods |= kModShift;
    if (tnMods & TN_KEY_CTRL) mods |= kModCtrl;
    if (tnMods & TN_KEY_ALT) mods |= kModAlt;
    std::string bytes = KeyBytesFor(*pane, vk, mods);
    if (bytes.empty()) {
        // Keys the keyboard sends as characters (WM_CHAR): Ctrl+letter as its control character, Alt+key after ESC.
        char c = 0;
        if (vk >= 'A' && vk <= 'Z') c = static_cast<char>((mods & kModShift) ? vk : vk - 'A' + 'a');
        else if (vk >= '0' && vk <= '9') c = static_cast<char>(vk);
        else if (vk == VK_SPACE) c = ' ';
        if (!c) return false;
        if (mods & kModCtrl) {
            if (vk >= 'A' && vk <= 'Z') c = static_cast<char>(vk - 'A' + 1);
            else if (vk == VK_SPACE) c = 0;
            else return false;
        }
        bytes.assign(1, c);
        if (mods & kModAlt) bytes.insert(bytes.begin(), '\x1b');
    }
    pane->SendInput(bytes);
    return true;
}

bool AppWindow::SessionTextForPlugins(int what, std::string& text, int& which) {
    return PaneTextForPlugins(ActivePane(), what, text, which);
}

bool AppWindow::SessionTextOfForPlugins(uint64_t sessionId, int what, std::string& text, int& which) {
    return PaneTextForPlugins(FindPaneById(sessionId), what, text, which);
}

bool AppWindow::PaneTextForPlugins(PaneSession* pane, int what, std::string& text, int& which) {
    if (!pane) return false;
    const Terminal& term = pane->terminal();
    // The last command that has output, finished or still running; nothing without shell integration. With
    // `withCommand`, from the line where it was typed (its prompt and the command) rather than where its output began.
    auto lastCommand = [&](bool withCommand) -> std::u32string {
        const auto& marks = term.commandMarks();
        for (auto it = marks.rbegin(); it != marks.rend(); ++it) {
            if (it->outputLine < 0) continue;
            int64_t end = it->endLine >= 0 ? it->endLine : term.screenTop() + term.cursorY() + 1;
            // The prompt that ends it begins at endLine; the output stops on the line before.
            int64_t last = end - 1;
            while (last >= it->outputLine && term.LineText(last).empty()) --last;
            if (last < it->outputLine) return {};
            int64_t first = it->outputLine;
            if (withCommand) first = it->commandLine >= 0 ? it->commandLine : it->promptLine >= 0 ? it->promptLine : first;
            return term.GetText(std::max(first, term.firstLine()), 0, last, term.cols(), false);
        }
        return {};
    };
    auto lastOutput = [&] { return lastCommand(false); };
    auto screen = [&] {
        int64_t last = term.screenTop() + term.rows() - 1;
        while (last > term.screenTop() && term.LineText(last).empty()) --last;
        return term.GetText(term.screenTop(), 0, last, term.cols(), false);
    };
    std::u32string got;
    which = what;
    switch (what) {
        case TN_TEXT_SELECTION: got = pane->SelectedText(); break;
        case TN_TEXT_LAST_OUTPUT: got = lastOutput(); break;
        case TN_TEXT_SCREEN: got = screen(); break;
        case TN_TEXT_ALL: got = term.GetAllText(); break;
        case TN_TEXT_LAST_COMMAND: got = lastCommand(true); break;
        default:
            got = pane->SelectedText();
            which = TN_TEXT_SELECTION;
            if (got.empty()) {
                got = lastOutput();
                which = TN_TEXT_LAST_OUTPUT;
            }
            if (got.empty()) {
                got = screen();
                which = TN_TEXT_SCREEN;
            }
    }
    if (got.empty()) return false;
    text = WideToUtf8(U32ToWide(got));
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
        const auto runsOne = [&](const std::vector<PaneSession*>& panes) {
            return std::any_of(panes.begin(), panes.end(), [&](PaneSession* p) {
                return p->profile().plugin == id && p->profile().type == ProfileType::Plugin;
            });
        };
        const auto tabCloses = [&](const std::unique_ptr<Tab>& tab) {
            std::vector<PaneSession*> panes;
            CollectPanes(tab->root.get(), panes);
            return runsOne(panes);
        };
        const auto windowCloses = [&](const std::unique_ptr<DetachedWindow>& win) {
            std::vector<PaneSession*> panes;
            win->CollectAllPanes(panes);
            return runsOne(panes);
        };
        const auto closing = std::count_if(tabs_.begin(), tabs_.end(), tabCloses) +
                             std::count_if(detached_.begin(), detached_.end(), windowCloses);
        if (closing) {
            const std::wstring question = Utf8ToWide(entry->name) + L" has " + std::to_wstring(closing) +
                                          (closing == 1 ? L" session" : L" sessions") +
                                          L" open, which will close. Unload it?";
            if (MessageBoxW(settingsDialog_.hwnd() ? settingsDialog_.hwnd() : hwnd_, question.c_str(), L"Termi-nous",
                            MB_ICONQUESTION | MB_YESNO) != IDYES) {
                error = "Kept loaded.";
                return false;
            }
            if (!plugins_->CanUnload(id, error)) return false;
            // Closing the last tab would close Termi-nous, so keep a shell open.
            if (std::all_of(tabs_.begin(), tabs_.end(), tabCloses)) CreateNewTab(settings_.DefaultProfile());
            // Looked for again: they can have changed during the question, and closing one runs messages too.
            for (auto it = tabs_.begin(); (it = std::find_if(tabs_.begin(), tabs_.end(), tabCloses)) != tabs_.end();)
                CloseTab(static_cast<size_t>(it - tabs_.begin()));
            for (auto it = detached_.begin(); (it = std::find_if(detached_.begin(), detached_.end(), windowCloses)) != detached_.end();)
                OnDetachedWindowClosed(it->get());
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
    if (!UpdateSettingsFile({{"disabledPlugins", list}}, &saveError)) ShowErrorBanner("Couldn't save which plugins are loaded: " + saveError, 5000, kHelpSettingsFile);
    settings_.disabledPlugins = disabled;
    return true;
}

}  // namespace tn
