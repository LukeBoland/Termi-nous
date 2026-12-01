#include "AppWindow.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <commdlg.h>
#include <dwmapi.h>
#include <fstream>
#include <regex>
#include <shlobj.h>
#include <sstream>

#include "Utf.h"

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

namespace tn {

namespace {

std::string LowerStr(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ContainsCaseInsensitive(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    return LowerStr(haystack).find(LowerStr(needle)) != std::string::npos;
}

std::wstring WorkspaceStatePath() {
    return SettingsDirectory() + L"\\workspace.json";
}

// Convert C:\Users\foo\bar.txt -> /mnt/c/Users/foo/bar.txt for WSL panes.
std::string WindowsPathToWsl(const std::string& winPath) {
    if (winPath.size() >= 3 && std::isalpha(static_cast<unsigned char>(winPath[0])) && winPath[1] == ':' &&
        (winPath[2] == '\\' || winPath[2] == '/')) {
        std::string out = "/mnt/";
        out += static_cast<char>(std::tolower(static_cast<unsigned char>(winPath[0])));
        for (size_t i = 2; i < winPath.size(); ++i) {
            out += (winPath[i] == '\\') ? '/' : winPath[i];
        }
        return "\"" + out + "\"";
    }
    return "\"" + winPath + "\"";
}

uint8_t CurrentModifiers() {
    uint8_t m = 0;
    if (GetKeyState(VK_CONTROL) & 0x8000) m |= kModCtrl;
    if (GetKeyState(VK_MENU) & 0x8000) m |= kModAlt;
    if (GetKeyState(VK_SHIFT) & 0x8000) m |= kModShift;
    if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) m |= kModWin;
    return m;
}

}  // namespace

AppWindow::~AppWindow() {
    if (trayAdded_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        trayAdded_ = false;
    }
    if (hwnd_) UnregisterHotKey(hwnd_, kGlobalHotkeyQuake);
}

bool AppWindow::Create(HINSTANCE hInstance, int nCmdShow) {
    settings_ = LoadSettings();
    renderState_.settings = &settings_;
    renderState_.tabs = &tabs_;
    renderState_.tabBarReveal = settings_.tabBarAutoHide ? 0.0f : 1.0f;
    tabBarPinned_ = !settings_.tabBarAutoHide;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = StaticWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"TermiNousWindowClass";
    RegisterClassExW(&wc);

    DWORD exStyle = WS_EX_ACCEPTFILES;
    HWND hwnd = CreateWindowExW(exStyle, wc.lpszClassName, L"Termi-nous", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                                CW_USEDEFAULT, 1280, 800, nullptr, nullptr, hInstance, this);
    if (!hwnd) return false;

    ApplyWindowBackdrop();

    if (!renderer_.Initialize(hwnd_)) return false;
    renderer_.SetFont(settings_.fontFace, static_cast<float>(settings_.fontSize));

    SetTimer(hwnd_, kTimerTabBar, 16, nullptr);
    SetTimer(hwnd_, kTimerCursorBlink, 530, nullptr);

    if (!settings_. restoreSession || !RestoreWorkspaceState()) {
        CreateNewTab(settings_.DefaultProfile());
    }

    if (!settings_.warnings.empty()) {
        ShowStatusBanner(settings_.warnings.front(), 6000);
    }
    ApplyHotkeys();

    ShowWindow(hwnd_, nCmdShow);
    UpdateWindow(hwnd_);
    ResizeAllPanesToLayout();
    return true;
}

int AppWindow::MessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK AppWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<AppWindow*>(cs->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<AppWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT AppWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_SIZE: {
            UINT w = LOWORD(lParam), h = HIWORD(lParam);
            renderer_.Resize(w, h);
            ResizeAllPanesToLayout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_DPICHANGED: {
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested) {
                SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                             suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            renderState_.activeTab = activeTab_;
            RefreshSections();
            renderer_.Render(renderState_);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;

        case WM_TIMER: {
            if (wParam == kTimerTabBar) {
                bool menuOpen = renderState_.overlay == OverlayMode::SectionMenu;
                float target = (tabBarPinned_ || pointerNearTop_ || menuOpen || !settings_.tabBarAutoHide) ? 1.0f : 0.0f;
                float diff = target - renderState_.tabBarReveal;
                if (std::fabs(diff) > 0.01f) {
                    renderState_.tabBarReveal += diff * 0.28f;
                    ResizeAllPanesToLayout();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                } else if (renderState_.tabBarReveal != target) {
                    renderState_.tabBarReveal = target;
                    ResizeAllPanesToLayout();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            } else if (wParam == kTimerCursorBlink) {
                if (settings_.cursorBlink) {
                    renderState_.cursorBlinkOn = !renderState_.cursorBlinkOn;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            } else if (wParam == kTimerStatus) {
                KillTimer(hwnd_, kTimerStatus);
                renderState_.statusBanner.clear();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_APP_SESSION_OUTPUT: {
            uint64_t id = static_cast<uint64_t>(wParam);
            PaneSession* active = ActivePane();
            for (auto& tab : tabs_) {
                std::vector<PaneSession*> panes;
                CollectPanes(tab->root.get(), panes);
                for (PaneSession* p : panes) {
                    if (p->id() == id) {
                        std::string alertLine;
                        bool isFocused = (p == active) && (GetForegroundWindow() == hwnd_);
                        if (p->DrainOutput(isFocused, &alertLine)) {
                            if (p == active) p->ClearAlerts();
                            if (!alertLine.empty()) {
                                ShowStatusBanner("Trigger: " + alertLine);
                                if (settings_.notifications && !isFocused) {
                                    ShowToastNotification("Termi-nous Alert (" + p->DisplayTitle() + ")", alertLine);
                                }
                            }
                            InvalidateRect(hwnd_, nullptr, FALSE);
                        }
                    }
                }
            }
            return 0;
        }

        case WM_APP_SESSION_EXIT: {
            uint64_t id = static_cast<uint64_t>(wParam);
            int code = static_cast<int>(lParam);
            for (auto& tab : tabs_) {
                std::vector<PaneSession*> panes;
                CollectPanes(tab->root.get(), panes);
                for (PaneSession* p : panes) {
                    if (p->id() == id) {
                        p->DrainOutput(p == ActivePane());
                        std::string exitText = "\r\n\x1b[90m[Process exited with code " + std::to_string(code) + "]\x1b[0m\r\n";
                        p->terminal().Feed(exitText);
                        if (settings_.notifications && GetForegroundWindow() != hwnd_) {
                            ShowToastNotification("Session Finished", p->DisplayTitle() + " exited (" + std::to_string(code) + ")");
                        }
                        InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
            }
            return 0;
        }

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (HandleKeyDown(static_cast<UINT>(wParam), lParam)) {
                // TranslateMessage has already queued this key's character. Drop it, so that for example Enter in a
                // menu isn't also typed into the shell.
                MSG queued;
                PeekMessageW(&queued, hwnd_, WM_CHAR, WM_CHAR, PM_REMOVE);
                PeekMessageW(&queued, hwnd_, WM_SYSCHAR, WM_SYSCHAR, PM_REMOVE);
                return 0;
            }
            break;

        case WM_CHAR:
        case WM_SYSCHAR:
            if (HandleChar(static_cast<wchar_t>(wParam))) return 0;
            break;

        case WM_LBUTTONDOWN:
            SetFocus(hwnd_);
            OnMouseDown(static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale(),
                        static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale(), false);
            return 0;

        case WM_RBUTTONDOWN:
            OnMouseDown(static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale(),
                        static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale(), true);
            return 0;

        case WM_MOUSEMOVE:
            OnMouseMove(static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale(),
                        static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale());
            return 0;

        case WM_LBUTTONUP:
            OnMouseUp(static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale(),
                      static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale());
            return 0;

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (CurrentModifiers() & kModCtrl) {
                renderState_.fontZoomDelta = std::clamp(renderState_.fontZoomDelta + (delta > 0 ? 1.0 : -1.0), -6.0, 24.0);
                ResizeAllPanesToLayout();
            } else if (PaneSession* p = ActivePane()) {
                p->ScrollBy(delta > 0 ? 3 : -3);
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_DROPFILES:
            HandleFileDrop(reinterpret_cast<HDROP>(wParam));
            return 0;

        case WM_HOTKEY:
            if (wParam == kGlobalHotkeyQuake) ToggleQuakeWindow();
            return 0;

        case WM_APP_HOTKEY:
            if (wParam == 0) ToggleQuakeWindow();
            else if (renderState_.overlay == OverlayMode::None || renderState_.overlay == OverlayMode::SectionMenu)
                OpenSectionMenu(static_cast<size_t>(wParam) - 1);
            return 0;

        case WM_CLOSE:
            if (settings_.restoreSession) SaveWorkspaceState();
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            keyHook_.Stop();
            tabs_.clear();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

Tab* AppWindow::ActiveTab() {
    if (activeTab_ < tabs_.size()) return tabs_[activeTab_].get();
    return nullptr;
}

PaneSession* AppWindow::ActivePane() {
    if (Tab* t = ActiveTab()) return t->activePane;
    return nullptr;
}

std::shared_ptr<PaneSession> AppWindow::CreatePaneSession(const Profile& profile, const std::string& overrideCwd) {
    Profile effective = profile;
    if (!overrideCwd.empty()) effective.startingDirectory = overrideCwd;
    auto pane = std::make_shared<PaneSession>(nextPaneId_++, effective, 80, 24, settings_.scrollback,
                                              settings_.triggers, settings_.logDirectory);
    std::string err;
    if (!pane->Start(hwnd_, &err)) {
        ShowStatusBanner("Failed to start " + effective.name + ": " + err, 5000);
    }
    return pane;
}

void AppWindow::CreateNewTab(const Profile& profile, const std::string& contextTitle) {
    auto tab = std::make_unique<Tab>();
    tab->id = nextTabId_++;
    tab->title = contextTitle;
    tab->sessionCategory = profile.kind;
    tab->section = SectionNameFor(profile);
    auto pane = CreatePaneSession(profile);
    tab->root = std::make_unique<SplitNode>();
    tab->root->pane = pane;
    tab->activePane = pane.get();
    tabs_.push_back(std::move(tab));
    SwitchToTab(tabs_.size() - 1);
}

void AppWindow::CloseTab(size_t index) {
    if (index >= tabs_.size()) return;
    const std::string section = tabs_[index]->section;
    tabs_.erase(tabs_.begin() + static_cast<ptrdiff_t>(index));
    if (tabs_.empty()) {
        if (settings_.restoreSession) SaveWorkspaceState();
        DestroyWindow(hwnd_);
        return;
    }
    if (index < activeTab_) {
        --activeTab_;
    } else if (index == activeTab_) {
        // Move to the most recently used session, preferring the same section.
        size_t best = 0;
        for (size_t i = 1; i < tabs_.size(); ++i) {
            bool same = tabs_[i]->section == section, bestSame = tabs_[best]->section == section;
            if (same != bestSame ? same : tabs_[i]->lastUsed > tabs_[best]->lastUsed) best = i;
        }
        SwitchToTab(best);
    }
    ResizeAllPanesToLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::CloseActivePane() {
    Tab* tab = ActiveTab();
    if (!tab || !tab->activePane) return;
    if (tab->root->isLeaf()) {
        CloseTab(activeTab_);
        return;
    }
    PaneSession* closing = tab->activePane;
    if (tab->zoomedPane == closing) tab->zoomedPane = nullptr;
    if (ClosePaneNode(tab->root, closing)) {
        std::vector<PaneSession*> remaining;
        CollectPanes(tab->root.get(), remaining);
        tab->activePane = remaining.empty() ? nullptr : remaining.front();
        ResizeAllPanesToLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void AppWindow::SplitActivePane(SplitAxis axis, const Profile* profileOverride) {
    Tab* tab = ActiveTab();
    if (!tab || !tab->activePane) return;
    const Profile& prof = profileOverride ? *profileOverride : tab->activePane->profile();
    std::string cwd = tab->activePane->terminal().workingDirectory();
    auto newPane = CreatePaneSession(prof, cwd);
    if (SplitPaneNode(tab->root.get(), tab->activePane, axis, newPane)) {
        tab->zoomedPane = nullptr;
        tab->activePane = newPane.get();
        ResizeAllPanesToLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void AppWindow::DuplicateActivePane() {
    SplitActivePane(SplitAxis::Horizontal, nullptr);
}

void AppWindow::FocusDirection(int dx, int dy) {
    Tab* tab = ActiveTab();
    if (!tab || !tab->activePane) return;
    if (PaneSession* next = FindDirectionalNeighbor(tab->root.get(), tab->activePane, dx, dy)) {
        tab->activePane = next;
        next->ClearAlerts();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void AppWindow::FocusNextPane() {
    Tab* tab = ActiveTab();
    if (!tab || !tab->activePane) return;
    std::vector<PaneSession*> panes;
    CollectPanes(tab->root.get(), panes);
    if (panes.size() <= 1) return;
    auto it = std::find(panes.begin(), panes.end(), tab->activePane);
    size_t idx = (it == panes.end()) ? 0 : (static_cast<size_t>(it - panes.begin()) + 1) % panes.size();
    tab->activePane = panes[idx];
    tab->activePane->ClearAlerts();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::ResizeAllPanesToLayout() {
    if (!hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float scale = renderer_.dpiScale();
    float w = static_cast<float>(rc.right - rc.left) / scale;
    float h = static_cast<float>(rc.bottom - rc.top) / scale;
    float topInset = (!renderState_.focusMode && renderState_.tabBarReveal > 0.01f)
                         ? Renderer::kTabBarHeight * renderState_.tabBarReveal
                         : 0.0f;
    RectF area{0.0f, topInset, std::max(100.0f, w), std::max(60.0f, h)};

    if (Tab* tab = ActiveTab()) {
        std::vector<PaneLayout> layouts;
        std::vector<DividerHit> divs;
        ComputePaneLayout(tab->root.get(), tab->zoomedPane, area, Renderer::kPaneGap, layouts, divs);
        for (const auto& pl : layouts) {
            RectF content = renderer_.PaneContentRect(pl.bounds, static_cast<float>(settings_.padding));
            int cols = std::max(10, static_cast<int>(std::floor(content.width() / renderer_.cellWidth())));
            int rows = std::max(2, static_cast<int>(std::floor(content.height() / renderer_.cellHeight())));
            pl.pane->Resize(cols, rows);
        }
    }
}

bool AppWindow::ExecuteAction(const std::string& action) {
    if (action == "newTab") { OpenOverlay(OverlayMode::NewSessionLauncher); return true; }
    if (action == "newDefaultTab") { CreateNewTab(settings_.DefaultProfile()); return true; }
    if (action == "closePane") { CloseActivePane(); return true; }
    if (action == "nextTab") { CycleTab(1); return true; }
    if (action == "prevTab") { CycleTab(-1); return true; }
    if (action == "splitRight") { SplitActivePane(SplitAxis::Horizontal); return true; }
    if (action == "splitDown") { SplitActivePane(SplitAxis::Vertical); return true; }
    if (action == "duplicatePane") { DuplicateActivePane(); return true; }
    if (action == "focusLeft") { FocusDirection(-1, 0); return true; }
    if (action == "focusRight") { FocusDirection(1, 0); return true; }
    if (action == "focusUp") { FocusDirection(0, -1); return true; }
    if (action == "focusDown") { FocusDirection(0, 1); return true; }
    if (action == "focusNextPane") { FocusNextPane(); return true; }
    if (action == "resizeLeft" || action == "resizeRight") {
        if (Tab* t = ActiveTab()) {
            AdjustSplitRatio(t->root.get(), t->activePane, SplitAxis::Horizontal, action == "resizeLeft" ? -0.05f : 0.05f);
            ResizeAllPanesToLayout();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return true;
    }
    if (action == "resizeUp" || action == "resizeDown") {
        if (Tab* t = ActiveTab()) {
            AdjustSplitRatio(t->root.get(), t->activePane, SplitAxis::Vertical, action == "resizeUp" ? -0.05f : 0.05f);
            ResizeAllPanesToLayout();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return true;
    }
    if (action == "zoomPane") {
        if (Tab* t = ActiveTab()) {
            t->zoomedPane = (t->zoomedPane == t->activePane) ? nullptr : t->activePane;
            ResizeAllPanesToLayout();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return true;
    }
    if (action == "toggleBroadcast") {
        if (Tab* t = ActiveTab()) {
            t->broadcastInput = !t->broadcastInput;
            ShowStatusBanner(t->broadcastInput ? "Synchronized broadcast input ON" : "Synchronized broadcast input OFF");
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return true;
    }
    if (action == "commandPalette") { OpenOverlay(OverlayMode::CommandPalette); return true; }
    if (action == "find") { OpenOverlay(OverlayMode::SearchBar); return true; }
    if (action == "copy") { CopySelectionToClipboard(); return true; }
    if (action == "paste") { PasteFromClipboard(); return true; }
    if (action == "clipboardHistory") { OpenOverlay(OverlayMode::ClipboardHistory); return true; }
    if (action == "commandHistory") { OpenOverlay(OverlayMode::CommandHistory); return true; }
    if (action == "renameTab") { OpenOverlay(OverlayMode::RenameTab); return true; }
    if (action == "exportSession") { ExportSessionText(false); return true; }
    if (action == "exportAllSessions") { ExportSessionText(true); return true; }
    if (action == "toggleTabBar") {
        tabBarPinned_ = !tabBarPinned_;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (action == "toggleFullscreen") { ToggleFullscreen(); return true; }
    if (action == "toggleFocusMode") {
        renderState_.focusMode = !renderState_.focusMode;
        ResizeAllPanesToLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (action == "togglePrivacyMode") {
        renderState_.privacyMode = !renderState_.privacyMode;
        ShowStatusBanner(renderState_.privacyMode ? "Privacy / Screen-Share Mode ON" : "Privacy Mode OFF");
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (action == "scrollUpPage") {
        if (PaneSession* p = ActivePane()) { p->ScrollBy(p->terminal().rows() - 1); InvalidateRect(hwnd_, nullptr, FALSE); }
        return true;
    }
    if (action == "scrollDownPage") {
        if (PaneSession* p = ActivePane()) { p->ScrollBy(-(p->terminal().rows() - 1)); InvalidateRect(hwnd_, nullptr, FALSE); }
        return true;
    }
    if (action == "scrollToTop") {
        if (PaneSession* p = ActivePane()) { p->ScrollToTop(); InvalidateRect(hwnd_, nullptr, FALSE); }
        return true;
    }
    if (action == "scrollToBottom") {
        if (PaneSession* p = ActivePane()) { p->ScrollToBottom(); InvalidateRect(hwnd_, nullptr, FALSE); }
        return true;
    }
    if (action == "prevCommand" || action == "nextCommand") {
        if (PaneSession* p = ActivePane()) {
            const auto& marks = p->terminal().commandMarks();
            if (!marks.empty()) {
                int64_t curLine = p->terminal().screenTop() - p->scrollOffset();
                if (action == "prevCommand") {
                    for (auto it = marks.rbegin(); it != marks.rend(); ++it) {
                        if (it->promptLine < curLine) { p->ScrollToAbsLine(it->promptLine); break; }
                    }
                } else {
                    for (const auto& m : marks) {
                        if (m.promptLine > curLine) { p->ScrollToAbsLine(m.promptLine); break; }
                    }
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
        return true;
    }
    if (action == "fontBigger") { renderState_.fontZoomDelta = std::min(24.0, renderState_.fontZoomDelta + 1.0); ResizeAllPanesToLayout(); InvalidateRect(hwnd_, nullptr, FALSE); return true; }
    if (action == "fontSmaller") { renderState_.fontZoomDelta = std::max(-6.0, renderState_.fontZoomDelta - 1.0); ResizeAllPanesToLayout(); InvalidateRect(hwnd_, nullptr, FALSE); return true; }
    if (action == "fontReset") { renderState_.fontZoomDelta = 0.0; ResizeAllPanesToLayout(); InvalidateRect(hwnd_, nullptr, FALSE); return true; }
    if (action == "openSettings") {
        std::wstring path = SettingsPath();
        ShellExecuteW(hwnd_, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    }
    if (action == "reloadSettings") {
        settings_ = LoadSettings();
        ApplyWindowBackdrop();
        ResizeAllPanesToLayout();
        ShowStatusBanner("Reloaded settings.json");
        ApplyHotkeys();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (action == "elevatePane") {
        if (PaneSession* p = ActivePane()) {
            std::wstring cmd = Utf8ToWide(p->profile().commandLine.empty() ? "powershell.exe" : p->profile().commandLine);
            ShellExecuteW(hwnd_, L"runas", L"cmd.exe", (L"/c start " + cmd).c_str(), nullptr, SW_SHOWNORMAL);
        }
        return true;
    }
    return false;
}

void AppWindow::OpenOverlay(OverlayMode mode) {
    renderState_.overlay = mode;
    renderState_.overlayQuery.clear();
    renderState_.overlaySelected = 0;
    if (mode == OverlayMode::RenameTab && ActiveTab()) {
        renderState_.overlayQuery = ActiveTab()->title;
    }
    RebuildOverlayItems();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::CloseOverlay() {
    renderState_.overlay = OverlayMode::None;
    renderState_.overlayQuery.clear();
    renderState_.overlayItems.clear();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::RebuildOverlayItems() {
    renderState_.overlayItems.clear();
    const std::string& q = renderState_.overlayQuery;

    if (renderState_.overlay == OverlayMode::CommandPalette) {
        struct CmdDef { const char* label; const char* action; };
        static const CmdDef kActions[] = {
            {"New Session / Tab Launcher...", "newTab"},
            {"New Default Tab", "newDefaultTab"},
            {"Split Pane Right (Horizontal)", "splitRight"},
            {"Split Pane Down (Vertical)", "splitDown"},
            {"Duplicate Active Pane", "duplicatePane"},
            {"Toggle Pane Zoom (Maximize)", "zoomPane"},
            {"Toggle Synchronized Broadcast Input", "toggleBroadcast"},
            {"Focus Next Pane", "focusNextPane"},
            {"Rename Tab / Working Context...", "renameTab"},
            {"Find in Scrollback...", "find"},
            {"Clipboard History...", "clipboardHistory"},
            {"Session Command History...", "commandHistory"},
            {"Export Active Session Output to File...", "exportSession"},
            {"Export All Sessions Output to File...", "exportAllSessions"},
            {"Toggle Auto-Hide Tab Bar", "toggleTabBar"},
            {"Toggle Distraction-Free Focus Mode", "toggleFocusMode"},
            {"Toggle Privacy / Screen-Share Mode", "togglePrivacyMode"},
            {"Toggle Fullscreen", "toggleFullscreen"},
            {"Launch Elevated (Run as Administrator) Shell", "elevatePane"},
            {"Open settings.json in Editor", "openSettings"},
            {"Reload settings.json", "reloadSettings"},
            {"Close Active Pane", "closePane"},
        };
        for (const auto& a : kActions) {
            if (!ContainsCaseInsensitive(a.label, q)) continue;
            OverlayItem item;
            item.label = a.label;
            item.actionId = std::string("act:") + a.action;
            auto it = settings_.keybindings.find(a.action);
            if (it != settings_.keybindings.end()) item.badge = KeyChordToString(it->second);
            renderState_.overlayItems.push_back(std::move(item));
        }
        // Quick commands from settings.json.
        for (size_t i = 0; i < settings_.commands.size(); ++i) {
            const auto& qc = settings_.commands[i];
            std::string label = "Run Task: " + qc.name;
            if (!ContainsCaseInsensitive(label, q) && !ContainsCaseInsensitive(qc.command, q)) continue;
            OverlayItem item;
            item.label = label;
            item.badge = qc.command;
            item.actionId = "task";
            item.indexPayload = static_cast<int>(i);
            renderState_.overlayItems.push_back(std::move(item));
        }
        // Copy Session ID helper.
        if (ContainsCaseInsensitive("Copy Active Session ID", q) && ActivePane()) {
            OverlayItem item;
            item.label = "Copy Active Session ID";
            item.badge = "#" + std::to_string(ActivePane()->id());
            item.actionId = "copySessionId";
            renderState_.overlayItems.push_back(std::move(item));
        }
    } else if (renderState_.overlay == OverlayMode::NewSessionLauncher) {
        const std::string& cat = renderState_.launcherFilterCategory;
        // 1. Currently open sessions matching category filter.
        for (size_t ti = 0; ti < tabs_.size(); ++ti) {
            const Tab& t = *tabs_[ti];
            std::string tcat = t.activePane ? t.activePane->profile().kind : t.sessionCategory;
            if (!cat.empty() && tcat != cat) continue;
            std::string label = "Switch to Open Tab: " + t.EffectiveTitle();
            if (!ContainsCaseInsensitive(label, q)) continue;
            OverlayItem item;
            item.label = label;
            item.badge = t.section;
            item.actionId = "switchTab";
            item.indexPayload = static_cast<int>(ti);
            renderState_.overlayItems.push_back(std::move(item));
        }
        // 2. Available profiles to create a new session.
        for (size_t pi = 0; pi < settings_.profiles.size(); ++pi) {
            const Profile& p = settings_.profiles[pi];
            if (p.hidden) continue;
            if (!cat.empty() && p.kind != cat) continue;
            std::string label = "New Tab: " + p.name;
            if (!ContainsCaseInsensitive(label, q) && !ContainsCaseInsensitive(p.kind, q)) continue;
            OverlayItem item;
            item.label = label;
            item.badge = p.kind;
            item.actionId = "newProfileTab";
            item.indexPayload = static_cast<int>(pi);
            renderState_.overlayItems.push_back(std::move(item));
        }
    } else if (renderState_.overlay == OverlayMode::SectionMenu) {
        RefreshSections();
        if (renderState_.menuSection >= renderState_.sections.size()) return;
        const SessionSection& section = renderState_.sections[renderState_.menuSection];
        for (size_t ti = 0; ti < tabs_.size(); ++ti) {
            const Tab& t = *tabs_[ti];
            if (t.section != section.name) continue;
            OverlayItem item;
            item.label = t.EffectiveTitle();
            if (ti == activeTab_) item.badge = "Current";
            else if (t.activePane && t.activePane->hasExited()) item.badge = "Exited";
            else if (t.HasBell()) item.badge = "Bell";
            else if (t.HasUnreadActivity()) item.badge = "New output";
            item.actionId = "switchTab";
            item.indexPayload = static_cast<int>(ti);
            renderState_.overlayItems.push_back(std::move(item));
        }
        for (size_t pi : section.profiles) {
            OverlayItem item;
            item.label = "+ New " + settings_.profiles[pi].name;
            item.actionId = "newProfileTab";
            item.indexPayload = static_cast<int>(pi);
            renderState_.overlayItems.push_back(std::move(item));
        }
        if (renderState_.overlayItems.empty()) {
            OverlayItem item;
            item.label = section.emptyHint;
            item.actionId = "hint";
            renderState_.overlayItems.push_back(std::move(item));
        }
    } else if (renderState_.overlay == OverlayMode::ClipboardHistory) {
        for (int i = static_cast<int>(clipboardHistory_.size()) - 1; i >= 0; --i) {
            std::string preview = clipboardHistory_[static_cast<size_t>(i)];
            for (char& c : preview)
                if (c == '\r' || c == '\n') c = ' ';
            if (!ContainsCaseInsensitive(preview, q)) continue;
            OverlayItem item;
            item.label = preview.substr(0, 80);
            item.badge = "Paste";
            item.actionId = "pasteHistory";
            item.indexPayload = i;
            renderState_.overlayItems.push_back(std::move(item));
        }
    } else if (renderState_.overlay == OverlayMode::CommandHistory) {
        if (PaneSession* p = ActivePane()) {
            const auto& hist = p->commandHistory();
            for (int i = static_cast<int>(hist.size()) - 1; i >= 0; --i) {
                if (!ContainsCaseInsensitive(hist[static_cast<size_t>(i)], q)) continue;
                OverlayItem item;
                item.label = hist[static_cast<size_t>(i)];
                item.badge = "#" + std::to_string(i + 1);
                item.actionId = "runHistory";
                item.indexPayload = i;
                renderState_.overlayItems.push_back(std::move(item));
            }
        }
    }

    renderState_.overlaySelected = std::clamp(renderState_.overlaySelected, 0,
                                              std::max(0, static_cast<int>(renderState_.overlayItems.size()) - 1));
}

void AppWindow::ActivateOverlaySelection() {
    OverlayMode mode = renderState_.overlay;
    if (mode == OverlayMode::SearchBar) {
        if (PaneSession* p = ActivePane()) {
            p->NextMatch((GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (mode == OverlayMode::RenameTab) {
        if (Tab* t = ActiveTab()) t->title = renderState_.overlayQuery;
        CloseOverlay();
        return;
    }
    if (renderState_.overlaySelected < 0 ||
        renderState_.overlaySelected >= static_cast<int>(renderState_.overlayItems.size())) {
        CloseOverlay();
        return;
    }
    OverlayItem chosen = renderState_.overlayItems[static_cast<size_t>(renderState_.overlaySelected)];
    CloseOverlay();

    if (chosen.actionId.rfind("act:", 0) == 0) {
        ExecuteAction(chosen.actionId.substr(4));
    } else if (chosen.actionId == "task") {
        if (chosen.indexPayload >= 0 && chosen.indexPayload < static_cast<int>(settings_.commands.size())) {
            SendToActiveOrBroadcast(settings_.commands[static_cast<size_t>(chosen.indexPayload)].command + "\r");
        }
    } else if (chosen.actionId == "copySessionId") {
        if (PaneSession* p = ActivePane()) SetClipboardText(std::to_wstring(p->id()));
    } else if (chosen.actionId == "switchTab") {
        if (chosen.indexPayload >= 0 && chosen.indexPayload < static_cast<int>(tabs_.size())) {
            SwitchToTab(static_cast<size_t>(chosen.indexPayload));
        }
    } else if (chosen.actionId == "newProfileTab") {
        if (chosen.indexPayload >= 0 && chosen.indexPayload < static_cast<int>(settings_.profiles.size())) {
            CreateNewTab(settings_.profiles[static_cast<size_t>(chosen.indexPayload)]);
        }
    } else if (chosen.actionId == "pasteHistory") {
        if (chosen.indexPayload >= 0 && chosen.indexPayload < static_cast<int>(clipboardHistory_.size())) {
            SendToActiveOrBroadcast(clipboardHistory_[static_cast<size_t>(chosen.indexPayload)]);
        }
    } else if (chosen.actionId == "runHistory") {
        if (PaneSession* p = ActivePane()) {
            const auto& h = p->commandHistory();
            if (chosen.indexPayload >= 0 && chosen.indexPayload < static_cast<int>(h.size())) {
                p->SendCommandLine(h[static_cast<size_t>(chosen.indexPayload)]);
            }
        }
    }
}

bool AppWindow::HandleKeyDown(UINT vk, LPARAM lParam) {
    (void)lParam;
    uint8_t mods = CurrentModifiers();

    // F1..F12 open a section's submenu, also while another section's submenu is open.
    if (settings_.tabSwitchFKeys && vk >= VK_F1 && vk <= VK_F12 && mods == settings_.tabSwitchMods &&
        (renderState_.overlay == OverlayMode::None || renderState_.overlay == OverlayMode::SectionMenu)) {
        if (OpenSectionMenu(static_cast<size_t>(vk - VK_F1))) return true;
    }

    if (renderState_.overlay == OverlayMode::SectionMenu) {
        size_t count = renderState_.sections.size();
        if ((vk == VK_LEFT || vk == VK_RIGHT) && count > 0) {
            OpenSectionMenu((renderState_.menuSection + (vk == VK_RIGHT ? 1 : count - 1)) % count);
            return true;
        }
        if (vk == VK_DELETE) {
            CloseMenuItem(renderState_.overlaySelected);
            return true;
        }
    }

    // When an overlay is open, route navigation keys to the overlay first.
    if (renderState_.overlay != OverlayMode::None) {
        if (vk == VK_ESCAPE) {
            if (renderState_.overlay == OverlayMode::SearchBar && ActivePane()) ActivePane()->ClearSearch();
            CloseOverlay();
            return true;
        }
        if (vk == VK_RETURN) {
            ActivateOverlaySelection();
            return true;
        }
        if (vk == VK_UP) {
            renderState_.overlaySelected = std::max(0, renderState_.overlaySelected - 1);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return true;
        }
        if (vk == VK_DOWN) {
            int maxIdx = std::max(0, static_cast<int>(renderState_.overlayItems.size()) - 1);
            renderState_.overlaySelected = std::min(maxIdx, renderState_.overlaySelected + 1);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return true;
        }
        if (vk == VK_TAB && renderState_.overlay == OverlayMode::NewSessionLauncher) {
            static const char* kCats[] = {"", "local", "wsl", "ssh", "serial"};
            int idx = 0;
            for (int i = 0; i < 5; ++i)
                if (renderState_.launcherFilterCategory == kCats[i]) idx = (i + 1) % 5;
            renderState_.launcherFilterCategory = kCats[idx];
            RebuildOverlayItems();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return true;
        }
        if (vk == VK_BACK) {
            if (!renderState_.overlayQuery.empty()) {
                renderState_.overlayQuery.pop_back();
                if (renderState_.overlay == OverlayMode::SearchBar && ActivePane()) {
                    ActivePane()->SetSearch(DecodeUtf8(renderState_.overlayQuery), false);
                } else {
                    RebuildOverlayItems();
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return true;
        }
        return false;
    }

    // Check configured keybindings.
    KeyChord pressed{mods, vk};
    for (const auto& [action, chord] : settings_.keybindings) {
        if (chord == pressed) {
            if (ExecuteAction(action)) return true;
        }
    }

    // Translate special terminal keys (arrows, Home/End, PageUp/Down, Insert/Delete, F-keys, Ctrl+key).
    PaneSession* pane = ActivePane();
    if (!pane) return false;
    std::string seq = TranslateKeyToVt(vk, mods, pane->terminal().appCursorKeys());
    if (!seq.empty()) {
        SendToActiveOrBroadcast(seq);
        return true;
    }
    return false;
}

bool AppWindow::HandleChar(wchar_t ch) {
    if (renderState_.overlay == OverlayMode::SectionMenu) {
        // Digits pick a numbered row.
        int row = ch - L'1';
        if (ch >= L'1' && ch <= L'9' && row < static_cast<int>(renderState_.overlayItems.size())) {
            renderState_.overlaySelected = row;
            ActivateOverlaySelection();
        }
        return true;
    }
    if (renderState_.overlay != OverlayMode::None) {
        if (ch >= 0x20 && ch != 0x7F) {
            std::wstring w(1, ch);
            renderState_.overlayQuery += WideToUtf8(w);
            if (renderState_.overlay == OverlayMode::SearchBar && ActivePane()) {
                ActivePane()->SetSearch(DecodeUtf8(renderState_.overlayQuery), false);
            } else {
                RebuildOverlayItems();
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return true;
    }

    uint8_t mods = CurrentModifiers();
    // Ignore control chars already handled by keybindings.
    if ((mods & kModCtrl) && (mods & kModShift)) return true;

    std::wstring w(1, ch);
    std::string utf8 = WideToUtf8(w);
    if ((mods & kModAlt) && !(mods & kModCtrl)) {
        utf8 = "\x1b" + utf8;
    }
    SendToActiveOrBroadcast(utf8);
    return true;
}

std::string AppWindow::TranslateKeyToVt(UINT vk, uint8_t mods, bool appCursor) const {
    if (mods & kModAlt) {
        // Let WM_SYSCHAR or keybindings handle Alt combinations unless it's an arrow key.
        if (vk < VK_LEFT || vk > VK_DOWN) return {};
    }
    int modParam = 1 + ((mods & kModShift) ? 1 : 0) + ((mods & kModAlt) ? 2 : 0) + ((mods & kModCtrl) ? 4 : 0);
    auto csiMod = [&](char finalCh) -> std::string {
        if (modParam == 1) {
            return std::string(appCursor ? "\x1bO" : "\x1b[") + finalCh;
        }
        return "\x1b[1;" + std::to_string(modParam) + finalCh;
    };
    switch (vk) {
        case VK_UP: return csiMod('A');
        case VK_DOWN: return csiMod('B');
        case VK_RIGHT: return csiMod('C');
        case VK_LEFT: return csiMod('D');
        case VK_HOME: return modParam == 1 ? (appCursor ? "\x1bOH" : "\x1b[H") : "\x1b[1;" + std::to_string(modParam) + "H";
        case VK_END: return modParam == 1 ? (appCursor ? "\x1bOF" : "\x1b[F") : "\x1b[1;" + std::to_string(modParam) + "F";
        case VK_INSERT: return "\x1b[2~";
        case VK_DELETE: return "\x1b[3~";
        case VK_PRIOR: return "\x1b[5~";
        case VK_NEXT: return "\x1b[6~";
        case VK_BACK: return (mods & kModCtrl) ? "\x17" : "\x7f";
        case VK_TAB: return (mods & kModShift) ? "\x1b[Z" : "\t";
        case VK_RETURN: return "\r";
        case VK_ESCAPE: return "\x1b";
        case VK_F1: return "\x1bOP";
        case VK_F2: return "\x1bOQ";
        case VK_F3: return "\x1bOR";
        case VK_F4: return "\x1bOS";
        case VK_F5: return "\x1b[15~";
        case VK_F6: return "\x1b[17~";
        case VK_F7: return "\x1b[18~";
        case VK_F8: return "\x1b[19~";
        case VK_F9: return "\x1b[20~";
        case VK_F10: return "\x1b[21~";
        case VK_F11: return "\x1b[23~";
        case VK_F12: return "\x1b[24~";
        default: break;
    }
    return {};
}

void AppWindow::SendToActiveOrBroadcast(const std::string& bytes) {
    Tab* tab = ActiveTab();
    if (!tab || bytes.empty()) return;
    if (tab->broadcastInput) {
        std::vector<PaneSession*> panes;
        CollectPanes(tab->root.get(), panes);
        for (PaneSession* p : panes) p->SendInput(bytes);
    } else if (tab->activePane) {
        tab->activePane->SendInput(bytes);
    }
}

void AppWindow::CopySelectionToClipboard() {
    PaneSession* p = ActivePane();
    if (!p || !p->hasSelection()) return;
    std::wstring w = U32ToWide(p->SelectedText());
    if (!w.empty()) SetClipboardText(w);
}

void AppWindow::SetClipboardText(const std::wstring& text) {
    if (text.empty()) return;
    if (OpenClipboard(hwnd_)) {
        EmptyClipboard();
        size_t bytes = (text.size() + 1) * sizeof(wchar_t);
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hMem) {
            void* ptr = GlobalLock(hMem);
            if (ptr) {
                memcpy(ptr, text.c_str(), bytes);
                GlobalUnlock(hMem);
                SetClipboardData(CF_UNICODETEXT, hMem);
            }
        }
        CloseClipboard();
    }
    if (settings_.clipboardHistory) {
        std::string utf8 = WideToUtf8(text);
        auto it = std::find(clipboardHistory_.begin(), clipboardHistory_.end(), utf8);
        if (it != clipboardHistory_.end()) clipboardHistory_.erase(it);
        clipboardHistory_.push_back(std::move(utf8));
        if (clipboardHistory_.size() > 50) clipboardHistory_.erase(clipboardHistory_.begin());
    }
}

bool AppWindow::CheckPasteSafety(const std::wstring& text) const {
    if (!settings_.pasteWarnings) return true;
    bool hasNewline = text.find(L'\n') != std::wstring::npos || text.find(L'\r') != std::wstring::npos;
    bool hasEsc = text.find(L'\x1b') != std::wstring::npos;
    std::string lower = LowerStr(WideToUtf8(text));
    bool hasDangerCmd = lower.find("rm -rf") != std::string::npos || lower.find("sudo ") != std::string::npos ||
                        lower.find("format ") != std::string::npos || lower.find("del /s") != std::string::npos;
    if (!hasNewline && !hasEsc && !hasDangerCmd) return true;

    std::wstring reason;
    if (hasEsc) reason += L"\x2022 Contains hidden terminal escape sequences (ESC)\n";
    if (hasDangerCmd) reason += L"\x2022 Contains privileged or potentially destructive commands\n";
    if (hasNewline) reason += L"\x2022 Contains multiple lines that will execute immediately\n";

    std::wstring preview = text.substr(0, 240);
    if (text.size() > 240) preview += L"...";
    std::wstring msg = L"Smart Paste Protection detected:\n" + reason + L"\nPreview:\n" + preview + L"\n\nPaste anyway?";
    return MessageBoxW(hwnd_, msg.c_str(), L"Confirm Paste", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES;
}

void AppWindow::PasteFromClipboard() {
    if (!OpenClipboard(hwnd_)) return;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    std::wstring text;
    if (hData) {
        const wchar_t* ptr = static_cast<const wchar_t*>(GlobalLock(hData));
        if (ptr) {
            text = ptr;
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    if (text.empty() || !CheckPasteSafety(text)) return;

    std::string utf8 = WideToUtf8(text);
    PaneSession* p = ActivePane();
    if (p && p->terminal().bracketedPaste()) {
        utf8 = "\x1b[200~" + utf8 + "\x1b[201~";
    }
    SendToActiveOrBroadcast(utf8);
}

bool AppWindow::ScreenToCell(PaneSession* pane, const RectF& paneBounds, float x, float y, int64_t& absLineOut,
                             int& colOut) const {
    RectF content = renderer_.PaneContentRect(paneBounds, static_cast<float>(settings_.padding));
    if (x < content.left || y < content.top) return false;
    int col = std::clamp(static_cast<int>((x - content.left) / renderer_.cellWidth()), 0, pane->terminal().cols());
    int row = std::clamp(static_cast<int>((y - content.top) / renderer_.cellHeight()), 0, pane->terminal().rows() - 1);
    absLineOut = (pane->terminal().screenTop() - pane->scrollOffset()) + row;
    colOut = col;
    return true;
}

void AppWindow::OnMouseDown(float x, float y, bool rightButton) {
    const bool menuOpen = renderState_.overlay == OverlayMode::SectionMenu;
    if (menuOpen) {
        for (const auto& hit : renderState_.menuHits) {
            if (!hit.rect.contains(x, y)) continue;
            if (hit.closeRect.contains(x, y)) {
                CloseMenuItem(hit.itemIndex);
            } else if (!rightButton) {
                renderState_.overlaySelected = hit.itemIndex;
                ActivateOverlaySelection();
            }
            return;
        }
        if (renderState_.menuRect.contains(x, y)) return;
    }
    if (renderState_.overlay != OverlayMode::None) {
        size_t openSection = renderState_.menuSection;
        CloseOverlay();
        if (!menuOpen) return;
        // Clicking another section's tab moves the menu there; anywhere else, including its own tab, just closes it.
        for (const auto& hit : renderState_.sectionHits) {
            if (hit.rect.contains(x, y) && hit.sectionIndex != openSection) {
                OpenSectionMenu(hit.sectionIndex);
                break;
            }
        }
        return;
    }

    // Tab bar hit-testing.
    if (!renderState_.focusMode && renderState_.tabBarReveal > 0.5f && y <= Renderer::kTabBarHeight) {
        if (renderState_.newTabButtonRect.contains(x, y)) {
            if (rightButton) OpenOverlay(OverlayMode::NewSessionLauncher);
            else CreateNewTab(settings_.DefaultProfile());
            return;
        }
        for (const auto& hit : renderState_.sectionHits) {
            if (hit.rect.contains(x, y)) {
                OpenSectionMenu(hit.sectionIndex);
                return;
            }
        }
    }

    // Split divider drag hit-testing.
    for (const auto& div : renderState_.dividerHits) {
        RectF expanded{div.barRect.left - 3.0f, div.barRect.top - 3.0f, div.barRect.right + 3.0f,
                       div.barRect.bottom + 3.0f};
        if (expanded.contains(x, y)) {
            draggingDivider_ = div.node;
            SetCapture(hwnd_);
            return;
        }
    }

    // Pane hit-testing.
    Tab* tab = ActiveTab();
    if (!tab) return;
    for (const auto& pl : renderState_.paneLayouts) {
        if (!pl.bounds.contains(x, y)) continue;
        tab->activePane = pl.pane;
        pl.pane->ClearAlerts();

        if (rightButton) {
            if (pl.pane->hasSelection()) {
                CopySelectionToClipboard();
                pl.pane->ClearSelection();
            } else {
                PasteFromClipboard();
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }

        int64_t absLine = 0;
        int col = 0;
        if (ScreenToCell(pl.pane, pl.bounds, x, y, absLine, col)) {
            if ((CurrentModifiers() & kModCtrl) && TryOpenSmartLink(pl.pane, absLine, col)) {
                return;
            }
            bool block = (CurrentModifiers() & kModAlt) != 0;
            pl.pane->BeginSelection(absLine, col, block);
            selecting_ = true;
            selectingPane_ = pl.pane;
            selectingBounds_ = pl.bounds;
            SetCapture(hwnd_);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
}

void AppWindow::OnMouseMove(float x, float y) {
    bool nearTop = (y <= 8.0f) || (pointerNearTop_ && y <= Renderer::kTabBarHeight + 4.0f);
    if (nearTop != pointerNearTop_) pointerNearTop_ = nearTop;

    if (renderState_.overlay == OverlayMode::SectionMenu) {
        for (const auto& hit : renderState_.menuHits) {
            if (hit.rect.contains(x, y) && hit.itemIndex != renderState_.overlaySelected) {
                renderState_.overlaySelected = hit.itemIndex;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
        return;
    }

    if (draggingDivider_) {
        const RectF& b = draggingDivider_->bounds;
        if (draggingDivider_->axis == SplitAxis::Horizontal && b.width() > 20.0f) {
            draggingDivider_->ratio = std::clamp((x - b.left) / b.width(), 0.1f, 0.9f);
        } else if (draggingDivider_->axis == SplitAxis::Vertical && b.height() > 20.0f) {
            draggingDivider_->ratio = std::clamp((y - b.top) / b.height(), 0.1f, 0.9f);
        }
        ResizeAllPanesToLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    if (selecting_ && selectingPane_) {
        int64_t absLine = 0;
        int col = 0;
        if (ScreenToCell(selectingPane_, selectingBounds_, x, y, absLine, col)) {
            selectingPane_->UpdateSelection(absLine, col);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void AppWindow::OnMouseUp(float, float) {
    if (draggingDivider_) {
        draggingDivider_ = nullptr;
        ReleaseCapture();
    }
    if (selecting_) {
        selecting_ = false;
        ReleaseCapture();
        if (selectingPane_ && settings_.copyOnSelect && !selectingPane_->SelectedText().empty()) {
            CopySelectionToClipboard();
        }
        selectingPane_ = nullptr;
    }
}

bool AppWindow::TryOpenSmartLink(PaneSession* pane, int64_t absLine, int col) {
    std::string line = WideToUtf8(U32ToWide(pane->terminal().LineText(absLine)));
    if (col < 0 || static_cast<size_t>(col) >= line.size()) return false;

    // Extract token around `col`.
    auto isTokenChar = [](char c) {
        return !std::isspace(static_cast<unsigned char>(c)) && c != '"' && c != '\'' && c != '<' && c != '>' &&
               c != '(' && c != ')' && c != '[' && c != ']';
    };
    size_t l = static_cast<size_t>(col), r = static_cast<size_t>(col);
    while (l > 0 && isTokenChar(line[l - 1])) --l;
    while (r < line.size() && isTokenChar(line[r])) ++r;
    std::string token = line.substr(l, r - l);
    if (token.empty()) return false;

    if (token.rfind("http://", 0) == 0 || token.rfind("https://", 0) == 0) {
        ShellExecuteW(hwnd_, L"open", Utf8ToWide(token).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    }

    // Match path:line (e.g. src/main.cpp:42).
    static const std::regex kFileLineRe(R"(^([A-Za-z0-9_./\\:-]+\.[A-Za-z0-9]+):(\d+))");
    std::smatch m;
    if (std::regex_search(token, m, kFileLineRe)) {
        std::string cmd = settings_.editorCommand;
        size_t pPos = cmd.find("{path}");
        if (pPos != std::string::npos) cmd.replace(pPos, 6, m[1].str());
        size_t lPos = cmd.find("{line}");
        if (lPos != std::string::npos) cmd.replace(lPos, 6, m[2].str());
        ShellExecuteW(hwnd_, L"open", L"cmd.exe", Utf8ToWide("/c " + cmd).c_str(), nullptr, SW_HIDE);
        return true;
    }
    return false;
}

void AppWindow::ExportSessionText(bool allSessions) {
    wchar_t fileBuf[MAX_PATH] = L"session-output.txt";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    ofn.lpstrDefExt = L"txt";
    if (!GetSaveFileNameW(&ofn)) return;

    std::ofstream out(fileBuf, std::ios::binary);
    if (!out) {
        ShowStatusBanner("Failed to write export file");
        return;
    }
    if (!allSessions) {
        if (PaneSession* p = ActivePane()) {
            out << WideToUtf8(U32ToWide(p->terminal().GetAllText())) << "\r\n";
        }
    } else {
        for (size_t ti = 0; ti < tabs_.size(); ++ti) {
            std::vector<PaneSession*> panes;
            CollectPanes(tabs_[ti]->root.get(), panes);
            for (PaneSession* p : panes) {
                out << "=== Tab " << (ti + 1) << " (" << tabs_[ti]->EffectiveTitle() << ") - " << p->DisplayTitle()
                    << " ===\r\n";
                out << WideToUtf8(U32ToWide(p->terminal().GetAllText())) << "\r\n\r\n";
            }
        }
    }
    ShowStatusBanner("Exported session output to " + WideToUtf8(fileBuf));
}

void AppWindow::SaveWorkspaceState() const {
    Json root = SerializeWorkspace(tabs_, activeTab_);
    std::ofstream out(WorkspaceStatePath(), std::ios::binary);
    if (out) out << root.Dump(2);
}

std::unique_ptr<SplitNode> AppWindow::DeserializeNode(const Json& j, PaneSession** firstPaneOut) {
    if (!j.isObject()) return nullptr;
    std::string type = j["type"].asString("pane");
    if (type == "split") {
        auto node = std::make_unique<SplitNode>();
        node->axis = j["axis"].asString() == "vertical" ? SplitAxis::Vertical : SplitAxis::Horizontal;
        node->ratio = std::clamp(static_cast<float>(j["ratio"].asNumber(0.5)), 0.1f, 0.9f);
        node->first = DeserializeNode(j["first"], firstPaneOut);
        node->second = DeserializeNode(j["second"], firstPaneOut);
        if (node->first && node->second) return node;
    }
    const Profile* prof = settings_.FindProfile(j["profile"].asString());
    if (!prof) prof = &settings_.DefaultProfile();
    auto pane = CreatePaneSession(*prof, j["cwd"].asString());
    auto leaf = std::make_unique<SplitNode>();
    leaf->pane = pane;
    if (firstPaneOut && !*firstPaneOut) *firstPaneOut = pane.get();
    return leaf;
}

bool AppWindow::RestoreWorkspaceState() {
    std::ifstream in(WorkspaceStatePath(), std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    Json root;
    if (!Json::Parse(ss.str(), root)) return false;
    const Json& arr = root["tabs"];
    if (!arr.isArray() || arr.size() == 0) return false;

    for (size_t i = 0; i < arr.size(); ++i) {
        const Json& tj = arr.at(i);
        PaneSession* firstPane = nullptr;
        auto tree = DeserializeNode(tj["tree"], &firstPane);
        if (!tree || !firstPane) continue;
        auto tab = std::make_unique<Tab>();
        tab->id = nextTabId_++;
        tab->title = tj["title"].asString();
        tab->sessionCategory = tj["category"].asString(firstPane->profile().kind);
        tab->section = SectionNameFor(firstPane->profile());
        tab->broadcastInput = tj["broadcast"].asBool(false);
        tab->root = std::move(tree);
        tab->activePane = firstPane;
        tabs_.push_back(std::move(tab));
    }
    if (tabs_.empty()) return false;
    SwitchToTab(std::clamp<size_t>(static_cast<size_t>(root["activeTab"].asInt(0)), 0, tabs_.size() - 1));
    return true;
}

void AppWindow::ApplyWindowBackdrop() {
    if (!hwnd_) return;
    BOOL dark = (settings_.theme != "light") ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

    int backdropType = 1;  // DWMSBT_NONE
    if (settings_.backdrop == "mica") backdropType = 2;     // DWMSBT_MAINWINDOW
    else if (settings_.backdrop == "acrylic") backdropType = 3;  // DWMSBT_TRANSIENTWINDOW
    DwmSetWindowAttribute(hwnd_, DWMWA_SYSTEMBACKDROP_TYPE, &backdropType, sizeof(backdropType));
}

void AppWindow::ToggleFullscreen() {
    DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
    if (!fullscreen_) {
        GetWindowPlacement(hwnd_, &prevPlacement_);
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLongPtrW(hwnd_, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(hwnd_, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            fullscreen_ = true;
        }
    } else {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(hwnd_, &prevPlacement_);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        fullscreen_ = false;
    }
}

void AppWindow::ToggleQuakeWindow() {
    if (IsWindowVisible(hwnd_) && GetForegroundWindow() == hwnd_) {
        ShowWindow(hwnd_, SW_HIDE);
        return;
    }
    if (settings_.quakeMode) {
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            int monW = mi.rcWork.right - mi.rcWork.left;
            int monH = (mi.rcWork.bottom - mi.rcWork.top) / 2;
            SetWindowPos(hwnd_, HWND_TOPMOST, mi.rcWork.left, mi.rcWork.top, monW, monH, SWP_SHOWWINDOW);
        }
    }
    ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(hwnd_);
}

void AppWindow::SwitchToTab(size_t index) {
    if (index >= tabs_.size()) return;
    activeTab_ = index;
    tabs_[index]->lastUsed = ++useCounter_;
    if (ActivePane()) ActivePane()->ClearAlerts();
    ResizeAllPanesToLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// Opens a section's submenu on its most recently used session. If it is already open, moves to the next row, so
// pressing the section's key again steps through it. Returns false if there is no such section.
bool AppWindow::OpenSectionMenu(size_t sectionIndex) {
    RefreshSections();
    if (sectionIndex >= renderState_.sections.size()) return false;
    if (renderState_.overlay == OverlayMode::SectionMenu && renderState_.menuSection == sectionIndex) {
        int count = std::max(1, static_cast<int>(renderState_.overlayItems.size()));
        renderState_.overlaySelected = (renderState_.overlaySelected + 1) % count;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    renderState_.menuSection = sectionIndex;
    renderState_.menuHits.clear();
    OpenOverlay(OverlayMode::SectionMenu);
    uint64_t newest = 0;
    for (size_t i = 0; i < renderState_.overlayItems.size(); ++i) {
        const OverlayItem& item = renderState_.overlayItems[i];
        if (item.actionId != "switchTab") continue;
        uint64_t used = tabs_[static_cast<size_t>(item.indexPayload)]->lastUsed;
        if (used > newest) {
            newest = used;
            renderState_.overlaySelected = static_cast<int>(i);
        }
    }
    return true;
}

// Moves to the next or previous open session, in the order the sections list them.
void AppWindow::CycleTab(int direction) {
    if (tabs_.empty()) return;
    RefreshSections();
    std::vector<size_t> order;
    for (const auto& section : renderState_.sections)
        for (size_t i = 0; i < tabs_.size(); ++i)
            if (tabs_[i]->section == section.name) order.push_back(i);
    auto it = std::find(order.begin(), order.end(), activeTab_);
    if (it == order.end()) return;
    size_t pos = static_cast<size_t>(it - order.begin());
    SwitchToTab(order[(pos + (direction > 0 ? 1 : order.size() - 1)) % order.size()]);
}

// Closes the open session on a submenu row, leaving the submenu open.
void AppWindow::CloseMenuItem(int itemIndex) {
    if (itemIndex < 0 || itemIndex >= static_cast<int>(renderState_.overlayItems.size())) return;
    const OverlayItem& item = renderState_.overlayItems[static_cast<size_t>(itemIndex)];
    if (item.actionId != "switchTab") return;
    CloseTab(static_cast<size_t>(item.indexPayload));
    if (tabs_.empty()) return;  // That was the last session, so the window is gone.
    renderState_.menuHits.clear();
    RebuildOverlayItems();
}

// Claims the show/hide hotkey and Windows-key tab switching, using the keyboard hook for what RegisterHotKey can't.
void AppWindow::ApplyHotkeys() {
    UnregisterHotKey(hwnd_, kGlobalHotkeyQuake);
    KeyChord hooked = settings_.globalHotkey;
    if (hooked.valid()) {
        UINT fsMod = MOD_NOREPEAT;
        if (hooked.mods & kModCtrl) fsMod |= MOD_CONTROL;
        if (hooked.mods & kModAlt) fsMod |= MOD_ALT;
        if (hooked.mods & kModShift) fsMod |= MOD_SHIFT;
        if (hooked.mods & kModWin) fsMod |= MOD_WIN;
        if (RegisterHotKey(hwnd_, kGlobalHotkeyQuake, fsMod, hooked.vk)) hooked = KeyChord();
    }
    // Other modifiers reach the window as ordinary key presses, so only Windows-key combinations need the hook.
    uint8_t tabMods = (settings_.tabSwitchFKeys && (settings_.tabSwitchMods & kModWin)) ? settings_.tabSwitchMods : 0;
    if (!keyHook_.Start(hwnd_, hooked, tabMods)) {
        ShowStatusBanner("Some Windows-key shortcuts are unavailable: the keyboard hook could not be installed", 6000);
    }
}

void AppWindow::ShowStatusBanner(const std::string& msg, UINT durationMs) {
    renderState_.statusBanner = msg;
    SetTimer(hwnd_, kTimerStatus, durationMs, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::ShowToastNotification(const std::string& title, const std::string& body) {
    if (!trayAdded_) {
        nid_.cbSize = sizeof(nid_);
        nid_.hWnd = hwnd_;
        nid_.uID = 1;
        nid_.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
        nid_.uCallbackMessage = WM_APP_TRAY;
        nid_.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wcscpy_s(nid_.szTip, L"Termi-nous");
        Shell_NotifyIconW(NIM_ADD, &nid_);
        trayAdded_ = true;
    }
    nid_.uFlags = NIF_INFO;
    nid_.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(nid_.szInfoTitle, Utf8ToWide(title).c_str(), _TRUNCATE);
    wcsncpy_s(nid_.szInfo, Utf8ToWide(body).c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void AppWindow::HandleFileDrop(HDROP hDrop) {
    PaneSession* p = ActivePane();
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    std::string combined;
    for (UINT i = 0; i < count; ++i) {
        wchar_t path[MAX_PATH];
        if (DragQueryFileW(hDrop, i, path, MAX_PATH)) {
            std::string utf8 = WideToUtf8(path);
            if (i > 0) combined += ' ';
            if (p && p->profile().kind == "wsl") {
                combined += WindowsPathToWsl(utf8);
            } else {
                combined += "\"" + utf8 + "\"";
            }
        }
    }
    DragFinish(hDrop);
    if (!combined.empty()) SendToActiveOrBroadcast(combined);
}

}  // namespace tn
