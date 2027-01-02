#include "AppWindow.h"
#include "ErrorLog.h"
#include "FindFiles.h"
#include "AuditLog.h"
#include "ConnectionBook.h"
#include "CredentialsDialog.h"
#include "AllHostsDialog.h"
#include "SettingsRepositoryDialog.h"
#include "KittyKeys.h"
#include "SmartLinks.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <ctime>
#include <commdlg.h>
#include <dwmapi.h>
#include <fstream>
#include <regex>
#include <shlobj.h>
#include <sstream>

#include "BannerLayout.h"
#include "SearchAll.h"
#include "ShellPaths.h"
#include "PaneGrid.h"
#include "Autostart.h"
#include "ShellIntegration.h"
#include "Timezone.h"
#include "WtImport.h"
#include "PaneDiff.h"
#include "Theme.h"
#include "Secrets.h"
#include "Elevated.h"
#include "Utf.h"
#include "Paste.h"
#include "LoadingScreen.h"

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

namespace tn {

namespace {

// How long loading may take before the loading screen shows: a quick start shows none.
constexpr ULONGLONG kLoadingScreenAfterMs = 300;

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

std::wstring WorkspaceBookPath() {
    return SettingsDirectory() + L"\\workspaces.json";
}

struct ElevatedChoice {
    ElevatedShell shell;
    const char* section;
    const char* profile;
    const char* program;
};
constexpr ElevatedChoice kElevatedChoices[] = {
    {ElevatedShell::Cmd, "Command Prompt", "Command Prompt", "cmd.exe"},
    {ElevatedShell::PowerShell, "PowerShell", "Windows PowerShell", "powershell.exe"},
    {ElevatedShell::Pwsh, "PowerShell", "PowerShell 7", "pwsh.exe"},
    {ElevatedShell::PwshPreview, "PowerShell", "PowerShell 7 Preview", "pwsh.exe"},
    {ElevatedShell::PowerShellX86, "PowerShell", "Windows PowerShell (x86)", "powershell.exe"},
};

// The WSL Settings app, installed with WSL from the Store or GitHub (not with the older WSL built into Windows), or "".
std::wstring WslSettingsApp() {
    wchar_t* folder = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &folder)))
        path = std::wstring(folder) + L"\\WSL\\wslsettings\\wslsettings.exe";
    CoTaskMemFree(folder);
    return !path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES ? path : std::wstring();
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
    if (updateCancel_) *updateCancel_ = true;  // a download under way stops
    if (trayAdded_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        trayAdded_ = false;
    }
}

bool AppWindow::Create(HINSTANCE hInstance, int nCmdShow, bool atLogin, const LaunchRequest& request) {
    hInstance_ = hInstance;
    bool moved = false;
    const std::string hostsMoved = MoveHostsToOnePlace(moved);
    settings_ = LoadSettings();
    if (!settings_.connectionBooks.empty()) {
        ConnectionBookSummary synced;
        std::vector<std::string> bookWarnings;
        SyncConnectionBookFiles(settings_.connectionBooks, synced, bookWarnings);
        if (synced.changed()) settings_ = LoadSettings();
        for (const std::string& w : bookWarnings) settings_.warnings.push_back(w);
    }
    if (!hostsMoved.empty() && !moved) settings_.warnings.push_back(hostsMoved);
    renderState_.settings = &settings_;
    renderState_.tabs = &tabs_;
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = StaticWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                               LR_DEFAULTCOLOR));
    wc.lpszClassName = L"TermiNousWindowClass";
    RegisterClassExW(&wc);

    // Borderless and topmost, attached below the tab bar. WS_THICKFRAME makes its edges resizable.
    DWORD exStyle = WS_EX_ACCEPTFILES | WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
    HWND hwnd = CreateWindowExW(exStyle, wc.lpszClassName, L"Termi-nous", WS_POPUP | WS_THICKFRAME | WS_CLIPCHILDREN, 0, 0, 1280, 800,
                                nullptr, nullptr, hInstance, this);
    if (!hwnd) return false;
    accessibility_.Attach(hwnd_, [this] { return BuildAccessibilitySnapshot(); });

    ApplyWindowBackdrop();

    if (!renderer_.Initialize(hwnd_)) return false;
    renderer_.SetFont(settings_.fontFace, static_cast<float>(settings_.fontSize));
    if (!CreateBar(hInstance)) return false;
    EnsureTrayIcon();
    FollowMonitor();

    SetTimer(hwnd_, kTimerTabBar, 16, nullptr);
    SetTimer(hwnd_, kTimerCursorBlink, 530, nullptr);
    // Whether a newer version is out: just after starting and then hourly, if "checkForUpdates" allows and the last
    // check was a day or more ago ("lastUpdateCheck").
    SetTimer(hwnd_, kTimerUpdateCheck, kFirstUpdateCheckMs, nullptr);

    // Plugins, from the folder next to the program, before the sessions that may need their profiles come back.
    baseProfiles_ = settings_.profiles;
    baseKeybindings_ = settings_.keybindings;
    plugins_ = std::make_unique<PluginManager>(*this);
    SetPluginSessionFactory([this](const Profile& profile, std::function<void(const char*, size_t)> onData,
                                   std::function<void(int)> onExit) {
        return plugins_->CreateSession(profile, std::move(onData), std::move(onExit));
    });
    // The loading screen, while the plugins load and the tabs come back: the panel and the tab bar stay hidden until
    // everything is ready, so nothing can be typed or clicked into Termi-nous before. Only once loading has taken a
    // moment (no flash on a quick start), and not when starting hidden at sign-in.
    LoadingScreen loading;
    const bool quietStart = atLogin && request.empty();
    // On the monitor the panel will open on: the restored workspace's, when it comes back.
    if (settings_.restoreSession) RestorePanelMonitor(SavedWorkspaceMonitor());
    const ULONGLONG loadingBegan = GetTickCount64();
    DWORD testDelayMs = 0;  // TN_TEST_PLUGIN_DELAY_MS: each step made slower, for the live test of this screen
    if (wchar_t buf[16]{}; GetEnvironmentVariableW(L"TN_TEST_PLUGIN_DELAY_MS", buf, 16) > 0)
        testDelayMs = std::min<DWORD>(static_cast<DWORD>(_wtoi(buf)), 5000);
    auto showLoading = [&](const std::wstring& text, size_t step, size_t steps) {
        if (quietStart) return;
        if (!loading.shown()) {
            if (GetTickCount64() - loadingBegan < kLoadingScreenAfterMs) return;
            loading.Show(barMonitor_ ? barMonitor_ : MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST),
                         UiPaletteFor(settings_.theme));
        }
        loading.Update(text, step, steps);
    };
    {
        std::wstring self(32768, L'\0');
        self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
        const std::set<std::string> disabled(settings_.disabledPlugins.begin(), settings_.disabledPlugins.end());
        applyingPlugins_ = true;  // once, after they have all loaded
        plugins_->LoadFolder(std::filesystem::path(self).parent_path() / L"plugins", disabled,
                             [&](const std::string& plugin, size_t step, size_t steps) {
                                 if (testDelayMs && step < steps) Sleep(testDelayMs);
                                 showLoading(plugin.empty() ? std::wstring(L"Opening your tabs...")
                                                            : L"Loading plugins: " + Utf8ToWide(plugin) + L"...",
                                             step, steps);
                             });
        applyingPlugins_ = false;
        ApplyPluginContributions();
        // One that can't be used is said, not just missing.
        for (const auto& e : plugins_->plugins())
            if (!e.loaded && !e.problem.empty() && !disabled.count(e.id))
                settings_.warnings.push_back("The " + e.name + " plugin isn't loaded: " + e.problem);
    }

    if ((!settings_.restoreSession || !RestoreWorkspaceState()) && request.empty()) {
        CreateNewTab(settings_.DefaultProfile());
    }
    if (!request.empty()) OpenLaunchRequest(request);
    if (tabs_.empty()) CreateNewTab(settings_.DefaultProfile());  // the workspace asked for wasn't there
    loading.Close();

    if (!settings_.warnings.empty()) {
        // The settings' own problems come first, then the plugins'.
        const bool plugin = settings_.warnings.front().find(" plugin isn't loaded: ") != std::string::npos;
        const size_t more = settings_.warnings.size() - 1;
        ShowStatusBanner(settings_.warnings.front() +
                             (more ? " (and " + std::to_string(more) + " more: Open Error Log in the command palette)" : ""),
                         6000);
        OfferHelp("termi-nous", plugin ? HelpAt{"Plugins"}.section : kHelpSettingsFile.section);
    } else if (moved && bannerHelp_.first.empty()) {  // not over an error
        ShowStatusBanner(hostsMoved, 8000);
    }
    ApplyHotkeys();
    ApplyAgentAccess();

    RefreshStartAtLogin();
    RefreshExplorerMenu();

    (void)nCmdShow;
    if (atLogin && request.empty()) {
        dismissed_ = true;
        tuck_ = 1.0f;
    } else if (renderState_.overlay != OverlayMode::SectionMenu) {  // a menu the request opened keeps the focus
        SummonPanel();
    }
    ResizeAllPanesToLayout();
    return true;
}

int AppWindow::MessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        Guarded("An unexpected error", [&] {
            if (settingsDialog_.hwnd() &&
                (settingsDialog_.TranslateKey(msg) || IsDialogMessageW(settingsDialog_.hwnd(), &msg)))
                return;
            if (HWND find = FindFilesWindow(); find && IsDialogMessageW(find, &msg)) return;
            if (PluginPaneShortcut(msg)) return;
            if (plugins_) {
                bool handled = false;
                const auto dialogs = plugins_->dialogs();  // a copy: a key may close one
                for (HWND dialog : dialogs)
                    if (IsDialogMessageW(dialog, &msg)) {
                        handled = true;
                        break;
                    }
                if (handled) return;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        });
    }
    // Only now: closed with a plugin's box open, the window goes while that plugin's code is still waiting for the box.
    plugins_.reset();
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
    if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);
    try {
        return self->WndProc(msg, wParam, lParam);
    } catch (...) {
        const std::string why = CurrentExceptionText();
        if (msg == WM_PAINT) ValidateRect(hwnd, nullptr);  // or it is asked to paint again at once, for ever
        // Said once, not each time something that comes by itself (painting, a timer) fails again.
        if (LogError("An unexpected error in the terminal's window (message " + std::to_string(msg) + ")", why))
            Guarded("Telling about an error", [&] {
                self->ShowStatusBanner("Something went wrong: " + why + " Termi-nous goes on. Open Error Log in the command palette has more.", 8000);
                self->OfferHelp("termi-nous", kHelpTrouble.section);
            });
        return 0;
    }
}

LRESULT AppWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    static const UINT showRunning = RegisterWindowMessageW(kShowRunningInstance);
    if (msg == showRunning && showRunning != 0) {
        // Started again while running: show this one.
        SummonPanel();
        SetForegroundWindow(hwnd_);
        return 0;
    }
    if (msg == taskbarCreated_ && taskbarCreated_ != 0) {
        trayAdded_ = false;  // Explorer restarted and lost the icon.
        EnsureTrayIcon();
        return 0;
    }
    switch (msg) {
        // The client area covers the whole window, so there is no frame to draw.
        case WM_NCCALCSIZE:
            if (wParam) return 0;
            break;
        case WM_NCPAINT:
            return 0;
        case WM_NCACTIVATE:
            return DefWindowProcW(hwnd_, msg, wParam, -1);
        case WM_NCHITTEST:
            return HitTestPanel(lParam);
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize = POINT{400, 150};
            return 0;
        }
        case WM_ENTERSIZEMOVE:
            sizing_ = true;
            return 0;
        case WM_SIZING:
            OnPanelSizing(wParam, reinterpret_cast<RECT*>(lParam));
            return TRUE;
        case WM_EXITSIZEMOVE:
            OnPanelSized();
            return 0;
        case WM_APP_TRAY:
            if (LOWORD(lParam) == WM_LBUTTONUP) TogglePanelFromTray();
            else if (LOWORD(lParam) == WM_RBUTTONUP) ShowTrayMenu();
            else if (LOWORD(lParam) == NIN_BALLOONUSERCLICK && toastAction_) {
                std::function<void()> action = std::move(toastAction_);
                toastAction_ = nullptr;
                action();
            } else if (LOWORD(lParam) == NIN_BALLOONTIMEOUT) {
                toastAction_ = nullptr;
            }
            return 0;

        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            // The cursor shows whether typing goes to the terminal.
            renderState_.keyboardFocus = msg == WM_SETFOCUS;
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;  // and on to Windows' own handling

        case WM_ACTIVATE:
            // Back in use, the keyboard goes where it was, such as the AI Assistant's box, rather than to the window
            // itself (which is what Windows does), so the panel sliding away and back loses nothing.
            if (LOWORD(wParam) == WA_INACTIVE) {
                const HWND focus = GetFocus();
                focusOnDeactivate_ = focus && IsChild(hwnd_, focus) ? focus : nullptr;
            } else if (!HIWORD(wParam) && focusOnDeactivate_ && IsWindow(focusOnDeactivate_) &&
                       IsChild(hwnd_, focusOnDeactivate_) && IsWindowVisible(focusOnDeactivate_)) {
                SetFocus(focusOnDeactivate_);
                return 0;
            }
            break;

        case WM_SIZE: {
            UINT w = LOWORD(lParam), h = HIWORD(lParam);
            renderer_.Resize(w, h);
            ResizeAllPanesToLayout();
            LayoutSidePanel();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_DPICHANGED: {
            return 0;  // PlacePanel follows the monitor's DPI.
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            renderState_.activeTab = activeTab_;
            // The item under the mouse, again: typing filters the list and the arrow keys scroll it under a mouse
            // that hasn't moved.
            renderState_.overlayHover = -1;
            if (mouseTracked_ && renderState_.overlay != OverlayMode::None &&
                renderState_.overlay != OverlayMode::SectionMenu) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd_, &pt);
                const int hit = renderer_.OverlayHit(renderState_, static_cast<float>(pt.x) / renderer_.dpiScale(),
                                                     static_cast<float>(pt.y) / renderer_.dpiScale());
                renderState_.overlayHover = hit >= 0 ? hit : -1;
            }
            renderer_.Render(renderState_);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;

        case WM_TIMER: {
            if (wParam == kTimerTabBar) {
                TickPanel();
                // The rest of a flood of output, a slice each time, after the painting and keys waiting meanwhile.
                for (auto& tab : tabs_) {
                    std::vector<PaneSession*> panes;
                    CollectPanes(tab->root.get(), panes);
                    for (PaneSession* p : panes)
                        if (p->HasPendingOutput()) TakeOutput(p);
                }
                for (auto& win : detached_) {
                    std::vector<PaneSession*> panes;
                    win->CollectAllPanes(panes);
                    for (PaneSession* p : panes)
                        if (p->HasPendingOutput()) TakeOutput(p);
                }
            } else if (wParam == kTimerCursorBlink) {
                ShowAgentMarks();  // one may have been let go for being idle
                InvalidateBar();  // Also keeps the bar's session counts and activity dots current.
                // The hosts' clocks when the minute changes.
                if (!renderer_.hostClocks().empty() && std::time(nullptr) / 60 != renderer_.hostClockMinute())
                    InvalidateRect(hwnd_, nullptr, FALSE);
                bool late = false;
                for (auto& tab : tabs_) {
                    std::vector<PaneSession*> panes;
                    CollectPanes(tab->root.get(), panes);
                    for (PaneSession* p : panes) late = p->FlushHeldOutput() || late;
                }
                if (late) InvalidateRect(hwnd_, nullptr, FALSE);
                for (auto& win : detached_) {
                    win->TickClocks();
                    bool winLate = false;
                    std::vector<PaneSession*> panes;
                    win->CollectAllPanes(panes);
                    for (PaneSession* p : panes) winLate = p->FlushHeldOutput() || winLate;
                    if (winLate) win->Repaint();
                }
                if (settings_.cursorBlink) {
                    renderState_.cursorBlinkOn = !renderState_.cursorBlinkOn;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    for (auto& win : detached_) win->SetCursorBlink(renderState_.cursorBlinkOn);
                }
            } else if (wParam == kTimerStatus) {
                KillTimer(hwnd_, kTimerStatus);
                renderState_.statusBanner.clear();
                bannerAction_ = nullptr;
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (wParam == kTimerStopServers) {
                TickStoppingServers();
            } else if (wParam == kTimerUpdateCheck) {
                SetTimer(hwnd_, kTimerUpdateCheck, kNextUpdateCheckMs, nullptr);
                if (settings_.checkForUpdates && update::CheckDue(settings_.lastUpdateCheck, std::time(nullptr)))
                    CheckForUpdates(false);
            }
            return 0;
        }

        case WM_APP_AGENT:
            RunAgentTasks();
            return 0;

        case WM_APP_UPDATE:
            OnUpdateMessage(wParam, lParam);
            return 0;

        case WM_APP_SESSION_OUTPUT: {
            uint64_t id = static_cast<uint64_t>(wParam);
            for (auto& tab : tabs_) {
                std::vector<PaneSession*> panes;
                CollectPanes(tab->root.get(), panes);
                for (PaneSession* p : panes)
                    if (p->id() == id) TakeOutput(p);
            }
            for (auto& win : detached_) {
                if (PaneSession* p = win->FindPane(id)) TakeOutput(p);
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
                        if (settings_.notifications && !stopping_ && !IsPanelFocused()) {
                            ShowToastNotification("Session Finished", p->DisplayTitle() + " exited (" + std::to_string(code) + ")");
                        }
                        TellOfFailedSession(*p, code);
                        InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
            }
            for (auto& win : detached_) {
                if (PaneSession* p = win->FindPane(id)) {
                    const bool focused = (p == win->activePane()) && (GetForegroundWindow() == win->hwnd());
                    p->DrainOutput(focused);
                    std::string exitText = "\r\n\x1b[90m[Process exited with code " + std::to_string(code) + "]\x1b[0m\r\n";
                    p->terminal().Feed(exitText);
                    if (settings_.notifications && !stopping_ && !focused) {
                        ShowToastNotification("Session Finished", p->DisplayTitle() + " exited (" + std::to_string(code) + ")");
                    }
                    TellOfFailedSession(*p, code);
                    win->UpdateTitle();
                    win->Repaint();
                }
            }
            return 0;
        }

        case WM_APP_DETACHED_ACTION: {
            auto* win = reinterpret_cast<DetachedWindow*>(lParam);
            if (wParam == kDetachedActionClosed) OnDetachedWindowClosed(win);
            else if (wParam == kDetachedActionMergeTab) ReattachWindow(win, false);
            else if (wParam == kDetachedActionMergePane) ReattachWindow(win, true);
            return 0;
        }

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (OnKeyMessage(hwnd_, wParam, lParam)) return 0;
            break;

        case WM_CHAR:
        case WM_SYSCHAR:
            if (HandleChar(static_cast<wchar_t>(wParam))) return 0;
            break;

        case WM_LBUTTONDOWN: {
            SetFocus(hwnd_);
            const float x = static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale();
            const float y = static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale();
            // A click on the status message closes it, and goes no further, but for doing what it offers ("Click
            // here to update").
            if (!renderState_.statusBanner.empty() && renderer_.bannerRect().contains(x, y)) {
                const bool help = renderer_.bannerHelpRect().contains(x, y);
                std::function<void()> action = std::move(bannerAction_);
                DismissStatusBanner();
                if (help) ShowHelp(bannerHelp_.first, bannerHelp_.second);
                else if (action) action();
                return 0;
            }
            if (renderState_.focusMode && renderer_.focusBannerRect().contains(x, y)) {
                ExecuteAction("toggleFocusMode");
                return 0;
            }
            OnMouseDown(x, y, false);
            return 0;
        }

        case WM_RBUTTONDOWN:
            OnMouseDown(static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale(),
                        static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale(), true);
            return 0;

        case WM_MOUSEMOVE: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale();
            const float y = static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale();
            TrackBannerHover(x, y);
            OnMouseMove(x, y);
            return 0;
        }

        case WM_MOUSELEAVE:
            mouseTracked_ = false;
            TrackBannerHover(-1.0f, -1.0f);
            if (renderState_.overlayHover >= 0) {
                renderState_.overlayHover = -1;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            if (renderState_.linkHover) {
                renderState_.linkHover = false;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && renderState_.focusMode) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd_, &pt);
                if (renderer_.focusBannerRect().contains(static_cast<float>(pt.x) / renderer_.dpiScale(),
                                                         static_cast<float>(pt.y) / renderer_.dpiScale())) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            // Over the palette and the other lists drawn over the terminal: a hand on an item, which a click chooses,
            // and the arrow on the rest of the box; the terminal's I-beam elsewhere.
            if (LOWORD(lParam) == HTCLIENT && renderState_.overlay != OverlayMode::None &&
                renderState_.overlay != OverlayMode::SectionMenu) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd_, &pt);
                const int hit = renderer_.OverlayHit(renderState_, static_cast<float>(pt.x) / renderer_.dpiScale(),
                                                     static_cast<float>(pt.y) / renderer_.dpiScale());
                if (hit != Renderer::kOverlayOutside) {
                    SetCursor(LoadCursorW(nullptr, hit >= 0 ? IDC_HAND : IDC_ARROW));
                    return TRUE;
                }
            }
            // Over a link: a hand, showing that Ctrl+Click will follow it.
            if (LOWORD(lParam) == HTCLIENT && renderState_.overlay == OverlayMode::None) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd_, &pt);
                if (LinkHoverAt(static_cast<float>(pt.x) / renderer_.dpiScale(),
                                static_cast<float>(pt.y) / renderer_.dpiScale())) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            break;

        case WM_LBUTTONUP:
            OnMouseUp(static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale(),
                      static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale());
            return 0;

        case WM_CAPTURECHANGED:
            draggingPane_ = nullptr;
            draggingPaneMoved_ = false;
            draggingDivider_ = nullptr;
            selecting_ = false;
            selectingPane_ = nullptr;
            return 0;

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            POINT at{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};  // on the screen
            // Over a plugin's side panel, the wheel is the panel's.
            if (plugins_ && plugins_->sidePanel().hwnd) {
                RECT panel{};
                GetWindowRect(plugins_->sidePanel().hwnd, &panel);
                if (IsWindowVisible(plugins_->sidePanel().hwnd) && PtInRect(&panel, at))
                    return SendMessageW(plugins_->sidePanel().hwnd, msg, wParam, lParam);
            }
            ScreenToClient(hwnd_, &at);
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

        case WM_LBUTTONDBLCLK: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale();
            const float y = static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale();
            SetFocus(hwnd_);
            OnMouseDown(x, y, false);
            return 0;
        }

        case WM_COPYDATA: {
            // Another copy started with a request for a session (Explorer's "Open in Termi-nous", a Jump List).
            const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
            if (!data || data->dwData != kLaunchCopyDataId || !data->lpData || data->cbData > 65536) return FALSE;
            OpenLaunchRequest(DecodeLaunchRequest(std::string(static_cast<const char*>(data->lpData), data->cbData)));
            return TRUE;
        }

        case WM_HOTKEY:
        case WM_APP_HOTKEY:
            OnHotkey(static_cast<int>(wParam));
            return 0;

        case WM_APP_POPOUT_CLOSED:
            for (size_t i = 0; i < tabs_.size(); ++i) {
                std::vector<PaneSession*> panes;
                CollectPanes(tabs_[i]->root.get(), panes);
                const auto pane = std::find_if(panes.begin(), panes.end(), [&](PaneSession* p) {
                    return p->embeddedWindow() == reinterpret_cast<void*>(wParam);
                });
                if (pane == panes.end()) continue;
                ClosePane(i, *pane);
                break;
            }
            return 0;

        case WM_CLOSE:
            if (stopping_ && !stopping_->finishing) return 0;  // closing already
            if (settings_.restoreSession) SaveWorkspaceState();
            if (!StopServersFirst([this] { DestroyWindow(hwnd_); })) DestroyWindow(hwnd_);
            return 0;

        case WM_ENDSESSION:
            // Signing out or shutting down: Windows ends the program once this returns, so it waits here.
            if (const bool already = stopping_ != nullptr; wParam && (already || InterruptServers())) {
                ShutdownBlockReasonCreate(hwnd_, L"Stopping AI servers");
                while (!ServersStopped(stopping_->servers)) Sleep(50);
                if (!already) stopping_.reset();
                ShutdownBlockReasonDestroy(hwnd_);
            }
            return 0;

        case WM_GETOBJECT: {
            LRESULT uiaRes = 0;
            if (accessibility_.HandleGetObject(wParam, lParam, uiaRes)) return uiaRes;
            return DefWindowProcW(hwnd_, msg, wParam, lParam);
        }

        case WM_DESTROY:
            StopAgents();  // first: they use everything below
            accessibility_.Detach();
            keyHook_.Stop();
            settingsDialog_.Close();
            CloseFindFiles();  // ends its search thread
            if (bar_) DestroyWindow(bar_);
            for (auto& win : detached_) win->DestroySilently();
            {
                // Out of the lists before they go: closing a session can send this window messages (the Remote
                // Desktop control does), and those walk tabs_ and detached_.
                auto closingWindows = std::move(detached_);
                auto closingTabs = std::move(tabs_);
                detached_.clear();
                tabs_.clear();
                closedPanes_.clear();
                closingWindows.clear();
                closingTabs.clear();
            }
            SetPluginSessionFactory(nullptr);  // the plugins themselves go once the message loop has ended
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
    effective.shellIntegration = settings_.shellIntegration;
    if (IsRemoteKind(effective.kind)) {
        const std::string tz = EffectiveTimezone(effective.timezone, std::string());
        if (const std::string posixTz = PosixTzValue(tz); !posixTz.empty()) {
            const bool hasTz = std::any_of(effective.environment.begin(), effective.environment.end(),
                                           [](const auto& kv) { return _stricmp(kv.first.c_str(), "TZ") == 0; });
            if (!hasTz) effective.environment.push_back({"TZ", posixTz});
        }
    }
    auto pane = std::make_shared<PaneSession>(nextPaneId_++, effective, 80, 24, settings_.scrollback,
                                              settings_.triggers, settings_.logDirectory, settings_.auditLogging);
    std::string err;
    if (!pane->Start(hwnd_, &err)) {
        const HelpAt ours{"Sessions that don't start"};
        ShowErrorBanner("Failed to start " + effective.name + ": " + err, 6000,
                        HelpExists(effective.plugin) ? HelpAt{kHelpTrouble.section, effective.plugin.c_str()} : ours);
    }
    return pane;
}

void AppWindow::OpenLaunchRequest(const LaunchRequest& request) {
    if (!request.workspace.empty()) {
        OpenNamedWorkspace(request.workspace);
        SummonPanel();
        return;
    }
    Profile profile = settings_.DefaultProfile();
    if (!request.profile.empty()) {
        if (const Profile* found = settings_.FindProfile(request.profile)) profile = *found;
        else ShowErrorBannerFor("There is no profile called " + request.profile + "; the default one is used", 5000, "termi-nous", HelpAt{"Sessions that don't start"}.section);
    }
    if (!request.dir.empty()) {
        const DWORD attrs = GetFileAttributesW(Utf8ToWide(request.dir).c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) profile.startingDirectory = request.dir;
        else ShowErrorBannerFor("No such folder: " + request.dir, 5000, "termi-nous", HelpAt{"Sessions that don't start"}.section);
    }
    SummonPanel();  // first: one that asks opens a menu, which closes when the panel takes the focus
    CreateNewTab(profile);
}

void AppWindow::CreateNewTab(const Profile& profile, const std::string& contextTitle) {
    if (profile.chooseVariant && profile.variant.empty()) {
        OpenPortMenu(profile);
        return;
    }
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

// Opens a shell as administrator. Windows asks for approval, depending on its settings.
void AppWindow::CreateElevatedTab(ElevatedShell shell, const std::string& target) {
    const ElevatedChoice* choice = nullptr;
    for (const auto& c : kElevatedChoices)
        if (c.shell == shell) choice = &c;
    // Or a profile that says it can run as administrator: another PowerShell found, or a plugin's, such as Git Bash.
    const Profile* fromPlugin = nullptr;
    for (const Profile& p : settings_.profiles)
        if (!choice && !fromPlugin && p.elevatable == shell && p.elevatedTarget == target) fromPlugin = &p;
    if (!choice && !fromPlugin) return;
    const std::string name = choice ? choice->profile : fromPlugin->name;
    if (!IsElevatedShellAvailable(shell, target)) {
        ShowErrorBannerFor(name + " is not installed where it can run as administrator", 5000, "termi-nous", HelpAt{"Sessions that don't start"}.section);
        return;
    }
    Profile profile;
    if (const Profile* p = settings_.FindProfile(name)) profile = *p;  // just for its appearance
    profile.name = name;
    profile.type = ProfileType::Local;
    profile.kind = "local";
    // What runs elevated is fixed by Elevated.cpp; this only decides the section and how paths are typed.
    profile.commandLine = choice ? choice->program : fromPlugin->plugin.empty() ? "pwsh.exe" : fromPlugin->commandLine;
    profile.section = choice ? "" : fromPlugin->section;
    profile.plugin.clear();
    profile.startupCommand.clear();
    profile.elevated = shell;
    profile.elevatedTarget = target;
    CreateNewTab(profile);
}

// Before panes or dividers go or move: until the next paint the mouse would still find them where they were drawn, and a
// drag of one, or a selection in one, ends.
void AppWindow::ForgetLayout() {
    renderState_.paneLayouts.clear();
    renderState_.dividerHits.clear();
    if (GetCapture() == hwnd_) ReleaseCapture();  // WM_CAPTURECHANGED
}

namespace {

constexpr ULONGLONG kServerStopMs = 20000;

// Ctrl+C to the pane's session, which is how AI servers are told to stop, if there are any in it: those there are.
std::vector<AiServer> InterruptServersIn(PaneSession& pane) {
    std::vector<AiServer> servers = AiServersIn(pane.processId());
    if (!servers.empty()) pane.SendReport("\x03");
    return servers;
}

}  // namespace

bool AppWindow::InterruptServers() {
    auto stopping = std::make_unique<StoppingServers>();
    std::vector<PaneSession*> panes;
    for (auto& tab : tabs_) CollectPanes(tab->root.get(), panes);
    for (auto& win : detached_) win->CollectAllPanes(panes);
    for (PaneSession* p : panes)
        for (AiServer& s : InterruptServersIn(*p)) stopping->servers.push_back({std::move(s), GetTickCount64() + kServerStopMs});
    // Those in closed panes have had theirs; the panes stay until all is done.
    for (ClosedPane& c : closedPanes_) {
        std::move(c.servers.begin(), c.servers.end(), std::back_inserter(stopping->servers));
        c.servers.clear();
    }
    if (stopping->servers.empty()) return false;
    stopping_ = std::move(stopping);
    return true;
}

bool AppWindow::ServersStopped(std::vector<StoppingServer>& servers) {
    std::erase_if(servers, [](const StoppingServer& s) {
        if (WaitForSingleObject(s.server.process, 0) == WAIT_TIMEOUT) {
            if (GetTickCount64() < s.deadline) return false;
            LogError("Stopping an AI server before closing", "it hadn't stopped 20 seconds after Ctrl+C, so it was ended: " + RedactSecrets(s.server.commandLine));
            TerminateProcess(s.server.process, 1);
            WaitForSingleObject(s.server.process, 1000);
        }
        CloseHandle(s.server.process);
        return true;
    });
    return servers.empty();
}

void AppWindow::StopServersIn(const std::shared_ptr<PaneSession>& pane) {
    if (stopping_ && !stopping_->finishing) {  // told to stop already, as Termi-nous is closing
        closedPanes_.push_back({pane, {}});
        return;
    }
    std::vector<StoppingServer> servers;
    for (AiServer& s : InterruptServersIn(*pane)) servers.push_back({std::move(s), GetTickCount64() + kServerStopMs});
    if (servers.empty()) return;
    closedPanes_.push_back({pane, std::move(servers)});
    ShowStatusBanner("Closed. Its AI server is stopping...", 21000);
    SetTimer(hwnd_, kTimerStopServers, 50, nullptr);
}

void AppWindow::StopServersIn(const SplitNode* node) {
    if (!node) return;
    if (node->isLeaf()) return StopServersIn(node->pane);
    StopServersIn(node->first.get());
    StopServersIn(node->second.get());
}

void AppWindow::TickStoppingServers() {
    // Nothing else reads what these print, and a server can't stop while it waits for that.
    for (ClosedPane& c : closedPanes_) c.pane->DrainOutput(false);
    if (stopping_) {
        if (stopping_->finishing || !ServersStopped(stopping_->servers)) return;
        stopping_->finishing = true;
        std::exchange(stopping_->then, nullptr)();
        stopping_.reset();
    }
    const auto done = std::stable_partition(closedPanes_.begin(), closedPanes_.end(), [](ClosedPane& c) { return !ServersStopped(c.servers); });
    if (done != closedPanes_.end()) {
        const std::vector<ClosedPane> gone(std::make_move_iterator(done), std::make_move_iterator(closedPanes_.end()));
        closedPanes_.erase(done, closedPanes_.end());
        if (closedPanes_.empty()) ShowStatusBanner("The closed session's AI server has stopped.", 3000);
    }
    if (closedPanes_.empty()) KillTimer(hwnd_, kTimerStopServers);
}

bool AppWindow::StopServersFirst(std::function<void()> then) {
    if (stopping_) return !stopping_->finishing;  // being stopped already, for an exit asked for before
    if (!InterruptServers()) return false;
    stopping_->then = std::move(then);
    ShowStatusBanner(stopping_->servers.size() == 1 ? "Stopping the AI server before closing..." : "Stopping the AI servers before closing...", 21000);
    SetTimer(hwnd_, kTimerStopServers, 50, nullptr);
    return true;
}

void AppWindow::CloseTab(size_t index) {
    if (index >= tabs_.size()) return;
    // The last one closes Termi-nous.
    if (tabs_.size() == 1 && detached_.empty() && StopServersFirst([this] { CloseTab(0); })) return;
    ForgetLayout();
    const std::string section = tabs_[index]->section;
    // Out of the list before it goes, as closing it can send this window messages that walk tabs_.
    std::unique_ptr<Tab> closingTab = std::move(tabs_[index]);
    tabs_.erase(tabs_.begin() + static_cast<ptrdiff_t>(index));
    StopServersIn(closingTab->root.get());
    closingTab.reset();
    if (tabs_.empty()) {
        if (detached_.empty()) {
            if (settings_.restoreSession) SaveWorkspaceState();
            DestroyWindow(hwnd_);
            return;
        }
        activeTab_ = 0;
        InvalidateBar();
        InvalidateRect(hwnd_, nullptr, FALSE);
        DismissPanel();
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
    accessibility_.NotifyNameChanged();
    accessibility_.NotifyTextChanged();
}

void AppWindow::CloseActivePane() {
    Tab* tab = ActiveTab();
    if (tab && tab->activePane) ClosePane(activeTab_, tab->activePane);
}

void AppWindow::ClosePane(size_t tabIndex, PaneSession* closing) {
    Tab* tab = tabs_[tabIndex].get();
    if (tab->root->isLeaf()) {
        CloseTab(tabIndex);
        return;
    }
    ForgetLayout();
    if (tab->zoomedPane == closing) tab->zoomedPane = nullptr;
    // Out of the tree, and no longer the active pane, before it goes: closing it can send this window messages.
    if (std::shared_ptr<PaneSession> gone = ExtractPaneNode(tab->root, closing)) {
        std::vector<PaneSession*> remaining;
        CollectPanes(tab->root.get(), remaining);
        if (tab->activePane == closing) tab->activePane = remaining.empty() ? nullptr : remaining.front();
        StopServersIn(gone);
        gone.reset();
        ResizeAllPanesToLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void AppWindow::SplitActivePane(SplitAxis axis, const Profile* profileOverride) {
    Tab* tab = ActiveTab();
    if (!tab || !tab->activePane) return;
    const Profile& prof = profileOverride ? *profileOverride : tab->activePane->profile();
    std::string cwd = tab->activePane->terminal().workingDirectory();
    const uint64_t from = tab->activePane->id();
    auto newPane = CreatePaneSession(prof, cwd);
    // A plugin's session may have asked for a password, and the pane been closed or left meanwhile.
    tab = ActiveTab();
    if (!tab || !tab->activePane || tab->activePane->id() != from) return;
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

void AppWindow::SwapActivePaneNext() {
    Tab* tab = ActiveTab();
    if (!tab || !tab->activePane) return;
    std::vector<PaneSession*> panes;
    CollectPanes(tab->root.get(), panes);
    if (panes.size() <= 1) {
        ShowStatusBanner("Split the tab into two or more panes before swapping");
        return;
    }
    auto it = std::find(panes.begin(), panes.end(), tab->activePane);
    size_t idx = (it == panes.end()) ? 0 : static_cast<size_t>(it - panes.begin());
    PaneSession* next = panes[(idx + 1) % panes.size()];
    if (SwapPanes(tab->root.get(), tab->activePane, next)) {
        ResizeAllPanesToLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

DetachedHost AppWindow::MakeDetachedHost() {
    DetachedHost h;
    h.mainHwnd = hwnd_;
    h.closingPane = [this](const std::shared_ptr<PaneSession>& pane) { StopServersIn(pane); };
    h.settings = &settings_;
    h.createPane = [this](const Profile& prof, const std::string& cwd) { return CreatePaneSession(prof, cwd); };
    h.translateKey = [this](UINT vk, uint8_t mods, bool appCursor) { return TranslateKeyToVt(vk, mods, appCursor); };
    h.setClipboard = [this](const std::wstring& text) { SetClipboardText(text); };
    h.checkPasteSafety = [this](const std::wstring& text) { return CheckPasteSafety(text); };
    return h;
}

void AppWindow::DetachActiveTab() {
    Tab* tab = ActiveTab();
    if (!tab) return;
    std::vector<PaneSession*> panes;
    CollectPanes(tab->root.get(), panes);
    for (PaneSession* p : panes) {
        if (p->embeddedWindow()) {
            ShowStatusBanner("Use 'Pop Out or Put Back the Window in This Pane' for embedded windows", 5000);
            return;
        }
    }
    ForgetLayout();
    std::unique_ptr<Tab> extracted = DetachTabAt(tabs_, activeTab_, activeTab_);
    if (!extracted) return;
    auto win = std::make_unique<DetachedWindow>();
    if (!win->Create(hInstance_, MakeDetachedHost(), std::move(extracted))) {
        ShowErrorBanner("Could not open detached window", 5000, HelpAt{"Sessions that don't start"});
        return;
    }
    detached_.push_back(std::move(win));
    if (tabs_.empty()) {
        DismissPanel();
    } else {
        SwitchToTab(activeTab_);
    }
    InvalidateBar();
    InvalidateRect(hwnd_, nullptr, FALSE);
    accessibility_.NotifyNameChanged();
    accessibility_.NotifyTextChanged();
}

void AppWindow::DetachActivePane() {
    Tab* tab = ActiveTab();
    if (!tab || !tab->activePane) return;
    if (tab->activePane->embeddedWindow()) {
        ShowStatusBanner("Use 'Pop Out or Put Back the Window in This Pane' for embedded windows", 5000);
        return;
    }
    if (tab->root && tab->root->isLeaf()) {
        DetachActiveTab();
        return;
    }
    ForgetLayout();
    std::unique_ptr<Tab> extracted = DetachPaneToTab(*tab, tab->activePane, nextTabId_++);
    if (!extracted) return;
    auto win = std::make_unique<DetachedWindow>();
    if (!win->Create(hInstance_, MakeDetachedHost(), std::move(extracted))) {
        ShowErrorBanner("Could not open detached window", 5000, HelpAt{"Sessions that don't start"});
        return;
    }
    detached_.push_back(std::move(win));
    ResizeAllPanesToLayout();
    InvalidateBar();
    InvalidateRect(hwnd_, nullptr, FALSE);
    accessibility_.NotifyNameChanged();
    accessibility_.NotifyTextChanged();
}

void AppWindow::ReattachWindow(DetachedWindow* win, bool asPane) {
    if (!win) return;
    auto it = std::find_if(detached_.begin(), detached_.end(),
                           [win](const std::unique_ptr<DetachedWindow>& w) { return w.get() == win; });
    if (it == detached_.end()) return;
    std::unique_ptr<Tab> tab = (*it)->TakeTab();
    (*it)->DestroySilently();
    detached_.erase(it);
    if (!tab) return;

    if (asPane && tab->root && tab->root->isLeaf() && ActiveTab()) {
        std::shared_ptr<PaneSession> pane = std::move(tab->root->pane);
        ForgetLayout();
        MergePaneIntoTab(*ActiveTab(), std::move(pane), SplitAxis::Horizontal);
        ResizeAllPanesToLayout();
        SummonPanel();
        ShowStatusBanner("Merged detached pane into active tab");
    } else {
        const size_t idx = MergeTabInto(tabs_, std::move(tab), activeTab_);
        SwitchToTab(idx);
        SummonPanel();
        ShowStatusBanner("Merged detached window back into main window");
    }
    InvalidateBar();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::ReattachAllWindows() {
    if (detached_.empty()) {
        ShowStatusBanner("No detached windows are open");
        return;
    }
    const size_t count = detached_.size();
    while (!detached_.empty()) {
        auto win = std::move(detached_.back());
        detached_.pop_back();
        std::unique_ptr<Tab> tab = win->TakeTab();
        win->DestroySilently();
        if (tab) {
            MergeTabInto(tabs_, std::move(tab), activeTab_);
        }
    }
    if (!tabs_.empty()) SwitchToTab(activeTab_);
    SummonPanel();
    InvalidateBar();
    ShowStatusBanner("Merged " + std::to_string(count) + (count == 1 ? " detached window" : " detached windows") +
                     " back into main window");
}

void AppWindow::OnDetachedWindowClosed(DetachedWindow* win) {
    if (!win) return;
    auto it = std::find_if(detached_.begin(), detached_.end(),
                           [win](const std::unique_ptr<DetachedWindow>& w) { return w.get() == win; });
    if (it != detached_.end()) {
        if (tabs_.empty() && detached_.size() == 1 && StopServersFirst([this, win] { OnDetachedWindowClosed(win); })) return;
        (*it)->DestroySilently();
        // Out of the list before it goes, as closing its sessions can send this window messages that walk it.
        std::unique_ptr<DetachedWindow> closingWindow = std::move(*it);
        detached_.erase(it);
        if (closingWindow->tab()) StopServersIn(closingWindow->tab()->root.get());
        closingWindow.reset();
    }
    if (tabs_.empty() && detached_.empty()) {
        if (settings_.restoreSession) SaveWorkspaceState();
        DestroyWindow(hwnd_);
    }
}

void AppWindow::ResizeAllPanesToLayout() {
    if (!hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float scale = renderer_.dpiScale();
    float w = static_cast<float>(rc.right - rc.left) / scale;
    float h = static_cast<float>(rc.bottom - rc.top) / scale;
    RectF area{0.0f, 0.0f, std::max(100.0f, w - renderState_.reservedRight), std::max(60.0f, h)};

    if (Tab* tab = ActiveTab()) {
        std::vector<PaneLayout> layouts;
        std::vector<DividerHit> divs;
        ComputePaneLayout(tab->root.get(), tab->zoomedPane, area, Renderer::kPaneGap, layouts, divs);
        // Each measured in the font it will be drawn in: after Ctrl + or -, the new size, not the one last drawn (which
        // left too many rows for a bigger font, the prompt below the bottom of the pane where it couldn't be seen).
        FitPanesToLayout(layouts, settings_, renderState_.fontZoomDelta, Renderer::kPaneHeaderHeight,
                         [this](const PaneFont& font) {
                             renderer_.SetFont(font.face, font.size);
                             return CellMetrics{renderer_.cellWidth(), renderer_.cellHeight()};
                         });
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
    if (action == "findAll") { OpenOverlay(OverlayMode::SearchAll); return true; }
    if (action == "findFiles") { ShowFindFilesWindow(); return true; }
    if (action == "copy") { CopySelectionToClipboard(); return true; }
    if (action == "paste") { PasteFromClipboard(); return true; }
    if (action == "clipboardHistory") { OpenOverlay(OverlayMode::ClipboardHistory); return true; }
    if (action == "commandHistory") { OpenOverlay(OverlayMode::CommandHistory); return true; }
    if (action == "renameTab") { OpenOverlay(OverlayMode::RenameTab); return true; }
    if (action == "saveWorkspace") { OpenOverlay(OverlayMode::SaveWorkspace); return true; }
    if (action == "comparePanes") {
        if (ActivePane()) OpenOverlay(OverlayMode::ComparePanes);
        return true;
    }
    if (action == "copySelections") { CopySelections(); return true; }
    if (action == "compareSelections") { CompareSelections(); return true; }
    if (action == "exportSession") { ExportSessionText(false); return true; }
    if (action == "exportAllSessions") { ExportSessionText(true); return true; }
    if (action == "exportSessionRedacted") { ExportSessionText(false, true); return true; }
    if (action == "exportAllSessionsRedacted") { ExportSessionText(true, true); return true; }
    if (action == "toggleRecording") { ToggleSessionRecording(); return true; }
    if (action == "openLogsFolder") { OpenLogsFolder(); return true; }
    if (action == "secretVault") {
        ShowCredentialsDialog(hwnd_, *plugins_, [this] { ExecuteAction("reloadSettings"); });
        return true;
    }
    if (action == "agentAccess") { ShowAgentAccess(); return true; }
    if (action == "allHosts") { ShowAllHostsDialog(hwnd_, *plugins_); return true; }
    if (action == "uploadSettings") { ShowSettingsUploadDialog(hwnd_); return true; }
    if (action == "restoreSettings") {
        ShowSettingsRestoreDialog(hwnd_, [this](const std::vector<std::string>& files) {
            const auto has = [&](const char* name) { return std::find(files.begin(), files.end(), name) != files.end(); };
            if (has("workspace.json")) keepWorkspaceFile_ = true;
            if (has("settings.json")) ExecuteAction("reloadSettings");
            else RefreshJumpList();  // the named workspaces
        });
        return true;
    }
    if (action == "exportConnectionBook") { ExportConnectionBook(); return true; }
    if (action == "importConnectionBook") { ImportConnectionBook(); return true; }
    if (action == "syncConnectionBooks") { SyncConnectionBooks(); return true; }
    if (action == "chooseIconPack") { OpenOverlay(OverlayMode::IconPacks); return true; }
    if (action == "importIconPack") { ImportIconPack(); return true; }
    if (action == "toggleTabBar") {
        settings_.tabBarAutoHide = !settings_.tabBarAutoHide;
        std::string error;
        if (!UpdateSettingsFile({{"tabBarAutoHide", settings_.tabBarAutoHide}}, &error)) ShowErrorBanner(error, 5000, kHelpSettingsFile);
        else ShowStatusBanner(settings_.tabBarAutoHide ? "The panel slides away when not in use" : "The panel stays open and on top");
        InvalidateBar();
        return true;
    }
    if (action == "togglePopOut") {
        TogglePopOut();
        return true;
    }
    if (action == "detachTab") { DetachActiveTab(); return true; }
    if (action == "detachPane") { DetachActivePane(); return true; }
    if (action == "reattachWindow") {
        if (detached_.empty()) ShowStatusBanner("No detached windows are open");
        else ReattachWindow(detached_.back().get(), false);
        return true;
    }
    if (action == "reattachAsPane") {
        if (detached_.empty()) ShowStatusBanner("No detached windows are open");
        else ReattachWindow(detached_.back().get(), true);
        return true;
    }
    if (action == "reattachAllWindows") { ReattachAllWindows(); return true; }
    if (action == "swapNextPane") { SwapActivePaneNext(); return true; }
    if (action == "togglePinMonitor") {
        // Pinned, the panel stays on the monitor it is on now; unpinned, it follows as it did before.
        if (settings_.tabBarMonitor == BarMonitor::Terminal) {
            settings_.tabBarMonitor = unpinnedMonitor_;
        } else {
            unpinnedMonitor_ = settings_.tabBarMonitor;
            settings_.tabBarMonitor = BarMonitor::Terminal;
            if (!barMonitor_) barMonitor_ = ActiveMonitor();
        }
        const bool pinned = settings_.tabBarMonitor == BarMonitor::Terminal;
        std::string error;
        if (!UpdateSettingsFile({{"tabBarMonitor", BarMonitorName(settings_.tabBarMonitor)}}, &error))
            ShowErrorBanner(error, 5000, kHelpSettingsFile);
        else ShowStatusBanner(pinned ? "The panel stays on this monitor" : "The panel follows the monitor in use");
        InvalidateBar();
        return true;
    }
    if (action == "toggleFullscreen") { ToggleFullscreen(); return true; }
    if (action == "toggleFocusMode") {
        renderState_.focusMode = !renderState_.focusMode;
        accessibility_.Announce(renderState_.focusMode ? "Focus mode on. Ctrl+Shift+Enter shows the tabs again."
                                                       : "Focus mode off.");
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
    if (action == "toggleFold" || action == "foldAll" || action == "unfoldAll") {
        if (PaneSession* p = ActivePane()) {
            const bool changed = action == "toggleFold" ? p->ToggleLastFold() : p->FoldAll(action == "foldAll");
            if (!changed && p->terminal().commandMarks().empty())
                ShowStatusBanner("This shell doesn't mark its commands, so there is nothing to fold. PowerShell and "
                                 "Command Prompt do with \"shellIntegration\" on.", 5000);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return true;
    }
    if (action == "rerunCommand" || action == "copyLastCommand" || action == "copyLastOutput") {
        PaneSession* p = ActivePane();
        if (!p) return true;
        const Terminal& term = p->terminal();
        const auto& marks = term.commandMarks();
        if (marks.empty()) {
            ShowStatusBanner("This shell doesn't mark its commands. PowerShell and Command Prompt do with "
                             "\"shellIntegration\" on.", 5000);
            return true;
        }
        if (action == "copyLastOutput") {
            std::string text;
            int which = 0;
            if (PaneTextForPlugins(p, TN_TEXT_LAST_OUTPUT, text, which)) {
                SetClipboardText(Utf8ToWide(text));
                ShowStatusBanner("Copied the last command's output", 2000);
            } else {
                ShowStatusBanner("The last command had no output to copy", 2500);
            }
            return true;
        }
        // The last command typed, finished or still running (not the prompt waiting now).
        std::u32string command;
        for (auto it = marks.rbegin(); it != marks.rend() && command.empty(); ++it)
            if (it->outputLine >= 0 || it->endLine >= 0) command = term.CommandText(*it);
        if (command.empty()) {
            ShowStatusBanner("No command to " + std::string(action == "rerunCommand" ? "run again" : "copy"), 2500);
            return true;
        }
        const std::string utf8 = WideToUtf8(U32ToWide(command));
        if (action == "copyLastCommand") {
            SetClipboardText(Utf8ToWide(utf8));
            ShowStatusBanner("Copied: " + utf8, 2500);
            return true;
        }
        // Only at an empty prompt: typed into a running program, it would be its input instead.
        const CommandMark& now = marks.back();
        const bool atPrompt = now.commandLine >= 0 && now.outputLine < 0 && now.endLine < 0 &&
                              now.commandLine == term.screenTop() + term.cursorY() && now.commandColumn == term.cursorX();
        if (!atPrompt || term.altScreen()) {
            ShowStatusBanner("A command is running, or something is typed at the prompt: run it again from an "
                             "empty prompt", 4000);
            return true;
        }
        TypeIntoSession(p->id(), utf8, true);
        return true;
    }
    if (action == "prevCommand" || action == "nextCommand") {
        if (PaneSession* p = ActivePane()) {
            const auto& marks = p->terminal().commandMarks();
            if (!marks.empty()) {
                const std::vector<ViewRow> view = p->ViewRows();
                int64_t curLine = view.empty() ? p->terminal().screenTop() : view.front().line;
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
    if (action == "lastErrorHelp") {
        if (bannerHelp_.first.empty()) ShowStatusBanner("Nothing has gone wrong yet", 3000);
        else ShowHelp(bannerHelp_.first, bannerHelp_.second);
        return true;
    }
    if (action == "openErrorLog") {
        const std::wstring path = ErrorLogPath();
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
            ShowStatusBanner("Nothing has gone wrong yet: there is no error log", 4000);
        else if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd_, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
            ShowErrorBanner("Windows couldn't open " + WideToUtf8(path), 6000, HelpAt{"Opening files, folders and links"});
        return true;
    }
    if (action == "reloadSettings") {
        settings_ = LoadSettings();
        renderer_.ForgetBackgroundImages();
        baseProfiles_ = settings_.profiles;
        baseKeybindings_ = settings_.keybindings;
        if (plugins_) {
            plugins_->SettingsChanged();
            ApplyPluginContributions();
        }
        ApplyWindowBackdrop();
        ApplyAgentAccess();
        PlacePanel();  // panelWidthPercent and panelHeightPercent as they now are
        ResizeAllPanesToLayout();
        ShowStatusBanner(settings_.warnings.empty() ? "Reloaded settings.json" : settings_.warnings.front(),
                         settings_.warnings.empty() ? 3000 : 8000);
        if (!settings_.warnings.empty()) OfferHelp("termi-nous", kHelpSettingsFile.section);
        ApplyHotkeys();
        for (auto& win : detached_) win->ApplySettings();
        InvalidateBar();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (action == "importWindowsTerminal") {
        const auto paths = WindowsTerminalSettingsPaths();
        if (paths.empty()) {
            ShowErrorBannerFor("Windows Terminal's settings weren't found", 4000, "termi-nous", HelpAt{"Icon packs, colour schemes and pictures"}.section);
            return true;
        }
        std::ifstream in(paths.front(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        Json wt;
        std::string error;
        if (!Json::Parse(text, wt, &error)) {
            ShowErrorBanner("Windows Terminal's settings couldn't be read: " + error, 6000, HelpAt{"Icon packs, colour schemes and pictures"});
            return true;
        }
        const WtImport got = ImportWindowsTerminal(wt, settings_.profiles, settings_.schemes);
        const size_t profiles = got.profiles.size(), schemes = got.schemes.size();
        if (profiles + schemes == 0) {
            ShowStatusBanner("Nothing new to import from Windows Terminal: " + std::to_string(got.alreadyThere.size()) +
                                 " there already here, " + std::to_string(got.generated.size()) +
                                 " made by Windows Terminal itself (Termi-nous finds WSL, Git Bash and PowerShell "
                                 "itself)", 8000);
            return true;
        }
        // Added to the lists in settings.json as they are there (not the profiles found at start).
        Json profilesNow = ReadSettingsValue("profiles"), schemesNow = ReadSettingsValue("schemes");
        if (!profilesNow.isArray()) profilesNow = Json::MakeArray();
        if (!schemesNow.isArray()) schemesNow = Json::MakeArray();
        for (size_t i = 0; i < profiles; ++i) profilesNow.push(got.profiles.at(i));
        for (size_t i = 0; i < schemes; ++i) schemesNow.push(got.schemes.at(i));
        if (!UpdateSettingsFile({{"profiles", profilesNow}, {"schemes", schemesNow}}, &error)) {
            ShowErrorBanner("The settings could not be saved: " + error, 6000, kHelpSettingsFile);
            return true;
        }
        ExecuteAction("reloadSettings");
        ShowStatusBanner("Imported " + std::to_string(profiles) + (profiles == 1 ? " profile" : " profiles") +
                             " and " + std::to_string(schemes) + (schemes == 1 ? " colour scheme" : " colour schemes") +
                             " from Windows Terminal", 6000);
        return true;
    }
    if (action == "chooseBackgroundImage") { ChooseBackgroundImage(); return true; }
    if (action == "removeBackgroundImage") {
        std::string error;
        if (!UpdateSettingsFile({{"backgroundImage", ""}}, &error)) {
            ShowErrorBanner("The settings could not be saved: " + error, 6000, kHelpSettingsFile);
            return true;
        }
        ExecuteAction("reloadSettings");
        ShowStatusBanner("The background picture is gone (profiles with their own keep theirs)", 4000);
        return true;
    }
    if (action == "exportColorScheme") { ExportColorScheme(); return true; }
    if (action == "importColorSchemes") { ImportColorSchemes(); return true; }
    if (action == "settings") { OpenSettingsDialog(); return true; }
    if (action == "about") { OpenSettingsDialog(SettingsDialog::kAbout); return true; }
    if (action == "checkForUpdates") { CheckForUpdates(true); return true; }
    if (action == "togglePanel") { TogglePanel(); return true; }
    if (action == "exit") { PostMessageW(hwnd_, WM_CLOSE, 0, 0); return true; }
    if (action == "plugins") { OpenSettingsDialog(SettingsDialog::kPlugins); return true; }
    if (plugins_ && plugins_->RunCommand(action)) return true;  // "plugin.command"
    if (action == "newElevatedTab") { CreateElevatedTab(ElevatedShell::Cmd); return true; }
    if (action == "newElevatedPowerShellTab") { CreateElevatedTab(ElevatedShell::PowerShell); return true; }
    return false;
}

void AppWindow::OpenOverlay(OverlayMode mode) {
    renderState_.overlay = mode;
    renderState_.overlayQuery.clear();
    renderState_.overlaySelected = 0;
    if (mode == OverlayMode::RenameTab && ActiveTab()) {
        renderState_.overlayQuery = ActiveTab()->title;
    }
    if (mode == OverlayMode::CommandPalette) workspaceNames_ = WorkspaceNames(LoadWorkspaceBook());
    RebuildOverlayItems();
    const char* modeLabel = mode == OverlayMode::CommandPalette ? "Command Palette"
                          : mode == OverlayMode::NewSessionLauncher ? "Session Launcher"
                          : mode == OverlayMode::SearchBar ? "Find"
                          : mode == OverlayMode::SearchAll ? "Find in All Sessions"
                          : mode == OverlayMode::ClipboardHistory ? "Clipboard History"
                          : mode == OverlayMode::CommandHistory ? "Command History"
                          : mode == OverlayMode::ComparePanes ? "Compare Panes"
                          : mode == OverlayMode::IconPacks ? "Choose Icon Pack"
                          : mode == OverlayMode::SectionMenu ? "Section Menu"
                                                             : "Dialog";
    const std::string firstItem = renderState_.overlayItems.empty() ? std::string() : renderState_.overlayItems.front().label;
    accessibility_.Announce(BuildOverlayAnnouncement(modeLabel, firstItem, 0,
                                                     static_cast<int>(renderState_.overlayItems.size())));
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::CloseOverlay() {
    overlayFrom_ = nullptr;
    renderState_.overlay = OverlayMode::None;
    renderState_.overlayQuery.clear();
    renderState_.overlayItems.clear();
    InvalidateBar();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

const std::vector<AppWindow::PaletteAction>& AppWindow::PaletteActions() {
    static const std::vector<PaletteAction> actions = {
        {"New Session / Tab Launcher...", "newTab"},
        {"New Default Tab", "newDefaultTab"},
        {"Split Pane Right (Horizontal)", "splitRight"},
        {"Split Pane Down (Vertical)", "splitDown"},
        {"Duplicate Active Pane", "duplicatePane"},
        {"Toggle Pane Zoom (Maximize)", "zoomPane"},
        {"Toggle Synchronized Broadcast Input", "toggleBroadcast"},
        {"Focus Next Pane", "focusNextPane"},
        {"Rename Tab / Working Context...", "renameTab"},
        {"Save the Open Sessions as a Workspace...", "saveWorkspace"},
        {"Find in Scrollback...", "find"},
        {"Find in All Sessions...", "findAll"},
        {"Find Files...", "findFiles"},
        {"Compare This Pane with Another...", "comparePanes"},
        {"Copy the Selections of All Panes", "copySelections"},
        {"Compare the Selections of Two Panes", "compareSelections"},
        {"Fold or Unfold the Last Command's Output", "toggleFold"},
        {"Run the Last Command Again", "rerunCommand"},
        {"Copy the Last Command's Output", "copyLastOutput"},
        {"Copy the Last Command", "copyLastCommand"},
        {"Fold All Command Output", "foldAll"},
        {"Unfold All Command Output", "unfoldAll"},
        {"Clipboard History...", "clipboardHistory"},
        {"Check for Updates...", "checkForUpdates"},
        {"Session Command History...", "commandHistory"},
        {"Export Active Session Output to File...", "exportSession"},
        {"Export All Sessions Output to File...", "exportAllSessions"},
        {"Save This Session as Text...", "exportSessionRedacted"},
        {"Save All Sessions as Text...", "exportAllSessionsRedacted"},
        {"Toggle Session Recording (Asciicast)", "toggleRecording"},
        {"Open Session Logs Folder", "openLogsFolder"},
        {"Credentials and Secret Vault...", "secretVault"},
        {"All Hosts...", "allHosts"},
        {"Upload Settings to a Git Repository...", "uploadSettings"},
        {"Restore Settings from a Git Repository...", "restoreSettings"},
        {"Export Connection Book to File...", "exportConnectionBook"},
        {"Import Connection Book from File...", "importConnectionBook"},
        {"Sync Shared Connection Books", "syncConnectionBooks"},
        {"Toggle Auto-Hide Tab Bar", "toggleTabBar"},
        {"Toggle Pin Panel to This Monitor", "togglePinMonitor"},
        {"Detach Active Tab into New Window", "detachTab"},
        {"Detach Active Pane into New Window", "detachPane"},
        {"Merge Detached Window Back into Main Window", "reattachWindow"},
        {"Merge Detached Window into Active Tab as Split Pane", "reattachAsPane"},
        {"Merge All Detached Windows Back", "reattachAllWindows"},
        {"Swap Active Pane with Next Pane", "swapNextPane"},
        {"Pop Out or Put Back the Window in This Pane", "togglePopOut"},
        {"Toggle Distraction-Free Focus Mode", "toggleFocusMode"},
        {"Toggle Privacy / Screen-Share Mode", "togglePrivacyMode"},
        {"Toggle Fullscreen", "toggleFullscreen"},
        {"New Command Prompt as Administrator", "newElevatedTab"},
        {"New Windows PowerShell as Administrator", "newElevatedPowerShellTab"},
        {"Settings...", "settings"},
        {"About Termi-nous...", "about"},
        {"Open settings.json in Editor", "openSettings"},
        {"Reload settings.json", "reloadSettings"},
        {"AI Agent Access...", "agentAccess"},
        {"Open Error Log", "openErrorLog"},
        {"Help on the Last Error", "lastErrorHelp"},
        {"Import Profiles and Colour Schemes from Windows Terminal", "importWindowsTerminal"},
        {"Choose a Background Picture...", "chooseBackgroundImage"},
        {"Remove the Background Picture", "removeBackgroundImage"},
        {"Export This Pane's Colour Scheme...", "exportColorScheme"},
        {"Import Colour Schemes from a File...", "importColorSchemes"},
        {"Choose Icon Pack...", "chooseIconPack"},
        {"Import Icon Pack from a File...", "importIconPack"},
        {"Close Active Pane", "closePane"},
        {"Show or Hide the Terminal", "togglePanel"},
        {"Exit Termi-nous", "exit"},
    };
    return actions;
}

void AppWindow::RebuildOverlayItems() {
    renderState_.overlayItems.clear();
    const std::string& q = renderState_.overlayQuery;

    if (renderState_.overlay == OverlayMode::CommandPalette) {
        for (const auto& a : PaletteActions()) {
            if (!ContainsCaseInsensitive(a.label, q)) continue;
            OverlayItem item;
            item.label = a.label;
            item.actionId = std::string("act:") + a.action;
            auto it = settings_.keybindings.find(a.action);
            if (it != settings_.keybindings.end()) item.badge = KeyChordToString(it->second);
            renderState_.overlayItems.push_back(std::move(item));
        }
        // Plugins' commands.
        if (plugins_) {
            for (const auto& c : plugins_->Commands()) {
                if (!ContainsCaseInsensitive(c.label, q)) continue;
                OverlayItem item;
                item.label = c.label;
                item.actionId = "act:" + c.action();
                auto it = settings_.keybindings.find(c.action());
                if (it != settings_.keybindings.end()) item.badge = KeyChordToString(it->second);
                renderState_.overlayItems.push_back(std::move(item));
            }
            if (ContainsCaseInsensitive("Plugins...", q)) {
                OverlayItem item;
                item.label = "Plugins...";
                item.actionId = "act:plugins";
                renderState_.overlayItems.push_back(std::move(item));
            }
        }
        // Named workspaces: opening one, then deleting one.
        for (int pass = 0; pass < 2; ++pass) {
            for (size_t i = 0; i < workspaceNames_.size(); ++i) {
                const std::string label = (pass == 0 ? "Open Workspace: " : "Delete Workspace: ") + workspaceNames_[i];
                if (!ContainsCaseInsensitive(label, q)) continue;
                OverlayItem item;
                item.label = label;
                item.badge = pass == 0 ? "Workspace" : "";
                item.actionId = pass == 0 ? "openWorkspace" : "deleteWorkspace";
                item.indexPayload = static_cast<int>(i);
                renderState_.overlayItems.push_back(std::move(item));
            }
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
        NumberTabs(tabs_);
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
            std::vector<PaneSession*> panes;
            CollectPanes(t.root.get(), panes);
            for (PaneSession* p : panes) item.production = item.production || p->profile().production;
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
            item.production = p.production;
            item.actionId = "newProfileTab";
            item.indexPayload = static_cast<int>(pi);
            renderState_.overlayItems.push_back(std::move(item));
        }
    } else if (renderState_.overlay == OverlayMode::SectionMenu) {
        RefreshSections();
        if (renderState_.menuSection >= renderState_.sections.size()) return;
        const SessionSection& section = renderState_.sections[renderState_.menuSection];
        if (choosingPort_) {
            // A plugin profile's variants, such as the ports it can open.
            for (const auto& v : plugins_ ? plugins_->Variants(portProfile_.plugin, portProfile_.pluginProfile)
                                          : std::vector<PluginManager::MenuItem>{}) {
                OverlayItem item;
                item.label = v.label;
                item.badge = v.badge;
                item.detail = v.id;
                item.actionId = "openPort";
                renderState_.overlayItems.push_back(std::move(item));
            }
            if (renderState_.overlayItems.empty()) {
                OverlayItem item;
                item.label = "Nothing to choose from";
                item.actionId = "hint";
                renderState_.overlayItems.push_back(std::move(item));
            }
            return;
        }
        for (size_t ti = 0; ti < tabs_.size(); ++ti) {
            const Tab& t = *tabs_[ti];
            if (t.section != section.name) continue;
            OverlayItem item;
            item.label = t.EffectiveTitle();
            std::vector<PaneSession*> panes;
            CollectPanes(t.root.get(), panes);
            for (PaneSession* p : panes) {
                item.elevated = item.elevated || p->isElevated();
                item.production = item.production || p->profile().production;
                // The profile as it is now, as its icon may have been saved since the session began.
                if (item.iconFile.empty() && !p->profile().guid.empty())
                    if (const Profile* now = settings_.FindProfile(p->profile().guid)) item.iconFile = now->iconFile;
            }
            if (ti == activeTab_) {
                item.badge = "Current";
                item.current = true;
            }
            else if (t.activePane && t.activePane->hasExited()) item.badge = "Exited";
            else if (t.HasBell()) item.badge = "Bell";
            else if (t.HasUnreadActivity()) item.badge = "New output";
            item.actionId = "switchTab";
            item.indexPayload = static_cast<int>(ti);
            renderState_.overlayItems.push_back(std::move(item));
        }
        for (size_t pi : section.profiles) {
            OverlayItem item;
            item.label = "+ New " + settings_.profiles[pi].name +
                         (settings_.profiles[pi].chooseVariant ? "..." : "");
            item.production = settings_.profiles[pi].production;
            item.iconFile = settings_.profiles[pi].iconFile;
            item.actionId = "newProfileTab";
            item.indexPayload = static_cast<int>(pi);
            renderState_.overlayItems.push_back(std::move(item));
        }
        // Plugins' own rows, such as their tunnels or "Add a host...".
        if (plugins_) {
            for (const auto& m : plugins_->SectionMenu(section.name)) {
                OverlayItem item;
                item.label = m.label;
                item.badge = m.badge;
                item.detail = m.pluginId + "\n" + m.id;
                item.actionId = "pluginItem";
                renderState_.overlayItems.push_back(std::move(item));
            }
        }
        for (const auto& choice : kElevatedChoices) {
            if (section.name != choice.section || !IsElevatedShellAvailable(choice.shell)) continue;
            // A shell found as a profile offers itself, below, under its own name.
            bool offered = false;
            for (size_t pi : section.profiles) offered = offered || settings_.profiles[pi].elevatable == choice.shell;
            if (offered) continue;
            OverlayItem item;
            item.label = std::string("+ New ") + choice.profile + " (Administrator)";
            item.actionId = "newElevatedTab";
            item.indexPayload = static_cast<int>(choice.shell);
            renderState_.overlayItems.push_back(std::move(item));
        }
        for (size_t pi : section.profiles) {
            const Profile& p = settings_.profiles[pi];
            if (p.elevatable == ElevatedShell::None || !IsElevatedShellAvailable(p.elevatable, p.elevatedTarget)) continue;
            OverlayItem item;
            item.label = "+ New " + p.name + " (Administrator)";
            item.actionId = "newElevatedTab";
            item.indexPayload = static_cast<int>(p.elevatable);
            item.detail = p.elevatedTarget;
            renderState_.overlayItems.push_back(std::move(item));
        }
        const bool empty = renderState_.overlayItems.empty();
        if (empty) {
            OverlayItem item;
            item.label = section.emptyHint;
            item.actionId = "hint";
            renderState_.overlayItems.push_back(std::move(item));
        }
        // Windows' own settings for what the section runs on. Plugins add theirs, as SSH does, among their rows.
        if (section.name == "WSL") {
            if (empty) {
                OverlayItem install;
                install.label = "Install WSL...";
                install.badge = "Administrator";
                install.actionId = "installWsl";
                renderState_.overlayItems.push_back(std::move(install));
            }
            OverlayItem item;
            const std::wstring app = WslSettingsApp();
            item.label = !app.empty() ? "WSL Settings..." : empty ? "Turn on WSL in Windows Features..." : "";
            item.badge = "Windows";
            item.actionId = "windowsSettings";
            item.detail = !app.empty() ? WideToUtf8(app) : "optionalfeatures.exe";
            if (!item.label.empty()) renderState_.overlayItems.push_back(std::move(item));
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
    } else if (renderState_.overlay == OverlayMode::SearchAll) {
        // Every pane of every session, the active session's first; each matching line, the latest first.
        std::vector<PaneSession*> panes;
        if (Tab* active = ActiveTab()) CollectPanes(active->root.get(), panes);
        for (const auto& tab : tabs_)
            if (tab.get() != ActiveTab()) CollectPanes(tab->root.get(), panes);
        std::vector<const Terminal*> terms;
        for (PaneSession* p : panes) terms.push_back(&p->terminal());
        const std::u32string query = DecodeUtf8(q);
        for (const PaneHit& hit : SearchTerminals(terms, query.size() >= 2 ? query : std::u32string())) {
            const PaneSession* p = panes[hit.terminal];
            OverlayItem item;
            item.label = hit.preview;
            item.badge = p->DisplayTitle() + (hit.count > 1 ? " (" + std::to_string(hit.count) + ")" : "");
            item.actionId = "findhit:" + std::to_string(p->id()) + ":" + std::to_string(hit.match.line) + ":" +
                            std::to_string(hit.match.col);
            renderState_.overlayItems.push_back(std::move(item));
        }
    } else if (renderState_.overlay == OverlayMode::ComparePanes) {
        // Every other pane: the active session's first, then the others' in their order.
        NumberTabs(tabs_);
        std::vector<std::pair<size_t, PaneSession*>> panes;
        for (int pass = 0; pass < 2; ++pass)
            for (size_t ti = 0; ti < tabs_.size(); ++ti) {
                if ((ti == activeTab_) != (pass == 0)) continue;
                std::vector<PaneSession*> in;
                CollectPanes(tabs_[ti]->root.get(), in);
                for (PaneSession* p : in)
                    if (p != ActivePane()) panes.push_back({ti, p});
            }
        for (const auto& [ti, p] : panes) {
            const std::string tabTitle = tabs_[ti]->EffectiveTitle(), paneTitle = p->DisplayTitle();
            const std::string label = (tabTitle == paneTitle ? paneTitle : tabTitle + " - " + paneTitle) + " (#" +
                                      std::to_string(p->id()) + ")";
            if (!ContainsCaseInsensitive(label, q)) continue;
            OverlayItem item;
            item.label = label;
            item.badge = ti == activeTab_ ? "This tab" : tabs_[ti]->section;
            item.actionId = "comparePane:" + std::to_string(p->id());
            renderState_.overlayItems.push_back(std::move(item));
        }
        if (panes.empty()) {
            OverlayItem item;
            item.label = "There is no other pane to compare with: open or split one first";
            item.actionId = "hint";
            renderState_.overlayItems.push_back(std::move(item));
        }
    } else if (renderState_.overlay == OverlayMode::IconPacks) {
        const std::string active = settings_.ActiveIcons().name;
        for (const IconPack& pack : settings_.iconPacks) {
            std::string label = pack.name;
            if (!pack.description.empty()) label += "  -  " + pack.description;
            if (!ContainsCaseInsensitive(label, q)) continue;
            OverlayItem item;
            item.label = (pack.name == active ? "* " : "") + label;
            item.badge = IconPackPreview(pack);
            item.actionId = "setIconPack:" + pack.name;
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
            // Kept only for profiles that ask (shells such as PowerShell and Command Prompt keep their own, on the Up
            // arrow): an empty list says why rather than showing nothing.
            if (!p->profile().commandHistory && hist.empty()) {
                OverlayItem item;
                item.label = "Not kept for this profile: its shell has its own (the Up arrow)";
                item.detail = "Turn on \"commandHistory\" in the profile to keep one";
                item.actionId = "hint";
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
    if (mode == OverlayMode::SaveWorkspace) {
        const std::string typed = renderState_.overlayQuery;
        CloseOverlay();
        SaveNamedWorkspace(typed);
        return;
    }
    if (renderState_.overlaySelected < 0 ||
        renderState_.overlaySelected >= static_cast<int>(renderState_.overlayItems.size())) {
        CloseOverlay();
        return;
    }
    OverlayItem chosen = renderState_.overlayItems[static_cast<size_t>(renderState_.overlaySelected)];
    if (chosen.actionId == "hint") {
        CancelSectionMenu();
        return;
    }
    const std::string queryTyped = renderState_.overlayQuery;  // CloseOverlay clears it
    CloseOverlay();
    const bool opensDialog =
        chosen.actionId == "pluginItem" || chosen.actionId == "act:plugins" || chosen.actionId == "windowsSettings" ||
        chosen.actionId == "installWsl";
    const bool asksPort = chosen.actionId == "newProfileTab" && chosen.indexPayload >= 0 &&
                          chosen.indexPayload < static_cast<int>(settings_.profiles.size()) &&
                          settings_.profiles[static_cast<size_t>(chosen.indexPayload)].chooseVariant;
    if (mode == OverlayMode::SectionMenu && !opensDialog && !asksPort) SummonPanel();

    if (chosen.actionId.rfind("act:", 0) == 0) {
        ExecuteAction(chosen.actionId.substr(4));
    } else if (chosen.actionId == "task") {
        if (chosen.indexPayload >= 0 && chosen.indexPayload < static_cast<int>(settings_.commands.size())) {
            const QuickCommand task = settings_.commands[static_cast<size_t>(chosen.indexPayload)];
            if (!task.fromBook || AgreeToBookCommand(task)) SendToActiveOrBroadcast(task.command + "\r");
        }
    } else if (chosen.actionId == "openWorkspace" || chosen.actionId == "deleteWorkspace") {
        if (chosen.indexPayload >= 0 && chosen.indexPayload < static_cast<int>(workspaceNames_.size())) {
            const std::string name = workspaceNames_[static_cast<size_t>(chosen.indexPayload)];
            if (chosen.actionId == "openWorkspace") OpenNamedWorkspace(name);
            else DeleteNamedWorkspace(name);
        }
    } else if (chosen.actionId == "copySessionId") {
        if (PaneSession* p = ActivePane()) SetClipboardText(std::to_wstring(p->id()));
    } else if (chosen.actionId == "switchTab") {
        if (chosen.indexPayload >= 0 && chosen.indexPayload < static_cast<int>(tabs_.size())) {
            SwitchToTab(static_cast<size_t>(chosen.indexPayload));
        }
    } else if (chosen.actionId == "openPort") {
        Profile profile = portProfile_;
        profile.variant = chosen.detail;
        if (!plugins_ || plugins_->VariantChosen(profile.plugin, profile.pluginProfile, profile.variant)) {
            if (profile.variantIsFolder && !profile.variant.empty()) profile.startingDirectory = profile.variant;
            CreateNewTab(profile);
        }
    } else if (chosen.actionId == "pluginItem") {
        const size_t split = chosen.detail.find('\n');
        if (plugins_ && split != std::string::npos)
            plugins_->MenuItemChosen(chosen.detail.substr(0, split), chosen.detail.substr(split + 1));
    } else if (chosen.actionId == "windowsSettings") {
        const auto opened = reinterpret_cast<INT_PTR>(
            ShellExecuteW(hwnd_, L"open", Utf8ToWide(chosen.detail).c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (opened <= 32) ShowErrorBanner("Windows couldn't open " + chosen.detail, 5000, HelpAt{"Opening files, folders and links"});
    } else if (chosen.actionId == "installWsl") {
        // In a window that stays open, for what it says about restarting. Full paths, as it runs as administrator.
        wchar_t system[MAX_PATH] = L"";
        GetSystemDirectoryW(system, MAX_PATH);
        const auto opened = reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd_, L"runas", (std::wstring(system) + L"\\cmd.exe").c_str(),
                                                                    L"/k %SystemRoot%\\System32\\wsl.exe --install",
                                                                    nullptr, SW_SHOWNORMAL));
        if (opened > 32) ShowStatusBanner("When WSL is installed, reload settings.json or restart Termi-nous to see it here", 8000);
        else if (GetLastError() == ERROR_CANCELLED) ShowStatusBanner("Administrator approval was declined", 4000);
        else ShowErrorBanner("Windows couldn't start installing WSL", 5000, HelpAt{"Sessions that don't start"});
    } else if (chosen.actionId == "newElevatedTab") {
        CreateElevatedTab(static_cast<ElevatedShell>(chosen.indexPayload), chosen.detail);
    } else if (chosen.actionId == "newProfileTab") {
        if (chosen.indexPayload >= 0 && chosen.indexPayload < static_cast<int>(settings_.profiles.size())) {
            CreateNewTab(settings_.profiles[static_cast<size_t>(chosen.indexPayload)]);
        }
    } else if (chosen.actionId == "pasteHistory") {
        if (chosen.indexPayload >= 0 && chosen.indexPayload < static_cast<int>(clipboardHistory_.size())) {
            PasteText(Utf8ToWide(clipboardHistory_[static_cast<size_t>(chosen.indexPayload)]));
        }
    } else if (chosen.actionId.rfind("setIconPack:", 0) == 0) {
        const std::string packName = chosen.actionId.substr(12);
        std::string error;
        if (!UpdateSettingsFile({{"iconPack", Json(packName)}}, &error)) {
            ShowErrorBanner("Couldn't save iconPack: " + error, 6000, kHelpSettingsFile);
        } else {
            ExecuteAction("reloadSettings");
            InvalidateBar();
            ShowStatusBanner("Icon pack: " + packName, 4000);
        }
    } else if (chosen.actionId.rfind("comparePane:", 0) == 0) {
        unsigned long long id = 0;
        PaneSession* other = sscanf_s(chosen.actionId.c_str(), "comparePane:%llu", &id) == 1 ? FindPaneById(id) : nullptr;
        if (other && ActivePane() && other != ActivePane()) ComparePanes(ActivePane(), other);
    } else if (chosen.actionId.rfind("findhit:", 0) == 0) {
        // To the session and pane, with the search there and the match chosen the current one; Enter and
        // Shift+Enter then go on through that pane's matches.
        unsigned long long id = 0;
        long long line = 0;
        int col = 0;
        const std::string& query = queryTyped;
        Tab* tab = nullptr;
        PaneSession* p = sscanf_s(chosen.actionId.c_str(), "findhit:%llu:%lld:%d", &id, &line, &col) == 3
                             ? FindPaneById(id, &tab) : nullptr;
        if (!p || !tab) {
            CloseOverlay();
            return;
        }
        for (size_t i = 0; i < tabs_.size(); ++i)
            if (tabs_[i].get() == tab) SwitchToTab(i);
        if (tab->zoomedPane && tab->zoomedPane != p) tab->zoomedPane = nullptr;
        tab->activePane = p;
        p->SetSearch(DecodeUtf8(query), false);
        p->GoToMatch(line, col);
        renderState_.overlay = OverlayMode::SearchBar;
        renderState_.overlayItems.clear();
        renderState_.overlayQuery = query;
        ResizeAllPanesToLayout();
        InvalidateBar();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    } else if (chosen.actionId == "runHistory") {
        if (PaneSession* p = ActivePane()) {
            const auto& h = p->commandHistory();
            if (chosen.indexPayload >= 0 && chosen.indexPayload < static_cast<int>(h.size())) {
                p->SendCommandLine(h[static_cast<size_t>(chosen.indexPayload)]);
            }
        }
    }
}

// Handles a key press in the terminal window or the tab bar. Returns false to leave it to the system.
bool AppWindow::OnKeyMessage(HWND hwnd, WPARAM wParam, LPARAM lParam) {
    // TranslateMessage has already queued this key's character. It is taken out before the key is acted on, so that
    // for example Enter in a menu isn't also typed into the shell, even when what Enter chose opens a dialog (whose
    // own message loop would otherwise deliver it to the terminal while the dialog is up).
    MSG ch{}, sys{};
    const bool hasChar = PeekMessageW(&ch, hwnd, WM_CHAR, WM_CHAR, PM_REMOVE) != FALSE;
    const bool hasSysChar = PeekMessageW(&sys, hwnd, WM_SYSCHAR, WM_SYSCHAR, PM_REMOVE) != FALSE;
    if (HandleKeyDown(static_cast<UINT>(wParam), lParam)) return true;
    // Not a key of Termi-nous's own: its character goes on, at once, as it would have.
    if (hasChar) DispatchMessageW(&ch);
    if (hasSysChar) DispatchMessageW(&sys);
    return false;
}

// Output a session has sent, fed to its terminal for up to a few milliseconds at a time: a program printing as fast
// as it can (`yes`) kept the window from painting or taking keys for seconds, as Windows hands posted messages over
// before either. What is left is taken on the tab bar's timer, after them.
void AppWindow::TakeOutput(PaneSession* p) {
    constexpr size_t kSlice = 64 * 1024;
    constexpr auto kBudget = std::chrono::milliseconds(12);
    const auto start = std::chrono::steady_clock::now();
    PaneSession* active = ActivePane();
    DetachedWindow* ownerDetached = nullptr;
    for (auto& win : detached_) {
        if (win->OwnsPane(p->id())) {
            ownerDetached = win.get();
            break;
        }
    }
    std::string alertLine;
    const HWND fg = GetForegroundWindow();
    bool isFocused = ownerDetached ? (p == ownerDetached->activePane() && fg == ownerDetached->hwnd())
                                   : (p == active && fg == hwnd_);
    bool any = false;
    while (p->DrainOutput(isFocused, &alertLine, kSlice)) {
        any = true;
        if (std::chrono::steady_clock::now() - start >= kBudget) break;
    }
    if (!any) return;
    std::string noteTitle, noteBody;
    if (p->TakeNotification(noteTitle, noteBody)) {
        // Such as an AI agent waiting for approval: told where the user is looking.
        const std::string title = noteTitle.empty() ? p->DisplayTitle() : noteTitle;
        if (!isFocused && fg != hwnd_ && (!ownerDetached || fg != ownerDetached->hwnd())) {
            if (settings_.notifications) ShowToastNotification(title, noteBody.empty() ? title : noteBody);
        } else if (!isFocused && !ownerDetached) {
            ShowStatusBanner(title + (noteBody.empty() ? "" : ": " + noteBody), 6000);
        }
    }
    if (p == active || (ownerDetached && p == ownerDetached->activePane())) p->ClearAlerts();
    if (!alertLine.empty()) {
        if (!ownerDetached) ShowStatusBanner("Trigger: " + alertLine);
        if (settings_.notifications && !isFocused) {
            ShowToastNotification("Termi-nous Alert (" + p->DisplayTitle() + ")", alertLine);
        }
    }
    if (ownerDetached) {
        ownerDetached->UpdateTitle();
        ownerDetached->Repaint();
    } else {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

// The configured shortcut that a key is, if any.
bool AppWindow::RunShortcut(UINT vk, uint8_t mods) {
    const KeyChord pressed{mods, vk};
    for (const auto& [action, chord] : settings_.keybindings)
        if (chord == pressed && ExecuteAction(action)) return true;
    return false;
}

// Termi-nous's shortcuts while the keyboard is in a plugin's own window, such as the Network Map, in its pane or popped
// out. Only keys with Ctrl or Alt, and not those for the text size: the rest are the window's. A remote screen (VNC,
// Remote Desktop, a web page) isn't one of the plugins' dialogs, and keeps every key.
bool AppWindow::PluginPaneShortcut(const MSG& msg) {
    if ((msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) || !plugins_) return false;
    const uint8_t mods = CurrentModifiers();
    if (!(mods & (kModCtrl | kModAlt))) return false;
    const auto in = std::find_if(embedded_.begin(), embedded_.end(), [&](const auto& e) {
        return (e.second.shown || e.second.poppedOut) && plugins_->dialogs().contains(e.first) &&
               (msg.hwnd == e.first || IsChild(e.first, msg.hwnd));
    });
    if (in == embedded_.end()) return false;
    const HWND window = in->first;
    const bool poppedOut = in->second.poppedOut;
    const UINT vk = static_cast<UINT>(msg.wParam);
    if (settings_.tabSwitchFKeys && vk >= VK_F1 && vk <= VK_F12 && mods == settings_.tabSwitchMods)
        return PressSectionKey(static_cast<size_t>(vk - VK_F1));
    const KeyChord pressed{mods, vk};
    bool bound = false;
    for (const auto& [action, chord] : settings_.keybindings) {
        if (!(chord == pressed)) continue;
        if (action == "fontBigger" || action == "fontSmaller" || action == "fontReset") return false;
        bound = true;
    }
    if (!bound) return false;
    if (poppedOut) {  // the shortcut is for this window's session, whichever tab is in view
        for (size_t i = 0; i < tabs_.size(); ++i) {
            std::vector<PaneSession*> panes;
            CollectPanes(tabs_[i]->root.get(), panes);
            const auto pane = std::find_if(panes.begin(), panes.end(), [&](PaneSession* p) { return p->embeddedWindow() == window; });
            if (pane == panes.end()) continue;
            tabs_[i]->activePane = *pane;
            if (i != activeTab_) SwitchToTab(i);
            break;
        }
    }
    const HWND front = GetForegroundWindow();
    if (!RunShortcut(vk, mods)) return false;
    // What it did is seen in the panel, unless it opened a window of its own or put the panel away.
    if (poppedOut && !dismissed_ && GetForegroundWindow() == front) {
        SummonPanel();
        // Over the popped-out window, which is kept on top as the panel is.
        const bool onTop = (GetWindowLongPtrW(hwnd_, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        SetWindowPos(hwnd_, onTop ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (renderState_.overlay != OverlayMode::None) overlayFrom_ = window;
    }
    LayoutEmbedded();  // what it opened, such as the palette, has the keyboard before the next key comes
    return true;
}

bool AppWindow::HandleKeyDown(UINT vk, LPARAM lParam) {
    (void)lParam;
    uint8_t mods = CurrentModifiers();
    // Esc closes the status message, and still does whatever else it does (a program in the terminal may want it).
    if (vk == VK_ESCAPE && !renderState_.statusBanner.empty()) DismissStatusBanner();

    // F1..F12 open a section's submenu, also while another section's submenu is open.
    if (settings_.tabSwitchFKeys && vk >= VK_F1 && vk <= VK_F12 && mods == settings_.tabSwitchMods &&
        (renderState_.overlay == OverlayMode::None || renderState_.overlay == OverlayMode::SectionMenu)) {
        if (PressSectionKey(static_cast<size_t>(vk - VK_F1))) return true;
    }

    if (renderState_.overlay == OverlayMode::SectionMenu) {
        if (vk == VK_ESCAPE) {
            CancelSectionMenu();
            return true;
        }
        size_t count = renderState_.sections.size();
        if ((vk == VK_LEFT || vk == VK_RIGHT) && count > 0) {
            OpenSectionMenu((renderState_.menuSection + (vk == VK_RIGHT ? 1 : count - 1)) % count);
            return true;
        }
        if (vk == VK_DELETE) {
            CloseMenuItem(renderState_.overlaySelected);
            return true;
        }
        if (vk == VK_PRIOR || vk == VK_NEXT || vk == VK_HOME || vk == VK_END) {
            const int last = std::max(0, static_cast<int>(renderState_.overlayItems.size()) - 1);
            const int page = std::max(1, static_cast<int>(renderState_.menuHits.size()));
            int& row = renderState_.overlaySelected;
            row = vk == VK_HOME ? 0 : vk == VK_END ? last : std::clamp(row + (vk == VK_NEXT ? page : -page), 0, last);
            InvalidateBar();
            return true;
        }
    }

    // When an overlay is open, route navigation keys to the overlay first.
    if (renderState_.overlay != OverlayMode::None) {
        if (vk == VK_ESCAPE) {
            if (renderState_.overlay == OverlayMode::SearchBar && ActivePane()) ActivePane()->ClearSearch();
            const auto from = embedded_.find(overlayFrom_);
            CloseOverlay();
            if (from != embedded_.end() && from->second.poppedOut && IsWindow(from->first)) {
                const bool onTop = (GetWindowLongPtrW(from->first, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
                SetWindowPos(from->first, onTop ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                SetForegroundWindow(from->first);
            }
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
            static const char* kCats[] = {"", "local", "wsl", "ssh", "serial", "telnet"};
            const int count = static_cast<int>(std::size(kCats));
            int idx = 0;
            for (int i = 0; i < count; ++i)
                if (renderState_.launcherFilterCategory == kCats[i]) idx = (i + 1) % count;
            renderState_.launcherFilterCategory = kCats[idx];
            RebuildOverlayItems();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return true;
        }
        if (vk == VK_BACK) {
            if (!renderState_.overlayQuery.empty()) {
                std::string& query = renderState_.overlayQuery;
                while (query.size() > 1 && (static_cast<unsigned char>(query.back()) & 0xC0) == 0x80) query.pop_back();
                query.pop_back();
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

    if (RunShortcut(vk, mods)) return true;

    // Translate special terminal keys (arrows, Home/End, PageUp/Down, Insert/Delete, F-keys, Ctrl+key).
    PaneSession* pane = ActivePane();
    if (!pane) return false;

    const std::string seq = KeyBytesFor(*pane, vk, mods);
    if (!seq.empty()) {
        SendToActiveOrBroadcast(seq);
        return true;
    }
    return false;
}

std::string AppWindow::KeyBytesFor(PaneSession& pane, UINT vk, uint8_t mods) const {
    // A program that asked for the Kitty keyboard protocol gets keys that would otherwise be ambiguous its way, such
    // as Shift+Enter apart from Enter.
    if (const int flags = pane.terminal().keyboardFlags()) {
        uint8_t kmods = 0;
        if (mods & kModShift) kmods |= kKittyShift;
        if (mods & kModAlt) kmods |= kKittyAlt;
        if (mods & kModCtrl) kmods |= kKittyCtrl;
        std::string seq;
        switch (vk) {
            case VK_RETURN: seq = KittyEncode(KittyKey::Enter, 0, kmods, flags); break;
            case VK_TAB: seq = KittyEncode(KittyKey::Tab, 0, kmods, flags); break;
            case VK_BACK: seq = KittyEncode(KittyKey::Backspace, 0, kmods, flags); break;
            case VK_ESCAPE: seq = KittyEncode(KittyKey::Escape, 0, kmods, flags); break;
            default: {
                // Ctrl and Alt together are AltGr on many keyboards, which types text: that is left as it is.
                if ((mods & kModCtrl) && (mods & kModAlt)) break;
                char32_t cp = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR) & 0x7FFF;
                if (cp >= U'A' && cp <= U'Z') cp = cp - U'A' + U'a';
                if (cp >= 0x20 && cp != 0x7F) seq = KittyEncode(KittyKey::Text, cp, kmods, flags);
                break;
            }
        }
        if (!seq.empty()) return seq;
    }
    return TranslateKeyToVt(vk, mods, pane.terminal().appCursorKeys());
}

bool AppWindow::HandleChar(wchar_t ch) {
    // The two halves of a character such as an emoji come one after the other: sent together, once both are here.
    if (ch >= 0xD800 && ch <= 0xDBFF) {
        highSurrogate_ = ch;
        return true;
    }
    std::wstring w(1, ch);
    if (ch >= 0xDC00 && ch <= 0xDFFF) {
        if (!highSurrogate_) return true;
        w.insert(w.begin(), highSurrogate_);
    }
    highSurrogate_ = 0;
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
                if (SetClipboardData(CF_UNICODETEXT, hMem)) hMem = nullptr;  // the clipboard's now
            }
            if (hMem) GlobalFree(hMem);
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
    // U+0080 to U+009F are escape sequences too, in one character each.
    bool hasEsc = std::any_of(text.begin(), text.end(), [](wchar_t c) { return c == L'\x1b' || (c >= 0x80 && c <= 0x9F); });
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
    PasteText(text);
}

void AppWindow::PasteText(std::wstring text) {
    text = TrimPastedLine(text);  // one line copied with a line break after it: without it
    if (text.empty() || !CheckPasteSafety(text)) return;

    std::string utf8 = WideToUtf8(text);
    PaneSession* p = ActivePane();
    if (p && p->terminal().bracketedPaste()) {
        utf8 = PasteBytes(utf8, true);
    }
    SendToActiveOrBroadcast(utf8);
}

void AppWindow::ScreenToBoundary(PaneSession* pane, const RectF& paneBounds, float x, float y, int64_t& absLineOut,
                                 int& colOut) const {
    RectF content = renderer_.PaneContentRect(paneBounds, static_cast<float>(settings_.padding));
    ScreenToCell(pane, paneBounds, std::max(x + renderer_.cellWidth() * 0.5f, content.left), std::max(y, content.top),
                 absLineOut, colOut);
}

bool AppWindow::ScreenToCell(PaneSession* pane, const RectF& paneBounds, float x, float y, int64_t& absLineOut,
                             int& colOut) const {
    RectF content = renderer_.PaneContentRect(paneBounds, static_cast<float>(settings_.padding));
    if (x < content.left || y < content.top) return false;
    int col = std::clamp(static_cast<int>((x - content.left) / renderer_.cellWidth()), 0, pane->terminal().cols());
    int row = std::clamp(static_cast<int>((y - content.top) / renderer_.cellHeight()), 0, pane->terminal().rows() - 1);
    const std::vector<ViewRow> view = pane->ViewRows();
    if (view.empty()) absLineOut = pane->terminal().screenTop() + row;
    else if (row < static_cast<int>(view.size())) absLineOut = view[static_cast<size_t>(row)].line;
    else absLineOut = view.back().line + view.back().hidden + (row - static_cast<int>(view.size()));
    colOut = col;
    return true;
}

bool AppWindow::LinkHoverAt(float x, float y) {
    if (renderState_.overlay != OverlayMode::None) return false;
    Tab* tab = ActiveTab();
    if (!tab) return false;
    for (const auto& pl : renderState_.paneLayouts) {
        if (!pl.bounds.contains(x, y)) continue;
        int64_t absLine = 0;
        int col = 0;
        if (!ScreenToCell(pl.pane, pl.bounds, x, y, absLine, col)) return false;
        return !LinkTargetAt(pl.pane->terminal(), absLine, col).empty();
    }
    return false;
}

int64_t AppWindow::FoldAt(PaneSession* pane, const RectF& paneBounds, float y) const {
    RectF content = renderer_.PaneContentRect(paneBounds, static_cast<float>(settings_.padding));
    if (y < content.top) return -1;
    const int row = static_cast<int>((y - content.top) / renderer_.cellHeight());
    const std::vector<ViewRow> view = pane->ViewRows();
    if (row < 0 || row >= static_cast<int>(view.size()) || view[static_cast<size_t>(row)].hidden == 0) return -1;
    return view[static_cast<size_t>(row)].prompt;
}

void AppWindow::OnMouseDown(float x, float y, bool rightButton) {
    if (renderState_.overlay != OverlayMode::None) {
        // The palette and the other lists drawn over the terminal: a click on an item chooses it, as Enter does; one
        // elsewhere in the box leaves it open; one outside closes it. (Section menus are the tab bar's.)
        const int hit = renderState_.overlay == OverlayMode::SectionMenu ? Renderer::kOverlayOutside
                                                                         : renderer_.OverlayHit(renderState_, x, y);
        if (hit >= 0) {
            if (!rightButton) {
                renderState_.overlaySelected = hit;
                InvalidateRect(hwnd_, nullptr, FALSE);
                ActivateOverlaySelection();
            }
            return;
        }
        if (hit == Renderer::kOverlayInside) return;
        CloseOverlay();
        return;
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

        // Dragging a pane's header swaps panes or tears the pane off into a standalone window.
        if (y < pl.bounds.top + Renderer::kPaneHeaderHeight) {
            draggingPane_ = pl.pane;
            draggingPaneStartX_ = x;
            draggingPaneStartY_ = y;
            draggingPaneMoved_ = false;
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }

        // A folded command's output: a click unfolds it.
        if (const int64_t fold = FoldAt(pl.pane, pl.bounds, y); fold >= 0) {
            pl.pane->ToggleFold(fold);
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
            ScreenToBoundary(pl.pane, pl.bounds, x, y, absLine, col);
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
    // A link under the mouse shows a hand (WM_SETCURSOR) and "Ctrl+Click to follow" (the renderer).
    if (renderState_.overlay == OverlayMode::None) {
        const bool link = !draggingPane_ && !draggingDivider_ && !selecting_ && LinkHoverAt(x, y);
        if (link != renderState_.linkHover) {
            renderState_.linkHover = link;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
    if (renderState_.overlay != OverlayMode::None && renderState_.overlay != OverlayMode::SectionMenu) {
        // The palette and the other lists over the terminal: the item under the mouse is highlighted (WM_SETCURSOR
        // shows the hand over it).
        const int hit = renderer_.OverlayHit(renderState_, x, y);
        const int hover = hit >= 0 ? hit : -1;
        if (hover != renderState_.overlayHover) {
            renderState_.overlayHover = hover;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (draggingPane_) {
        if (!draggingPaneMoved_ && std::hypot(x - draggingPaneStartX_, y - draggingPaneStartY_) >= 8.0f) {
            draggingPaneMoved_ = true;
        }
        if (draggingPaneMoved_) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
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
        ScreenToBoundary(selectingPane_, selectingBounds_, x, y, absLine, col);
        selectingPane_->UpdateSelection(absLine, col);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void AppWindow::OnMouseUp(float x, float y) {
    if (draggingPane_) {
        PaneSession* dragged = draggingPane_;
        const bool moved = draggingPaneMoved_;
        draggingPane_ = nullptr;
        draggingPaneMoved_ = false;
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (moved) {
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            const float w = static_cast<float>(rc.right - rc.left) / renderer_.dpiScale();
            const float h = static_cast<float>(rc.bottom - rc.top) / renderer_.dpiScale();
            if (x < -16.0f || x > w + 16.0f || y < -16.0f || y > h + 16.0f) {
                if (Tab* tab = ActiveTab()) {
                    tab->activePane = dragged;
                    DetachActivePane();
                }
            } else if (Tab* tab = ActiveTab()) {
                for (const auto& pl : renderState_.paneLayouts) {
                    if (pl.bounds.contains(x, y) && pl.pane != dragged) {
                        if (SwapPanes(tab->root.get(), dragged, pl.pane)) {
                            tab->activePane = dragged;
                            ResizeAllPanesToLayout();
                            InvalidateRect(hwnd_, nullptr, FALSE);
                        }
                        break;
                    }
                }
            }
        }
        return;
    }
    if (draggingDivider_) {
        draggingDivider_ = nullptr;
        ReleaseCapture();
    }
    if (selecting_) {
        selecting_ = false;
        ReleaseCapture();
        // A plain click selects nothing; keeping it would make the next right click copy instead of paste.
        if (selectingPane_ && selectingPane_->isSelectionEmpty()) selectingPane_->ClearSelection();
        if (selectingPane_ && settings_.copyOnSelect && !selectingPane_->SelectedText().empty()) {
            CopySelectionToClipboard();
        }
        selectingPane_ = nullptr;
    }
}

bool AppWindow::TryOpenSmartLink(PaneSession* pane, int64_t absLine, int col) {
    using filesearch::LocalPathFromFileUri;
    // A link the program made (OSC 8): opened if it is to the web, mail or a local file, and nothing else.
    const Line& cells = pane->terminal().GetLine(absLine);
    if (col >= 0 && static_cast<size_t>(col) < cells.cells.size() && cells.cells[static_cast<size_t>(col)].link) {
        const std::string uri = pane->terminal().LinkTarget(cells.cells[static_cast<size_t>(col)].link);
        std::string scheme = uri.substr(0, uri.find(':'));
        std::transform(scheme.begin(), scheme.end(), scheme.begin(), [](char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); });
        // What it says can be anything, so where it goes is shown.
        const std::string shown = uri.size() > 200 ? uri.substr(0, 200) + "..." : uri;
        if (scheme == "file") {
            // A folder is opened; a file is only shown in its folder, as opening it could run it.
            const std::wstring path = Utf8ToWide(LocalPathFromFileUri(uri));
            const DWORD attributes = path.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(path.c_str());
            if (path.empty()) {
                ShowStatusBanner("Only links to files on this computer are opened, not " + shown, 5000);
            } else if (attributes == INVALID_FILE_ATTRIBUTES) {
                ShowStatusBanner("No such file: " + WideToUtf8(path), 5000);
            } else if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
                ShellExecuteW(hwnd_, L"explore", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            } else if (PIDLIST_ABSOLUTE item = ILCreateFromPathW(path.c_str())) {
                SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
                ILFree(item);
            }
        } else if (scheme == "http" || scheme == "https" || scheme == "mailto" || scheme == "ftp") {
            ShellExecuteW(hwnd_, L"open", Utf8ToWide(uri).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ShowStatusBanner("Opening " + shown, 4000);
        } else {
            ShowStatusBanner("Links of the kind \"" + scheme + ":\" aren't opened.", 4000);
        }
        return true;
    }
    const std::u32string line = pane->terminal().LineText(absLine);  // a character for each column
    if (col < 0 || static_cast<size_t>(col) >= line.size()) return false;

    // Extract token around `col`.
    auto isTokenChar = [](char32_t c) { return c > U' ' && std::u32string_view(U"\"'<>()[]").find(c) == std::u32string_view::npos; };
    size_t l = static_cast<size_t>(col), r = static_cast<size_t>(col);
    while (l > 0 && isTokenChar(line[l - 1])) --l;
    while (r < line.size() && isTokenChar(line[r])) ++r;
    const std::string token = WideToUtf8(U32ToWide(line.substr(l, r - l)));
    if (token.empty()) return false;

    if (token.rfind("http://", 0) == 0 || token.rfind("https://", 0) == 0) {
        ShellExecuteW(hwnd_, L"open", Utf8ToWide(token).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    }

    // Match path:line (e.g. src/main.cpp:42).
    // Not one that starts with - (an option for the editor) or with two slashes (a file on another computer).
    static const std::regex kFileLineRe(R"(^((?!-|[/\\]{2})[A-Za-z0-9_./\\:-]+\.[A-Za-z0-9]+):(\d+))");
    std::smatch m;
    if (token.size() < 1024 && std::regex_search(token, m, kFileLineRe)) {  // a longer one can be too much for it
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

void AppWindow::ToggleSessionRecording() {
    PaneSession* p = ActivePane();
    if (!p || p->embeddedWindow()) {
        ShowStatusBanner("This session can't be recorded as an asciicast", 4000);
        return;
    }
    if (p->isRecording()) {
        const std::string saved = p->recordingPath();
        p->StopRecording();
        ShowStatusBanner("Stopped recording: " + saved, 5000);
        return;
    }
    std::string err;
    if (!p->StartRecording(&err)) {
        ShowErrorBanner("Couldn't start recording: " + err, 5000, HelpAt{"Files that can't be written"});
        return;
    }
    ShowStatusBanner("Recording session to " + p->recordingPath(), 5000);
}

void AppWindow::OpenLogsFolder() {
    const std::wstring dir = ResolveLogsDirectory(settings_.logDirectory);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    ShellExecuteW(hwnd_, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void AppWindow::ExportConnectionBook() {
    wchar_t fileBuf[MAX_PATH] = L"connection-book.json";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Connection Books (*.json;*.jsonc)\0*.json;*.jsonc\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"json";
    ofn.lpstrTitle = L"Export Connection Book";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return;
    size_t count = 0;
    std::string error;
    if (!ExportConnectionBookFile(fileBuf, "", count, error)) {
        ShowErrorBanner("Couldn't export connection book: " + error, 6000, HelpAt{"Shared connection books"});
        return;
    }
    ShowStatusBanner("Exported " + std::to_string(count) + (count == 1 ? " entry to " : " entries to ") +
                         WideToUtf8(fileBuf),
                     5000);
}

void AppWindow::ImportConnectionBook() {
    wchar_t fileBuf[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Connection Books (*.json;*.jsonc)\0*.json;*.jsonc\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Import Connection Book";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    ConnectionBookSummary summary;
    std::string error;
    if (!ImportConnectionBookFile(fileBuf, false, summary, error)) {
        ShowErrorBanner("Couldn't import connection book: " + error, 6000, HelpAt{"Shared connection books"});
        return;
    }
    if (summary.changed()) ExecuteAction("reloadSettings");
    ShowStatusBanner("Connection book: " + std::to_string(summary.added) + " added, " +
                         std::to_string(summary.skipped) + " already present",
                     5000);
}

void AppWindow::SyncConnectionBooks() {
    if (settings_.connectionBooks.empty()) {
        ShowErrorBannerFor("No connectionBooks configured in settings.json", 5000, "termi-nous", HelpAt{"Shared connection books"}.section);
        return;
    }
    ConnectionBookSummary summary;
    std::vector<std::string> warnings;
    SyncConnectionBookFiles(settings_.connectionBooks, summary, warnings);
    if (summary.changed()) ExecuteAction("reloadSettings");
    std::string msg = "Synced connection books: " + std::to_string(summary.added) + " added, " +
                      std::to_string(summary.updated) + " updated, " + std::to_string(summary.skipped) + " unchanged";
    if (!warnings.empty()) msg += " (" + warnings.front() + ")";
    ShowStatusBanner(msg, 6000);
}

void AppWindow::ImportIconPack() {
    wchar_t fileBuf[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Icon Packs (*.json;*.jsonc)\0*.json;*.jsonc\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Import Icon Pack";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    std::ifstream in(std::filesystem::path(fileBuf), std::ios::binary);
    if (!in) {
        ShowErrorBanner("Couldn't open that icon pack file", 5000, HelpAt{"Icon packs, colour schemes and pictures"});
        return;
    }
    std::string text((std::istreambuf_iterator<char>(in)), {});
    Json doc;
    std::string err;
    if (!Json::Parse(text, doc, &err)) {
        ShowErrorBanner("Couldn't parse icon pack: " + err, 6000, HelpAt{"Icon packs, colour schemes and pictures"});
        return;
    }
    const std::vector<IconPack> imported = ParseIconPacksJson(doc, &err);
    if (imported.empty()) {
        ShowErrorBannerFor(err.empty() ? "No valid icon packs found in that file" : err, 6000, "termi-nous", HelpAt{"Icon packs, colour schemes and pictures"}.section);
        return;
    }
    Json existing = ReadSettingsValue("iconPacks");
    std::vector<IconPack> saved = existing.isArray() ? ParseIconPacksJson(existing) : std::vector<IconPack>{};
    for (const IconPack& p : imported) {
        bool replaced = false;
        for (IconPack& cur : saved) {
            if (_stricmp(cur.name.c_str(), p.name.c_str()) == 0) {
                cur = p;
                replaced = true;
                break;
            }
        }
        if (!replaced) saved.push_back(p);
    }
    Json arr = Json::MakeArray();
    for (const IconPack& p : saved) arr.push(IconPackToJson(p));
    if (!UpdateSettingsFile({{"iconPacks", arr}, {"iconPack", Json(imported.front().name)}}, &err)) {
        ShowErrorBanner("Couldn't save icon pack: " + err, 6000, kHelpSettingsFile);
        return;
    }
    ExecuteAction("reloadSettings");
    InvalidateBar();
    ShowStatusBanner("Imported icon pack \"" + imported.front().name + "\"", 5000);
}

void AppWindow::ExportSessionText(bool allSessions, bool redact) {
    // The moment saving was asked for, for the name offered.
    const std::time_t now = std::time(nullptr);
    std::tm when{};
    localtime_s(&when, &now);
    // What goes in it, before asking where: a session without text is said so at once.
    std::string text;
    size_t saved = 0;
    auto hasText = [](const PaneSession* p) { return p && !p->embeddedWindow(); };
    if (!allSessions) {
        PaneSession* p = ActivePane();
        if (!hasText(p)) {
            ShowStatusBanner("This session has no text to save (it shows another computer's screen)", 4000);
            return;
        }
        text = SessionText(p->terminal());
        saved = 1;
    } else {
        for (size_t ti = 0; ti < tabs_.size(); ++ti) {
            std::vector<PaneSession*> panes;
            CollectPanes(tabs_[ti]->root.get(), panes);
            for (PaneSession* p : panes) {
                if (!hasText(p)) continue;
                text += "=== Tab " + std::to_string(ti + 1) + " (" + tabs_[ti]->EffectiveTitle() + ") - " +
                        p->DisplayTitle() + " ===\r\n" + SessionText(p->terminal()) + "\r\n";
                ++saved;
            }
        }
        if (saved == 0) {
            ShowStatusBanner("No session has text to save", 4000);
            return;
        }
    }
    if (redact) text = RedactSecrets(text);  // (what looks like a secret; not said here, the readme tells)

    wchar_t fileBuf[MAX_PATH] = L"";
    const Tab* tab = ActiveTab();
    const std::string offered = allSessions || !tab ? SessionFileName("All sessions", "", when)
                                                    : SessionFileName(tab->EffectiveTitle(), tab->section, when);
    wcsncpy_s(fileBuf, Utf8ToWide(offered).c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    ofn.lpstrDefExt = L"txt";
    ofn.lpstrTitle = redact ? L"Save as Text" : nullptr;
    if (!GetSaveFileNameW(&ofn)) return;

    std::ofstream out(fileBuf, std::ios::binary | std::ios::trunc);
    out << text;
    if (!out) {
        ShowErrorBanner("Couldn't write " + WideToUtf8(fileBuf), 6000, HelpAt{"Files that can't be written"});
        return;
    }
    std::string what = saved == 1 ? "Saved the session's text to " : "Saved " + std::to_string(saved) + " sessions' text to ";
    what += WideToUtf8(fileBuf);
    ShowStatusBanner(what, 6000);
}

void AppWindow::SaveWorkspaceState() const {
    if (keepWorkspaceFile_) return;
    Json root = SerializeWorkspace(tabs_, activeTab_);
    if (!detached_.empty()) {
        Json arr = root["tabs"];
        if (!arr.isArray()) arr = Json::MakeArray();
        for (const auto& win : detached_) {
            if (!win->tab()) continue;
            Json tj = SerializeTab(*win->tab());
            if (!tj.isNull()) arr.push(std::move(tj));
        }
        root.set("tabs", arr);
    }
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (barMonitor_ && GetMonitorInfoW(barMonitor_, &mi)) root.set("monitor", WideToUtf8(mi.szDevice));
    std::ofstream out(WorkspaceStatePath(), std::ios::binary);
    if (out) out << root.Dump(2);
}

bool AppWindow::AgreeToBookCommand(const QuickCommand& task) {
    constexpr size_t kMost = 1500;
    std::string shown = task.command.substr(0, kMost);
    if (task.command.size() > kMost) shown += "\n... and " + std::to_string(task.command.size() - kMost) + " more characters";
    const std::string question = "\"" + task.name + "\" came with a shared connection book. It runs:\n\n" + shown +
                                 "\n\nRun it? You are asked again only if the book changes it.";
    if (MessageBoxW(hwnd_, Utf8ToWide(question).c_str(), L"Termi-nous", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES) return false;
    const Json saved = ReadSettingsValue("commands");
    Json commands = Json::MakeArray();
    for (size_t i = 0; saved.isArray() && i < saved.size(); ++i) {
        Json one = saved.at(i);
        if (one.isObject() && one["command"].asString() == task.command) one.set(kFromBook, false);
        commands.push(std::move(one));
    }
    std::string error;
    if (!UpdateSettingsFile({{"commands", commands}}, &error)) ShowErrorBanner(error, 5000, kHelpSettingsFile);
    for (QuickCommand& c : settings_.commands)
        if (c.command == task.command) c.fromBook = false;
    return true;
}

std::shared_ptr<PaneSession> AppWindow::RestorePane(const Json& j) {
    const Profile* prof = settings_.FindProfile(j["profile"].asString());
    if (!prof) prof = &settings_.DefaultProfile();
    Profile restored = *prof;
    // A saved "port" is what earlier versions kept for a serial session.
    if (restored.chooseVariant) restored.variant = j["variant"].asString(j["port"].asString());
    return CreatePaneSession(restored, j["cwd"].asString());
}

std::string AppWindow::SavedWorkspaceMonitor() {
    std::ifstream in(WorkspaceStatePath(), std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    Json root;
    return Json::Parse(ss.str(), root) ? root["monitor"].asString() : std::string();
}

bool AppWindow::RestoreWorkspaceState() {
    std::ifstream in(WorkspaceStatePath(), std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    Json root;
    if (!Json::Parse(ss.str(), root)) return false;
    RestorePanelMonitor(root["monitor"].asString());
    return AddTabsFromLayout(root) > 0;
}

size_t AppWindow::AddTabsFromLayout(const Json& root) {
    const Json& arr = root["tabs"];
    if (!arr.isArray() || arr.size() == 0) return 0;
    const size_t first = tabs_.size();
    for (size_t i = 0; i < arr.size(); ++i) {
        const Json& tj = arr.at(i);
        auto tree = BuildPaneTree(tj["tree"], [this](const Json& saved) { return RestorePane(saved); });
        std::vector<PaneSession*> panes;
        CollectPanes(tree.get(), panes);
        if (panes.empty()) continue;
        PaneSession* firstPane = panes.front();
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
    const size_t added = tabs_.size() - first;
    if (added == 0) return 0;
    SwitchToTab(first + std::clamp<size_t>(static_cast<size_t>(std::max(0, root["activeTab"].asInt(0))), 0, added - 1));
    return added;
}

Json AppWindow::LoadWorkspaceBook() const {
    std::ifstream in(WorkspaceBookPath(), std::ios::binary);
    std::ostringstream ss;
    if (in) ss << in.rdbuf();
    Json book;
    if (!in || !Json::Parse(ss.str(), book) || !book.isObject()) book = Json::MakeObject();
    return book;
}

bool AppWindow::WriteWorkspaceBook(const Json& book) const {
    std::ofstream out(WorkspaceBookPath(), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << book.Dump(2);
    return static_cast<bool>(out);
}

void AppWindow::SaveNamedWorkspace(const std::string& typed) {
    const std::string name = CleanWorkspaceName(typed);
    if (name.empty()) {
        ShowErrorBannerFor("A workspace needs a name, without quotation marks, of up to 80 characters", 5000, "termi-nous", HelpAt{"Named workspaces"}.section);
        return;
    }
    if (tabs_.empty()) return;
    const Json book = LoadWorkspaceBook();
    const bool replacing = FindWorkspace(book, name) != nullptr;
    if (!WriteWorkspaceBook(PutWorkspace(book, name, SerializeWorkspace(tabs_, activeTab_)))) {
        ShowErrorBanner("Couldn't write " + WideToUtf8(WorkspaceBookPath()), 6000, HelpAt{"Files that can't be written"});
        return;
    }
    const size_t n = tabs_.size();
    ShowStatusBanner(std::string(replacing ? "Replaced" : "Saved") + " the workspace " + name + ": " +
                     std::to_string(n) + (n == 1 ? " session" : " sessions") +
                     ". Open it from the command palette, or with --workspace", 6000);
    RefreshJumpList();
}

bool AppWindow::OpenNamedWorkspace(const std::string& name) {
    const Json book = LoadWorkspaceBook();
    const Json* ws = FindWorkspace(book, name);
    if (!ws) {
        ShowErrorBannerFor("There is no workspace called " + name, 5000, "termi-nous", HelpAt{"Named workspaces"}.section);
        return false;
    }
    const size_t n = AddTabsFromLayout(*ws);
    if (n == 0) {
        ShowErrorBannerFor("The workspace " + name + " has no sessions", 5000, "termi-nous", HelpAt{"Named workspaces"}.section);
        return false;
    }
    ShowStatusBanner("Opened the workspace " + (*ws)["name"].asString() + ": " + std::to_string(n) +
                     (n == 1 ? " session" : " sessions"), 4000);
    return true;
}

void AppWindow::DeleteNamedWorkspace(const std::string& name) {
    const Json book = LoadWorkspaceBook();
    if (!FindWorkspace(book, name)) return;
    if (!WriteWorkspaceBook(RemoveWorkspace(book, name))) {
        ShowErrorBanner("Couldn't write " + WideToUtf8(WorkspaceBookPath()), 6000, HelpAt{"Files that can't be written"});
        return;
    }
    ShowStatusBanner("Deleted the workspace " + name + " (its sessions, if open, stay open)", 5000);
    RefreshJumpList();
}

void AppWindow::ComparePanes(PaneSession* first, PaneSession* second) {
    // Named with their session numbers, as two panes often have the same title.
    const std::string nameA = first->DisplayTitle() + " (#" + std::to_string(first->id()) + ")";
    const std::string nameB = second->DisplayTitle() + " (#" + std::to_string(second->id()) + ")";
    OpenCompareTab(nameA, LogicalLines(first->terminal()), nameB, LogicalLines(second->terminal()), first->profile(),
                   "panes");
}

// Copies the selections of every pane that has one at once, each under its pane's name.
void AppWindow::CopySelections() {
    std::vector<NamedText> selections;
    for (PaneSession* p : PanesWithSelections())
        selections.push_back({p->DisplayTitle() + " (#" + std::to_string(p->id()) + ")", p->SelectedText()});
    if (selections.empty()) {
        ShowStatusBanner("Nothing is selected in any pane: drag across text in each one you want first", 4000);
        return;
    }
    SetClipboardText(U32ToWide(CombineSelections(selections)));
    ShowStatusBanner(selections.size() == 1 ? std::string("Copied the selection (it is in one pane only)")
                                            : "Copied the selections of " + std::to_string(selections.size()) + " panes",
                     3000);
}

// A diff of what is selected in two panes, in a tab of its own, as Compare This Pane with Another does for all of it.
void AppWindow::CompareSelections() {
    const std::vector<PaneSession*> panes = PanesWithSelections();
    if (panes.size() != 2) {
        ShowStatusBanner(panes.size() < 2 ? "Select text in two panes first (drag across it in each), then compare them"
                                          : std::to_string(panes.size()) +
                                                " panes have a selection: clear the others (a click in a pane clears "
                                                "its own), keeping two",
                         5000);
        return;
    }
    const std::string nameA = "the selection in " + panes[0]->DisplayTitle() + " (#" + std::to_string(panes[0]->id()) + ")";
    const std::string nameB = "the selection in " + panes[1]->DisplayTitle() + " (#" + std::to_string(panes[1]->id()) + ")";
    OpenCompareTab(nameA, SplitLines(panes[0]->SelectedText()), nameB, SplitLines(panes[1]->SelectedText()),
                   panes[0]->profile(), "selections");
}

// The panes with something selected: the active session's first, then the others', each in its layout's order.
std::vector<PaneSession*> AppWindow::PanesWithSelections() {
    std::vector<PaneSession*> panes, out;
    if (Tab* active = ActiveTab()) CollectPanes(active->root.get(), panes);
    for (const auto& tab : tabs_)
        if (tab.get() != ActiveTab()) CollectPanes(tab->root.get(), panes);
    for (PaneSession* p : panes)
        if (p->hasSelection() && !p->isSelectionEmpty() && !p->SelectedText().empty()) out.push_back(p);
    return out;
}

void AppWindow::OpenCompareTab(const std::string& nameA, const std::vector<std::u32string>& linesA,
                               const std::string& nameB, const std::vector<std::u32string>& linesB,
                               const Profile& from, const char* what) {
    const std::vector<DiffLine> diff = DiffLines(linesA, linesB);
    const std::string text = RenderDiff(diff, nameA, nameB, 3, std::string("Comparing two ") + what);
    const DiffCounts counts = CountDiff(diff);
    // A pane with no program behind it, holding the diff; scrollback enough for all of it.
    Profile profile;
    profile.name = "Compare";
    profile.kind = kCompareKind;
    const size_t rows = static_cast<size_t>(std::count(text.begin(), text.end(), '\n'));
    auto pane = std::make_shared<PaneSession>(nextPaneId_++, profile, 80, 24,
                                              std::max(settings_.scrollback, static_cast<int>(rows) + 100),
                                              std::vector<Trigger>{}, std::string());
    pane->terminal().Feed("\x1b]0;Compare: " + nameA + " / " + nameB + "\x07");
    pane->terminal().Feed(text);
    pane->terminal().Feed("\x1b[?25l");  // no cursor: nothing is typed here
    auto tab = std::make_unique<Tab>();
    tab->id = nextTabId_++;
    tab->title = "Compare: " + nameA + " / " + nameB;
    tab->sessionCategory = from.kind;
    tab->section = SectionNameFor(from);
    tab->root = std::make_unique<SplitNode>();
    tab->root->pane = pane;
    tab->activePane = pane.get();
    tabs_.push_back(std::move(tab));
    SwitchToTab(tabs_.size() - 1);
    pane->ScrollToTop();
    InvalidateRect(hwnd_, nullptr, FALSE);
    ShowStatusBanner(counts.removed + counts.added == 0
                         ? std::string("The two ") + what + " are the same"
                         : std::to_string(counts.removed) + (counts.removed == 1 ? " line" : " lines") + " only in " + nameA + ", " +
                               std::to_string(counts.added) + " only in " + nameB, 5000);
}

void AppWindow::ChooseBackgroundImage() {
    wchar_t fileBuf[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrTitle = L"Choose a Background Picture";
    ofn.lpstrFilter = L"Pictures (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.webp)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.webp\0"
                      L"All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    std::string error;
    if (!UpdateSettingsFile({{"backgroundImage", WideToUtf8(fileBuf)}}, &error)) {
        ShowErrorBanner("The settings could not be saved: " + error, 6000, kHelpSettingsFile);
        return;
    }
    ExecuteAction("reloadSettings");
    ShowStatusBanner("Background picture set; backgroundImageOpacity and backgroundImageStretch in settings.json "
                     "change how it shows", 6000);
}

void AppWindow::ExportColorScheme() {
    const PaneSession* pane = ActivePane();
    // A copy: the settings can be read again while the file box is open.
    const ColorScheme scheme = settings_.SchemeFor(pane ? pane->profile() : settings_.DefaultProfile());
    std::wstring name = Utf8ToWide(scheme.name);
    for (wchar_t& c : name)
        if (wcschr(L"<>:\"/\\|?*", c) || c < 32) c = L'_';
    wchar_t fileBuf[MAX_PATH] = L"";
    wcsncpy_s(fileBuf, (name + L".json").c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrTitle = L"Export Colour Scheme";
    ofn.lpstrFilter = L"Colour Schemes (*.json)\0*.json\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    ofn.lpstrDefExt = L"json";
    if (!GetSaveFileNameW(&ofn)) return;
    std::ofstream out(fileBuf, std::ios::binary | std::ios::trunc);
    out << SchemeToJson(scheme).Dump(2) << "\n";
    if (!out) {
        ShowErrorBanner("Couldn't write " + WideToUtf8(fileBuf), 6000, HelpAt{"Files that can't be written"});
        return;
    }
    ShowStatusBanner("Exported the colour scheme " + scheme.name + " to " + WideToUtf8(fileBuf) +
                     " (Windows Terminal reads it too, in its \"schemes\")", 6000);
}

void AppWindow::ImportColorSchemes() {
    wchar_t fileBuf[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrTitle = L"Import Colour Schemes";
    ofn.lpstrFilter = L"Colour Schemes (*.json;*.itermcolors)\0*.json;*.itermcolors\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    std::ifstream in(fileBuf, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::wstring stem = fileBuf;
    stem = stem.substr(stem.find_last_of(L"\\/") + 1);
    stem = stem.substr(0, stem.find_last_of(L'.'));
    std::string error;
    const std::vector<Json> found = ParseSchemeFile(text, WideToUtf8(stem), &error);
    if (found.empty()) {
        ShowErrorBannerFor("No colour schemes were found in " + WideToUtf8(fileBuf) + ": " + error, 6000, "termi-nous", HelpAt{"Icon packs, colour schemes and pictures"}.section);
        return;
    }
    // Added to settings.json's list as it is there; one with a name here already is left as it is.
    Json schemesNow = ReadSettingsValue("schemes");
    if (!schemesNow.isArray()) schemesNow = Json::MakeArray();
    std::vector<std::string> added, skipped;
    for (const Json& s : found) {
        const std::string name = s["name"].asString();
        const bool there = std::any_of(settings_.schemes.begin(), settings_.schemes.end(),
                                       [&](const ColorScheme& c) { return LowerStr(c.name) == LowerStr(name); }) ||
                           std::find(added.begin(), added.end(), name) != added.end();
        if (there) {
            skipped.push_back(name);
            continue;
        }
        schemesNow.push(s);
        added.push_back(name);
    }
    if (added.empty()) {
        ShowStatusBanner("Nothing new: " + std::to_string(skipped.size()) +
                         (skipped.size() == 1 ? " scheme is" : " schemes are") + " here already, by name", 5000);
        return;
    }
    if (!UpdateSettingsFile({{"schemes", schemesNow}}, &error)) {
        ShowErrorBanner("The settings could not be saved: " + error, 6000, kHelpSettingsFile);
        return;
    }
    ExecuteAction("reloadSettings");
    std::string names;
    for (size_t i = 0; i < added.size() && i < 3; ++i) names += (i ? ", " : "") + added[i];
    if (added.size() > 3) names += ", ...";
    ShowStatusBanner("Imported " + std::to_string(added.size()) + (added.size() == 1 ? " colour scheme (" : " colour schemes (") +
                     names + ")" + (skipped.empty() ? std::string() : ", " + std::to_string(skipped.size()) + " here already") +
                     ". A profile uses one by its colorScheme in settings.json", 7000);
}

void AppWindow::RefreshJumpList() {
    const std::vector<std::string> workspaces = WorkspaceNames(LoadWorkspaceBook());
    UpdateJumpList(JumpListTasks(settings_.profiles, 10, workspaces));
    WriteLaunchIndex(settings_.profiles, workspaces);  // for the PowerToys Run plugin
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
    fullscreen_ = !fullscreen_;
    PlacePanel();
}

void AppWindow::SwitchToTab(size_t index) {
    if (index >= tabs_.size()) return;
    ForgetLayout();
    activeTab_ = index;
    tabs_[index]->lastUsed = ++useCounter_;
    if (ActivePane()) ActivePane()->ClearAlerts();
    ResizeAllPanesToLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    accessibility_.NotifyNameChanged();
    accessibility_.NotifyTextChanged();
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

void AppWindow::ShowErrorBanner(const std::string& msg, UINT durationMs, const HelpAt& help) {
    LogError(msg, "");
    ShowErrorBannerFor(msg, static_cast<int>(durationMs), help.file ? help.file : "termi-nous", help.section);
}

// For what is in the error log already, such as what a plugin reports.
void AppWindow::ShowErrorBannerFor(const std::string& text, int milliseconds, const std::string& helpFile, const std::string& section) {
    ShowStatusBanner(text, static_cast<UINT>(milliseconds));
    OfferHelp(helpFile, section);
}

void AppWindow::OfferHelp(const std::string& file, const std::string& section) {
    if (!HelpExists(file)) return;  // such as for a plugin that came without one
    bannerHelp_ = {file, section};
    renderState_.statusBannerHelp = true;
    accessibility_.Announce("Help on the Last Error, in the command palette, says more.");
}

void AppWindow::ShowHelp(const std::string& helpFile, const std::string& section) { ShowHelpWindow(helpFile, section); }

// A session that failed says why in its pane; the banner adds the Help button. Only where the exit code means that:
// a session a plugin runs itself, and ssh.exe, which ends with 255 for errors of its own.
void AppWindow::TellOfFailedSession(const PaneSession& pane, int code) {
    const Profile& p = pane.profile();
    const bool ssh = p.plugin == "ssh" && code == 255;
    if (code == 0 || !(ssh || p.type == ProfileType::Plugin)) return;
    if (ssh) LogError(pane.DisplayTitle(), "ssh couldn't connect, or lost the connection");
    ShowErrorBannerFor(pane.DisplayTitle() + " ended because of an error. Its pane says why.", 8000, p.plugin, kHelpTrouble.section);
}

void AppWindow::ShowStatusBanner(const std::string& msg, UINT durationMs, std::function<void()> onClick) {
    bannerAction_ = std::move(onClick);  // a message without one replaces one with it
    renderState_.statusBannerHelp = false;
    renderState_.statusBanner = msg;
    // Long enough to read, however long the caller asked for.
    SetTimer(hwnd_, kTimerStatus, BannerDuration(Utf8ToWide(msg).size(), durationMs), nullptr);
    accessibility_.Announce(msg);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

AccessibleSnapshot AppWindow::BuildAccessibilitySnapshot() {
    const PaneSession* pane = ActivePane();
    const Tab* tab = ActiveTab();
    if (!pane) {
        AccessibleSnapshot snap;
        snap.name = L"Termi-nous";
        return snap;
    }
    AccessibleSnapshot snap = BuildTerminalSnapshot(pane->terminal());
    snap.name = Utf8ToWide(BuildAccessibleWindowName(pane->DisplayTitle(), tab ? tab->section : "",
                                                     pane->terminal().workingDirectory(), renderState_.privacyMode,
                                                     pane->isRecording(), pane->isElevated()));
    return snap;
}

void AppWindow::DismissStatusBanner() {
    KillTimer(hwnd_, kTimerStatus);
    renderState_.statusBanner.clear();
    bannerAction_ = nullptr;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// The status message fades while the mouse is over it: redrawn when the mouse goes onto it or off it.
void AppWindow::TrackBannerHover(float x, float y) {
    const RectF& r = renderer_.bannerRect();
    const bool was = r.contains(renderState_.mouseX, renderState_.mouseY);
    // A host's clock hides while the mouse is near it: redrawn when the mouse comes near one or goes away.
    bool clockChanged = false;
    for (const RectF& clock : renderer_.hostClocks())
        clockChanged = clockChanged || HostClockHidden(clock, renderState_.mouseX, renderState_.mouseY) !=
                                           HostClockHidden(clock, x, y);
    renderState_.mouseX = x;
    renderState_.mouseY = y;
    if (clockChanged) InvalidateRect(hwnd_, nullptr, FALSE);
    if (x >= 0.0f && !mouseTracked_) {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd_, 0};
        mouseTracked_ = TrackMouseEvent(&t) != FALSE;
    }
    if (!renderState_.statusBanner.empty() && was != r.contains(x, y)) InvalidateRect(hwnd_, nullptr, FALSE);
}

// The panel has no taskbar button or title bar, so the notification area icon is how to find and exit it by mouse.
void AppWindow::EnsureTrayIcon() {
    if (trayAdded_) return;
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    nid_.uCallbackMessage = WM_APP_TRAY;
    nid_.hIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                               LR_SHARED));
    if (!nid_.hIcon) nid_.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(nid_.szTip, L"Termi-nous");
    trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
}

void AppWindow::ShowTrayMenu() {
    enum : UINT_PTR { kShow = 1, kSettings, kAgents, kAbout, kExit };
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kShow, L"Show or hide");
    AppendMenuW(menu, MF_STRING, kSettings, L"Settings...");
    AppendMenuW(menu, MF_STRING, kAgents, L"AI agent access...");
    AppendMenuW(menu, MF_STRING, kAbout, L"About Termi-nous...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kExit, L"Exit Termi-nous");
    POINT pt{};
    GetCursorPos(&pt);
    trayMenu_ = true;
    SetForegroundWindow(bar_);  // Otherwise the menu wouldn't close when clicking elsewhere.
    UINT_PTR chosen = static_cast<UINT_PTR>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0, bar_, nullptr));
    DestroyMenu(menu);
    trayMenu_ = false;
    if (GetForegroundWindow() == bar_ && IsWindow(returnFocus_)) SetForegroundWindow(returnFocus_);
    if (chosen == kShow) TogglePanelFromTray();
    else if (chosen == kSettings) OpenSettingsDialog();
    else if (chosen == kAgents) ShowAgentAccess();
    else if (chosen == kAbout) OpenSettingsDialog(SettingsDialog::kAbout);
    else if (chosen == kExit) ExecuteAction("exit");
}

void AppWindow::ShowToastNotification(const std::string& title, const std::string& body, std::function<void()> onClick) {
    toastAction_ = std::move(onClick);
    EnsureTrayIcon();
    nid_.uFlags = NIF_INFO;
    nid_.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(nid_.szInfoTitle, Utf8ToWide(title).c_str(), _TRUNCATE);
    wcsncpy_s(nid_.szInfo, Utf8ToWide(body).c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void AppWindow::HandleFileDrop(HDROP hDrop) {
    PaneSession* p = ActivePane();
    const auto shell = p ? filesearch::ShellOf(p->profile().kind, p->profile().commandLine) : filesearch::ShellKind::Other;
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    std::string combined;
    for (UINT i = 0; i < count; ++i) {
        std::wstring path(DragQueryFileW(hDrop, i, nullptr, 0) + 1, L'\0');
        path.resize(DragQueryFileW(hDrop, i, path.data(), static_cast<UINT>(path.size())));
        if (path.empty()) continue;
        const std::string utf8 = WideToUtf8(path);
        if (!combined.empty()) combined += ' ';
        combined += filesearch::DroppedPath(utf8, shell);
    }
    DragFinish(hDrop);
    if (!combined.empty()) SendToActiveOrBroadcast(combined);
}

}  // namespace tn
