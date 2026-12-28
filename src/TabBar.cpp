// AppWindow's drop-down panel: a tab bar at the top of the active monitor with the terminal window attached below it,
// which slide together. Also the section submenus, the system-wide hotkeys and the settings dialog.
#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>

#include "AppWindow.h"
#include "ErrorLog.h"
#include "Autostart.h"
#include "ShellIntegration.h"
#include "Utf.h"
#include "GuardedProc.h"

#pragma comment(lib, "shcore.lib")

namespace tn {

namespace {

constexpr wchar_t kBarClass[] = L"TermiNousTabBar";

// Hotkey identifiers, shared by RegisterHotKey and KeyHook.
constexpr int kHotkeyToggle = 1;
constexpr int kHotkeySettings = 2;
constexpr int kHotkeySection = 100;  // + section index
constexpr int kMaxSectionKeys = 12;

// The pointer must rest at the top edge this long, so that passing through (for example to a monitor above) or
// clicking something there doesn't bring the bar down.
constexpr ULONGLONG kRevealDwellMs = 200;
constexpr int kRevealEdgePx = 6;

// Whether another program's window covers the whole monitor, as games and full-screen video do. Maximized windows
// keep their caption style, which tells them apart when the taskbar is hidden.
bool IsFullscreenApp(HWND hwnd, const RECT& monitor) {
    if (!hwnd) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId()) return false;
    wchar_t cls[64] = L"";
    GetClassNameW(hwnd, cls, 64);
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0) return false;  // the desktop
    if ((GetWindowLongW(hwnd, GWL_STYLE) & WS_CAPTION) == WS_CAPTION) return false;
    RECT rc{};
    return GetWindowRect(hwnd, &rc) && rc.left <= monitor.left && rc.top <= monitor.top &&
           rc.right >= monitor.right && rc.bottom >= monitor.bottom;
}

}  // namespace

bool AppWindow::CreateBar(HINSTANCE hInstance) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = GuardedWindowProc<StaticBarProc>;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kBarClass;
    RegisterClassExW(&wc);
    bar_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kBarClass, L"Termi-nous Tab Bar",
                           WS_POPUP, 0, 0, 100, 36, hwnd_, nullptr, hInstance, this);  // Owned, so it stays above.
    return bar_ && barRenderer_.Initialize(bar_);
}

void AppWindow::InvalidateBar() {
    barDirty_ = true;
    if (bar_) InvalidateRect(bar_, nullptr, FALSE);
}

HMONITOR AppWindow::ActiveMonitor() const {
    if (settings_.tabBarMonitor == BarMonitor::Pointer) {
        POINT pt{};
        GetCursorPos(&pt);
        return MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    }
    if (settings_.tabBarMonitor == BarMonitor::Focused || !barMonitor_) {
        HWND fg = GetForegroundWindow();
        if (fg && GetAncestor(fg, GA_ROOTOWNER) != hwnd_) return MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    }
    return barMonitor_ ? barMonitor_ : MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
}

// Returns to the monitor the panel was on when the workspace was saved, if it is still connected.
void AppWindow::RestorePanelMonitor(const std::string& device) {
    if (device.empty() || settings_.tabBarMonitor != BarMonitor::Terminal) return;
    struct Search {
        std::wstring device;
        HMONITOR found = nullptr;
    } search{Utf8ToWide(device)};
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT, LPARAM param) -> BOOL {
            auto* s = reinterpret_cast<Search*>(param);
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(monitor, &mi) && s->device == mi.szDevice) s->found = monitor;
            return s->found == nullptr;
        },
        reinterpret_cast<LPARAM>(&search));
    if (search.found) barMonitor_ = search.found;
}

// Moves the panel to the active monitor. Returns whether it changed.
bool AppWindow::FollowMonitor() {
    HMONITOR monitor = ActiveMonitor();
    if (!monitor || monitor == barMonitor_) return false;
    barMonitor_ = monitor;
    slide_ = 0.0f;  // Slide down afresh there.
    pointerReveal_ = false;
    edgeSince_ = 0;
    InvalidateBar();
    return true;
}

// Whether the terminal, the bar or a dialog belonging to them has the focus.
bool AppWindow::IsPanelFocused() const {
    if (trayMenu_) return false;  // The bar only holds the focus on the menu's behalf.
    HWND fg = GetForegroundWindow();
    if (!fg) return lastFocused_;  // Focus is in transit between windows.
    return GetAncestor(fg, GA_ROOTOWNER) == hwnd_;
}

// Runs on a timer: follows the active monitor and slides the panel in or out.
void AppWindow::TickPanel() {
    if (!bar_) return;
    const bool menu = renderState_.overlay == OverlayMode::SectionMenu;
    const bool autoHide = settings_.tabBarAutoHide;
    // The terminal never jumps between monitors while it is in view; a pinned bar on its own does follow.
    const bool terminalInView = slide_ > 0.0f && tuck_ < 1.0f;
    if (!menu && !terminalInView && !sizing_) FollowMonitor();

    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(barMonitor_, &mi)) {
        barMonitor_ = nullptr;  // It was unplugged; pick another on the next tick.
        slide_ = 0.0f;
        return;
    }

    const bool focused = IsPanelFocused();
    lastFocused_ = focused;
    if (autoHide && !focused) dismissed_ = false;  // Dismissing only has to outlast the focus moving away.

    // Pointer: resting on the top edge above the tabs brings the panel down, and it stays while the pointer is on it.
    POINT pt{};
    GetCursorPos(&pt);
    const float scale = barRenderer_.dpiScale();
    const int contentW = static_cast<int>(renderState_.barContentWidth * scale);
    const int center = (mi.rcMonitor.left + mi.rcMonitor.right) / 2;
    const bool atEdge = pt.y >= mi.rcMonitor.top && pt.y < mi.rcMonitor.top + kRevealEdgePx &&
                        std::abs(pt.x - center) <= contentW / 2;
    const bool dragging = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool overPanel = false;
    for (HWND window : {bar_, hwnd_}) {
        RECT rc{};
        if (!IsWindowVisible(window) || !GetWindowRect(window, &rc)) continue;
        InflateRect(&rc, 8, 8);
        overPanel = overPanel || PtInRect(&rc, pt);
    }
    if (pointerReveal_ && (overPanel || atEdge)) {
        // Still on it.
    } else if (atEdge && !dragging) {
        ULONGLONG now = GetTickCount64();
        if (edgeSince_ == 0) edgeSince_ = now;
        pointerReveal_ = now - edgeSince_ >= kRevealDwellMs;
        if (pointerReveal_ && autoHide) dismissed_ = false;
    } else {
        edgeSince_ = 0;
        pointerReveal_ = false;
    }

    const bool held = GetTickCount64() < holdUntil_ && !dismissed_;
    const bool inUse = menu || held || sizing_ || (focused && !dismissed_);
    const bool blocked = !inUse && IsFullscreenApp(GetForegroundWindow(), mi.rcMonitor);
    const float slideTo = !blocked && (inUse || pointerReveal_ || !autoHide) ? 1.0f : 0.0f;
    const float tuckTo = !autoHide && dismissed_ ? 1.0f : 0.0f;
    auto step = [](float& value, float target) {
        const float diff = target - value;
        value = std::fabs(diff) > 0.004f ? value + diff * 0.25f : target;
    };
    step(slide_, slideTo);
    step(tuck_, tuckTo);
    PlacePanel();
    LayoutEmbedded();  // windows shown in panes follow them, and hide while they slide
    UpdateFocusReports();
    // A busy bar without a percentage (OSC 9;4;3) moves, so it is drawn again now and then while one shows.
    if (++progressTicks_ % 3 == 0) {
        bool busy = false;
        for (const auto& tab : tabs_) {
            int state = 0, value = 0;
            busy = busy || (tab->Progress(state, value) && state == 3);
        }
        if (busy) {
            InvalidateBar();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

// Programs that asked (mode 1004) are told when their pane gains and loses the keyboard.
// Panes in detached windows too: the one in front has the keyboard.
void AppWindow::UpdateFocusReports() {
    HWND fg = GetForegroundWindow();
    PaneSession* now = fg == hwnd_ ? ActivePane() : nullptr;
    for (const auto& win : detached_)
        if (!now && win && win->hwnd() == fg) now = win->activePane();
    const uint64_t id = now ? now->id() : 0;
    if (id == focusReportedPane_) return;
    std::vector<PaneSession*> panes;
    for (auto& tab : tabs_) CollectPanes(tab->root.get(), panes);
    for (const auto& win : detached_)
        if (win) win->CollectAllPanes(panes);
    for (PaneSession* p : panes)
        if (p->id() == focusReportedPane_ && p->terminal().focusReporting()) p->SendReport("\x1b[O");
    if (now && now->terminal().focusReporting()) now->SendReport("\x1b[I");
    focusReportedPane_ = id;
}

// Positions the terminal and the bar for the current slide. To slide, a window stays where it is while its contents
// are drawn higher and its lower part is cut off: moving it past the monitor's top edge could put it on another
// monitor, and resizing it would resize the terminals.
void AppWindow::PlacePanel() {
    MONITORINFO mi{sizeof(mi)};
    if (!bar_ || !GetMonitorInfoW(barMonitor_, &mi)) return;
    const RECT& m = mi.rcMonitor;
    UINT dpiX = 0, dpiY = 0;
    if (SUCCEEDED(GetDpiForMonitor(barMonitor_, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) {
        const bool barChanged = barRenderer_.SetDpi(static_cast<float>(dpiX));
        const bool paneChanged = renderer_.SetDpi(static_cast<float>(dpiX));
        if (barChanged || paneChanged) {
            barDirty_ = true;
            ResizeAllPanesToLayout();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
    const float scale = barRenderer_.dpiScale();
    const int monW = m.right - m.left;
    const bool menu = renderState_.overlay == OverlayMode::SectionMenu;
    // In focus mode the terminal takes the strip's place. A menu then shows the strip over it, rather than moving it
    // down, which would resize it.
    const int fullStrip = static_cast<int>(std::lround(Renderer::kTabBarHeight * scale));
    const int paneTop = renderState_.focusMode ? 0 : fullStrip;
    const int stripH = renderState_.focusMode && !menu ? 0 : fullStrip;
    const int below = std::max<int>(100, (fullscreen_ ? m.bottom : mi.rcWork.bottom) - m.top - paneTop);
    // The terminal is never narrower than the tabs above it.
    const int tabsW = std::min(monW, static_cast<int>(std::ceil(renderState_.barContentWidth * scale)));
    int w = fullscreen_ ? monW : std::max(static_cast<int>(std::lround(monW * settings_.panelWidthPercent / 100.0)), tabsW);
    int h = fullscreen_ ? below
                        : std::max(static_cast<int>(std::lround(below * settings_.panelHeightPercent / 100.0)),
                                   std::min(below, 150));
    if (sizing_) {
        RECT rc{};
        GetWindowRect(hwnd_, &rc);
        w = rc.right - rc.left;
        h = rc.bottom - rc.top;
    }
    w = std::min(w, monW);

    // How far the panel is above its resting place, and how much of the terminal is out of view.
    const int hidden = static_cast<int>(std::lround((1.0f - slide_) * static_cast<float>(paneTop + (tuck_ < 1.0f ? h : 0))));
    const int stripHidden = std::min(hidden, paneTop);
    const int paneHidden = std::min(h, std::max(hidden - stripHidden, static_cast<int>(std::lround(tuck_ * h))));
    const int paneVisible = slide_ > 0.0f ? h - paneHidden : 0;

    const int left = m.left + (monW - w) / 2;
    const int top = m.top + paneTop - stripHidden;
    RECT now{};
    GetWindowRect(hwnd_, &now);
    if (!sizing_ && (now.left != left || now.top != top || now.right - now.left != w || now.bottom - now.top != h)) {
        SetWindowPos(hwnd_, nullptr, left, top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    const float paneShift = static_cast<float>(paneHidden) / scale;
    if (paneVisible <= 0) {
        if (IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_HIDE);
    } else {
        const int region = paneHidden > 0 ? paneVisible : 0;
        const bool uncovered = region != paneRegion_;
        if (uncovered) {
            paneRegion_ = region;
            // The window owns the region from here.
            SetWindowRgn(hwnd_, region > 0 ? CreateRectRgn(0, 0, w, region) : nullptr, FALSE);
        }
        const bool appeared = !IsWindowVisible(hwnd_);
        if (appeared) SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        if (appeared || uncovered || paneShift != renderState_.paneShift) {
            renderState_.paneShift = paneShift;
            // Child windows too (a plugin's side panel): what the region newly shows of them was never painted, and
            // would stay see-through until something in them happened to redraw.
            RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | ((appeared || uncovered) ? RDW_ERASE | RDW_ALLCHILDREN : 0));
        }
    }
    PlaceBar(paneVisible > 0 ? w : 0, stripH, hidden);
}

// panelWidth is the terminal's width while it is in view, which the bar then matches, or 0.
void AppWindow::PlaceBar(int panelWidth, int stripHeight, int hidden) {
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(barMonitor_, &mi)) return;
    const RECT& m = mi.rcMonitor;
    const float scale = barRenderer_.dpiScale();
    const float minWidth = static_cast<float>(panelWidth) / scale;
    if (barDirty_ || minWidth != barLaidOutWidth_) {
        barDirty_ = false;
        barLaidOutWidth_ = minWidth;
        renderState_.activeTab = activeTab_;
        RefreshSections();
        renderState_.barSwitches = {
            {"togglePinMonitor", L"Pin to this monitor", L"Pin", L"", settings_.tabBarMonitor == BarMonitor::Terminal, {}},
            {"toggleTabBar", L"Stay open and on top", L"Stay open", L"", !settings_.tabBarAutoHide, {}},
        };
        barRenderer_.LayoutBar(renderState_, minWidth, static_cast<float>(m.right - m.left) / scale,
                               static_cast<float>(mi.rcWork.bottom - m.top) / scale);  // a submenu ends above the taskbar
        InvalidateRect(bar_, nullptr, FALSE);
    }
    const bool menu = renderState_.overlay == OverlayMode::SectionMenu;
    const int w = static_cast<int>(std::lround(renderState_.barWidth * scale));
    const int stripVisible = std::max(0, stripHeight - hidden);
    RECT menuPx{};
    if (menu) {
        const RectF& r = renderState_.menuRect;
        menuPx = RECT{static_cast<LONG>(std::floor(r.left * scale)), static_cast<LONG>(std::floor(r.top * scale)) - hidden,
                      static_cast<LONG>(std::ceil(r.right * scale)), static_cast<LONG>(std::ceil(r.bottom * scale)) - hidden};
        menuPx.top = std::max<LONG>(0, menuPx.top);
        menuPx.bottom = std::max<LONG>(0, menuPx.bottom);
    }
    if (slide_ <= 0.0f || (stripVisible <= 0 && menuPx.bottom <= 0 && !menu)) {
        if (IsWindowVisible(bar_)) ShowWindow(bar_, SW_HIDE);
        return;
    }

    const int menuBottom = menu ? static_cast<int>(std::ceil(renderState_.menuRect.bottom * scale)) : 0;
    const int h = std::max({stripHeight, menuBottom, 1});
    const int left = m.left + (m.right - m.left - w) / 2;
    RECT now{};
    GetWindowRect(bar_, &now);
    if (now.left != left || now.top != m.top || now.right - now.left != w || now.bottom - now.top != h) {
        SetWindowPos(bar_, nullptr, left, m.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    const RECT strip{0, 0, w, stripVisible};
    if (!EqualRect(&strip, &barRegion_) || !EqualRect(&menuPx, &barMenuRegion_)) {
        barRegion_ = strip;
        barMenuRegion_ = menuPx;
        // Cut the window down to the strip and the menu, leaving the area beside the menu clickable.
        HRGN region = CreateRectRgnIndirect(&strip);
        HRGN menuRegion = CreateRectRgnIndirect(&menuPx);
        CombineRgn(region, region, menuRegion, RGN_OR);
        DeleteObject(menuRegion);
        SetWindowRgn(bar_, region, FALSE);  // The window owns the region from here.
        InvalidateRect(bar_, nullptr, FALSE);
    }
    renderState_.barShift = static_cast<float>(hidden) / scale;
    if (!IsWindowVisible(bar_)) {
        SetWindowPos(bar_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

// Brings the panel down on the active monitor and gives the terminal the focus.
void AppWindow::SummonPanel() {
    HWND fg = GetForegroundWindow();
    if (fg && GetAncestor(fg, GA_ROOTOWNER) != hwnd_) returnFocus_ = fg;
    dismissed_ = false;
    holdUntil_ = GetTickCount64() + 1000;
    FollowMonitor();
    // Windows only gives the focus to a visible window, so start with a sliver of it showing.
    slide_ = std::max(slide_, 0.02f);
    tuck_ = std::min(tuck_, 0.98f);
    PlacePanel();
    SetForegroundWindow(hwnd_);
}

// Slides the panel up (under a pinned bar, just the terminal) and returns to the window that was in use.
void AppWindow::DismissPanel() {
    if (renderState_.overlay == OverlayMode::SectionMenu) CloseOverlay();
    dismissed_ = true;
    pointerReveal_ = false;
    edgeSince_ = 0;
    if (IsPanelFocused() && IsWindow(returnFocus_) && IsWindowVisible(returnFocus_)) SetForegroundWindow(returnFocus_);
}

void AppWindow::TogglePanel() {
    // While showing but not in use, the first press brings the focus to it.
    if (IsPanelFocused() && !dismissed_ && slide_ > 0.0f) DismissPanel();
    else SummonPanel();
}

// Using the notification area has already taken the focus away, so go by whether the terminal is mostly in view.
void AppWindow::TogglePanelFromTray() {
    const bool inView = IsWindowVisible(hwnd_) && slide_ > 0.5f && tuck_ < 0.5f;
    if (inView && !dismissed_) DismissPanel();
    else SummonPanel();
}

// The panel stays centered at the top, so it resizes by its bottom corners and edges.
LRESULT AppWindow::HitTestPanel(LPARAM lParam) const {
    RECT rc{};
    GetWindowRect(hwnd_, &rc);
    const int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam), edge = 6;
    if (fullscreen_ || paneRegion_ > 0) return HTCLIENT;
    const bool left = x < rc.left + edge, right = x >= rc.right - edge, bottom = y >= rc.bottom - edge;
    if (bottom) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
    return left ? HTLEFT : right ? HTRIGHT : HTCLIENT;
}

void AppWindow::OnPanelSizing(WPARAM edge, RECT* rect) const {
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(barMonitor_, &mi)) return;
    const int center = (mi.rcMonitor.left + mi.rcMonitor.right) / 2;
    const int limit = (mi.rcMonitor.right - mi.rcMonitor.left) / 2;
    const bool fromLeft = edge == WMSZ_LEFT || edge == WMSZ_BOTTOMLEFT;
    const bool fromRight = edge == WMSZ_RIGHT || edge == WMSZ_BOTTOMRIGHT;
    if (fromLeft || fromRight) {
        int half = static_cast<int>(fromLeft ? center - rect->left : rect->right - center);
        const int tabsHalf = static_cast<int>(std::ceil(renderState_.barContentWidth * barRenderer_.dpiScale() / 2.0f));
        half = std::clamp(half, std::min(tabsHalf, limit), limit);
        rect->left = center - half;
        rect->right = center + half;
    }
    rect->bottom = std::min(rect->bottom, mi.rcWork.bottom);
}

// Remembers the size the user chose.
void AppWindow::OnPanelSized() {
    if (!sizing_) return;
    sizing_ = false;
    MONITORINFO mi{sizeof(mi)};
    RECT rc{};
    if (!GetMonitorInfoW(barMonitor_, &mi) || !GetWindowRect(hwnd_, &rc)) return;
    const int below = std::max<int>(1, mi.rcWork.bottom - rc.top);
    const int monW = mi.rcMonitor.right - mi.rcMonitor.left;
    // To a hundredth of a percent, which is less than a pixel, so the panel stays the size it was made.
    auto percent = [](int part, int whole) { return std::round(10000.0 * part / whole) / 100.0; };
    settings_.panelWidthPercent = std::clamp(percent(rc.right - rc.left, monW), 20.0, 100.0);
    settings_.panelHeightPercent = std::clamp(percent(rc.bottom - rc.top, below), 15.0, 100.0);
    std::string error;
    if (!UpdateSettingsFile({{"panelWidthPercent", settings_.panelWidthPercent},
                             {"panelHeightPercent", settings_.panelHeightPercent}},
                            &error)) {
        ShowErrorBanner(error, 5000, kHelpSettingsFile);
    }
    PlacePanel();
}

LRESULT CALLBACK AppWindow::StaticBarProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<AppWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->bar_ == hwnd) return self->BarProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT AppWindow::BarProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    HWND bar = bar_;  // Closing the last session destroys the bar while it handles a message.
    const float x = static_cast<float>(GET_X_LPARAM(lParam)) / barRenderer_.dpiScale();
    const float y = static_cast<float>(GET_Y_LPARAM(lParam)) / barRenderer_.dpiScale() + renderState_.barShift;
    switch (msg) {
        case WM_SIZE:
            barRenderer_.Resize(LOWORD(lParam), HIWORD(lParam));
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(bar, &ps);
            barRenderer_.RenderBar(renderState_);
            EndPaint(bar, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_DPICHANGED:
            return 0;  // PlacePanel follows the monitor's DPI.
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
            OnBarMouseDown(x, y, msg == WM_RBUTTONDOWN);
            InvalidateBar();
            return 0;
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL: {
            // Over a submenu, the wheel scrolls it, when it has more rows than fit. Over the tabs, the wheel scrolls them, when there are too many to show at once.
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(bar, &pt);
            const float py = static_cast<float>(pt.y) / barRenderer_.dpiScale() + renderState_.barShift;
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            const float px = static_cast<float>(pt.x) / barRenderer_.dpiScale();
            if (renderState_.overlay == OverlayMode::SectionMenu && renderState_.menuRect.contains(px, py)) {
                if (msg == WM_MOUSEHWHEEL) return 0;
                menuWheel_ += delta * 3;  // three rows a notch; a touchpad sends parts of one
                const int rows = menuWheel_ / WHEEL_DELTA;
                menuWheel_ -= rows * WHEEL_DELTA;
                ScrollSectionMenu(-rows);
                // The rows moved under the mouse, and the one there is chosen, as when the mouse moves.
                for (size_t i = 0; i < renderState_.menuHits.size(); ++i)
                    if (renderState_.menuHits[i].rect.contains(px, py)) renderState_.overlaySelected = renderState_.menuScroll + static_cast<int>(i);
                return 0;
            }
            if (py >= Renderer::kTabBarHeight || !BarScrolls(renderState_.sections.size())) return 0;
            const bool right = msg == WM_MOUSEHWHEEL ? delta > 0 : delta < 0;
            if (delta != 0) ScrollBar(right ? 1 : -1, false);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (dragSectionIndex_ >= 0) {
                if (!dragSectionMoved_ && std::fabs(x - dragSectionStartX_) >= 8.0f) {
                    dragSectionMoved_ = true;
                    if (renderState_.overlay == OverlayMode::SectionMenu) CancelSectionMenu();
                }
                if (dragSectionMoved_) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    for (const auto& hit : renderState_.sectionHits) {
                        if (x >= hit.rect.left && x < hit.rect.right &&
                            hit.sectionIndex != static_cast<size_t>(dragSectionIndex_)) {
                            auto order = ReorderSectionNames(renderState_.sections,
                                                             static_cast<size_t>(dragSectionIndex_), hit.sectionIndex);
                            if (!order.empty()) {
                                settings_.sectionOrder = std::move(order);
                                dragSectionIndex_ = static_cast<int>(hit.sectionIndex);
                                barDirty_ = true;
                                PlacePanel();
                            }
                            break;
                        }
                    }
                }
                return 0;
            }
            if (renderState_.overlay == OverlayMode::SectionMenu) {
                for (const auto& hit : renderState_.menuHits) {
                    if (hit.rect.contains(x, y) && hit.itemIndex != renderState_.overlaySelected) {
                        renderState_.overlaySelected = hit.itemIndex;
                        InvalidateBar();
                        break;
                    }
                }
            }
            return 0;
        case WM_LBUTTONUP:
            if (dragSectionIndex_ >= 0) {
                const size_t idx = static_cast<size_t>(dragSectionIndex_);
                const bool moved = dragSectionMoved_;
                dragSectionIndex_ = -1;
                dragSectionMoved_ = false;
                if (GetCapture() == bar) ReleaseCapture();
                if (moved) {
                    Json arr = Json::MakeArray();
                    for (const std::string& name : settings_.sectionOrder) arr.push(name);
                    std::string error;
                    if (!UpdateSettingsFile({{"sectionOrder", arr}}, &error)) ShowErrorBanner(error, 5000, kHelpSettingsFile);
                } else {
                    const bool menuOpen = renderState_.overlay == OverlayMode::SectionMenu;
                    if (menuOpen && idx == renderState_.menuSection) CancelSectionMenu();
                    else OpenSectionMenu(idx);
                }
                InvalidateBar();
            }
            return 0;
        case WM_CAPTURECHANGED:
            dragSectionIndex_ = -1;
            dragSectionMoved_ = false;
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (OnKeyMessage(bar, wParam, lParam)) {
                InvalidateBar();
                return 0;
            }
            break;
        case WM_CHAR:
            if (renderState_.overlay == OverlayMode::SectionMenu) HandleChar(static_cast<wchar_t>(wParam));
            InvalidateBar();
            return 0;
        case WM_ACTIVATE:
            // Focus moved elsewhere, so leave it there.
            if (LOWORD(wParam) == WA_INACTIVE && renderState_.overlay == OverlayMode::SectionMenu) CloseOverlay();
            return 0;
        case WM_CLOSE:
            return 0;
        case WM_NCDESTROY:
            bar_ = nullptr;
            break;
    }
    return DefWindowProcW(bar, msg, wParam, lParam);
}

void AppWindow::OnBarMouseDown(float x, float y, bool rightButton) {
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
        for (int end = 0; end < 2; ++end)
            if (renderState_.menuMore[end].contains(x, y)) ScrollSectionMenu(static_cast<int>(renderState_.menuHits.size()) * (end == 0 ? -1 : 1));
        if (renderState_.menuRect.contains(x, y)) return;
    }
    for (const auto& mark : renderState_.barMarks) {
        if (!mark.rect.contains(x, y)) continue;
        if (menuOpen) CancelSectionMenu();
        const std::string plugin = mark.pluginId, id = mark.id;  // the marks may change during the call
        if (plugin.empty()) ShowAgentAccess();
        else if (plugins_) plugins_->BarMarkClicked(plugin, id);
        return;
    }
    for (const auto& s : renderState_.barSwitches) {
        if (!s.rect.contains(x, y)) continue;
        if (menuOpen) CancelSectionMenu();
        const std::string action = s.action;  // the switches are laid out again
        ExecuteAction(action);
        return;
    }
    for (int a = 0; a < 2; ++a) {
        const auto& arrow = a == 0 ? renderState_.scrollLeft : renderState_.scrollRight;
        if (!arrow.rect.contains(x, y)) continue;
        if (arrow.enabled) ScrollBar(a == 0 ? -1 : 1, false);
        return;
    }
    for (const auto& hit : renderState_.sectionHits) {
        if (!hit.rect.contains(x, y)) continue;
        if (!rightButton && hit.sectionIndex < renderState_.sections.size() &&
            !renderState_.sections[hit.sectionIndex].hidden) {
            dragSectionIndex_ = static_cast<int>(hit.sectionIndex);
            dragSectionStartX_ = x;
            dragSectionMoved_ = false;
            SetCapture(bar_);
            return;
        }
        if (menuOpen && hit.sectionIndex == renderState_.menuSection) CancelSectionMenu();
        else OpenSectionMenu(hit.sectionIndex);
        return;
    }
    if (menuOpen) CancelSectionMenu();
}

// Opens a section's submenu on its most recently used session. If it is already open, moves to the next row, so
// pressing the section's key again steps through it. Returns false if there is no such section.
bool AppWindow::OpenSectionMenu(size_t sectionIndex) {
    choosingPort_ = false;
    RefreshSections();
    if (sectionIndex >= renderState_.sections.size()) return false;
    renderState_.sectionScroll = BarScrollShowing(renderState_.sectionScroll, renderState_.sections.size(), sectionIndex);
    InvalidateBar();
    if (renderState_.overlay == OverlayMode::SectionMenu && renderState_.menuSection == sectionIndex) {
        int count = std::max(1, static_cast<int>(renderState_.overlayItems.size()));
        renderState_.overlaySelected = (renderState_.overlaySelected + 1) % count;
        return true;
    }
    HWND fg = GetForegroundWindow();
    if (fg && fg != bar_) returnFocus_ = fg;
    if (!IsPanelFocused() && !pointerReveal_) FollowMonitor();

    renderState_.menuSection = sectionIndex;
    renderState_.menuScroll = menuWheel_ = 0;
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
    slide_ = std::max(slide_, 0.02f);  // The bar has to be visible to take the focus.
    PlacePanel();
    SetForegroundWindow(bar_);  // The menu takes keyboard input.
    return true;
}

// While the bar scrolls (more sections than F keys), F1 and F12 scroll it, unless it is at that end, and the rest
// open the sections shown.
bool AppWindow::PressSectionKey(size_t key) {
    RefreshSections();
    const BarKey action = BarKeyAction(key, renderState_.sections.size(), renderState_.sectionScroll);
    if (action.scroll == 0) return OpenSectionMenu(action.section);
    ScrollBar(action.scroll, true);
    return true;
}

// Scrolls the bar one section left (direction < 0) or right. With openMenu, or while a submenu is open, the section
// that came into view (or the one at that end, if it can't scroll further) gets its submenu, which brings the bar
// down to see it.
void AppWindow::ScrollBar(int direction, bool openMenu) {
    RefreshSections();
    const size_t count = renderState_.sections.size();
    if (!BarScrolls(count)) return;
    size_t& scroll = renderState_.sectionScroll;
    scroll = BarScrollStep(scroll, count, direction);
    InvalidateBar();
    PlacePanel();
    if (!openMenu && renderState_.overlay != OverlayMode::SectionMenu) return;
    const BarView view = BarShown(scroll, count);
    const size_t edge = direction < 0 ? view.first : view.last - 1;
    if (renderState_.overlay == OverlayMode::SectionMenu && renderState_.menuSection == edge) return;
    OpenSectionMenu(edge);
}

// Lists the serial ports in the Serial section's menu, to choose the one to open a session on.
void AppWindow::OpenPortMenu(const Profile& profile) {
    CloseOverlay();
    RefreshSections();
    for (size_t i = 0; i < renderState_.sections.size(); ++i) {
        if (renderState_.sections[i].name != SectionNameFor(profile) || !OpenSectionMenu(i)) continue;
        portProfile_ = profile;
        choosingPort_ = true;
        renderState_.menuHits.clear();
        RebuildOverlayItems();
        renderState_.overlaySelected = 0;
        InvalidateBar();
        return;
    }
}

// Scrolls the open submenu down (rows > 0) or up, if it has more rows than are shown. The selected row stays in view.
void AppWindow::ScrollSectionMenu(int rows) {
    const int shown = static_cast<int>(renderState_.menuHits.size()), items = static_cast<int>(renderState_.overlayItems.size());
    if (shown == 0 || shown >= items) return;
    int& scroll = renderState_.menuScroll;
    scroll = std::clamp(scroll + rows, 0, items - shown);
    renderState_.overlaySelected = std::clamp(renderState_.overlaySelected, scroll, scroll + shown - 1);
    InvalidateBar();
}

// Closes the submenu without choosing anything and returns to the window that was in use.
void AppWindow::CancelSectionMenu() {
    CloseOverlay();
    if (GetForegroundWindow() == bar_ && IsWindow(returnFocus_)) SetForegroundWindow(returnFocus_);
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
    InvalidateBar();
}

// Claims the system-wide hotkeys, using the keyboard hook for any that another program already holds.
void AppWindow::ApplyHotkeys() {
    ReleaseHotkeys();
    std::vector<HookedHotkey> taken;
    auto claim = [&](const KeyChord& chord, int id) {
        if (!chord.valid()) return;
        UINT mods = MOD_NOREPEAT;
        if (chord.mods & kModCtrl) mods |= MOD_CONTROL;
        if (chord.mods & kModAlt) mods |= MOD_ALT;
        if (chord.mods & kModShift) mods |= MOD_SHIFT;
        if (chord.mods & kModWin) mods |= MOD_WIN;
        if (!RegisterHotKey(hwnd_, id, mods, chord.vk)) taken.push_back({chord, id});
    };
    claim(settings_.globalHotkey, kHotkeyToggle);
    claim(settings_.settingsHotkey, kHotkeySettings);

    // Plain or Shift+F keys are too common to take from every program, so those only work in the terminal window.
    if (settings_.tabSwitchFKeys && (settings_.tabSwitchMods & (kModCtrl | kModAlt | kModWin))) {
        RefreshSections();
        int count = static_cast<int>(std::count_if(renderState_.sections.begin(), renderState_.sections.end(),
                                                   [](const SessionSection& s) { return !s.hidden; }));
        // Scrolling, every F key does something: F1 and F12 scroll.
        if (BarScrolls(renderState_.sections.size())) count = kMaxSectionKeys;
        count = std::min(kMaxSectionKeys, count);
        for (int i = 0; i < count; ++i) {
            claim(KeyChord{settings_.tabSwitchMods, VK_F1 + static_cast<unsigned>(i)}, kHotkeySection + i);
        }
    }
    if (!keyHook_.Start(hwnd_, taken)) {
        ShowErrorBanner("Some shortcuts are unavailable: the keyboard hook could not be installed", 6000, HelpAt{"Keyboard shortcuts"});
    }
}

void AppWindow::ReleaseHotkeys() {
    UnregisterHotKey(hwnd_, kHotkeyToggle);
    UnregisterHotKey(hwnd_, kHotkeySettings);
    for (int i = 0; i < kMaxSectionKeys; ++i) UnregisterHotKey(hwnd_, kHotkeySection + i);
    keyHook_.Stop();
}

void AppWindow::OnHotkey(int id) {
    if (id == kHotkeyToggle) TogglePanel();
    else if (id == kHotkeySettings) OpenSettingsDialog();
    else if (id >= kHotkeySection) PressSectionKey(static_cast<size_t>(id - kHotkeySection));
}

void AppWindow::OpenSettingsDialog(SettingsDialog::Page page) {
    if (renderState_.overlay == OverlayMode::SectionMenu) CloseOverlay();
    DialogSettings current;
    for (const auto& section : BuildSections(settings_.profiles, tabs_, settings_.sectionOrder, {}, PluginSections()))
        current.order.push_back(section.name);
    current.hidden = settings_.hiddenSections;
    current.keybindings = settings_.keybindings;
    if (plugins_)
        for (const auto& c : plugins_->Commands()) {
            KeyChord usual;
            if (!c.shortcut.empty()) ParseKeyChord(c.shortcut, usual);
            current.pluginCommands.push_back({c.action(), c.label, usual});
        }
    current.globalHotkey = settings_.globalHotkey;
    current.settingsHotkey = settings_.settingsHotkey;
    current.tabKeys = settings_.tabSwitchFKeys;
    current.tabMods = settings_.tabSwitchMods;
    current.autoHide = settings_.tabBarAutoHide;
    current.monitor = settings_.tabBarMonitor;
    current.startAtLogin = StartsAtLogin();
    current.explorerMenu = ExplorerMenuInstalled();
    current.updateAtStart = settings_.checkForUpdates;
    current.more = MoreSettings(ReadSettingsRoot(), settings_);
    {
        std::time_t when = 0;
        std::tm local{};
        char text[64] = {};
        if (update::ParseCheckTime(settings_.lastUpdateCheck, when) && localtime_s(&local, &when) == 0 &&
            std::strftime(text, sizeof(text), "%#d %B %Y at %H:%M", &local))
            current.lastUpdateCheck = std::string("Updates were last looked for on ") + text + ".";
        else
            current.lastUpdateCheck = "Updates haven't been looked for yet.";
    }
    current.listPlugins = [this] {
        std::vector<DialogSettings::PluginRow> rows;
        if (!plugins_) return rows;
        for (const auto& e : plugins_->plugins())
            rows.push_back({e.id, e.name, e.description, e.version, e.problem, e.loaded, e.hasSettings});
        return rows;
    };
    current.setPluginLoaded = [this](const std::string& id, bool load, std::string& error) {
        return SetPluginLoaded(id, load, error);
    };
    current.showPluginSettings = [this](const std::string& id, HWND owner) {
        if (plugins_) plugins_->ShowSettings(id, owner);
    };
    current.listPluginTabs = [this] {
        std::vector<DialogSettings::PluginTab> tabs;
        if (!plugins_) return tabs;
        for (const auto& t : plugins_->SettingsTabs()) {
            tabs.push_back({t.pluginId, t.title, t.subtitle, t.details, t.items, t.actions});
        }
        return tabs;
    };
    current.runPluginSettingsAction = [this](const std::string& pluginId, const std::string& actionId, HWND owner) {
        return plugins_ ? plugins_->RunSettingsAction(pluginId, actionId, owner) : false;
    };
    current.listSections = [this] {
        std::vector<std::string> names;
        for (const auto& section : BuildSections(settings_.profiles, tabs_, settings_.sectionOrder, {}, PluginSections()))
            names.push_back(section.name);
        return names;
    };
    current.checkForUpdates = [this] { CheckForUpdates(true); };
    current.openPluginsFolder = [] {
        std::wstring self(32768, L'\0');
        self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
        const std::filesystem::path folder = std::filesystem::path(self).parent_path() / L"plugins";
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    };

    // While a new shortcut is being pressed, the ones in use must not act on it.
    auto capturing = [this](bool on) { on ? ReleaseHotkeys() : ApplyHotkeys(); };
    auto save = [this, before = current](HWND dialog, const DialogSettings& s) {
        std::string error;
        // A plugin's window, or another program, may have saved the same setting since: its change isn't written over.
        for (const auto& [key, value] : s.moreChanged)
            for (const MoreSetting& was : before.more)
                if (was.key == key && ReadSettingsValue(key).Dump(-1) != was.value.Dump(-1)) {
                    ErrorBox(dialog, Utf8ToWide(was.label + " was changed somewhere else while this window was open. Nothing was saved. Copy what you wrote, then choose Cancel and open Settings again."),
                             kHelpSettingsFile, L"Termi-nous", MB_ICONWARNING);
                    return false;
                }
        if (s.startAtLogin != before.startAtLogin && !SetStartAtLogin(s.startAtLogin, &error)) {
            ErrorBox(dialog, Utf8ToWide("Starting at sign-in could not be changed: " + error), HelpAt{"Starting with Windows, and Explorer's menu"}, L"Termi-nous", MB_ICONERROR);
            return false;
        }
        if (s.explorerMenu != before.explorerMenu && !SetExplorerMenu(s.explorerMenu, &error)) {
            ErrorBox(dialog, Utf8ToWide("Explorer's menu could not be changed: " + error), HelpAt{"Starting with Windows, and Explorer's menu"}, L"Termi-nous", MB_ICONERROR);
            return false;
        }
        Json order = Json::MakeArray();
        for (const auto& name : s.order) order.push(name);
        std::vector<std::pair<std::string, Json>> changes = {{"sectionOrder", order},
                                                             {"tabBarAutoHide", s.autoHide},
                                                             {"tabBarMonitor", BarMonitorName(s.monitor)}};
        if (s.hidden != before.hidden) {
            Json hidden = Json::MakeArray();
            for (const auto& name : s.hidden) hidden.push(name);
            changes.push_back({"hiddenSections", hidden});
        }
        if (!(s.globalHotkey == before.globalHotkey)) changes.push_back({"globalHotkey", KeyChordToConfig(s.globalHotkey)});
        if (!(s.settingsHotkey == before.settingsHotkey))
            changes.push_back({"settingsHotkey", KeyChordToConfig(s.settingsHotkey)});
        if (s.tabKeys != before.tabKeys) changes.push_back({"tabSwitchFKeys", s.tabKeys});
        if (s.updateAtStart != before.updateAtStart) changes.push_back({"checkForUpdates", s.updateAtStart});
        if (s.tabMods != before.tabMods) changes.push_back({"tabSwitchModifier", ModsToConfig(s.tabMods)});
        if (s.keybindings != before.keybindings)
            changes.push_back({"keybindings", ChangedKeybindings(ReadSettingsValue("keybindings"), before.keybindings, s.keybindings)});
        changes.insert(changes.end(), s.moreChanged.begin(), s.moreChanged.end());
        if (UpdateSettingsFile(changes, &error)) {
            ExecuteAction("reloadSettings");
            return true;
        }
        ErrorBox(dialog, Utf8ToWide("The settings could not be saved: " + error), kHelpSettingsFile, L"Termi-nous", MB_ICONERROR);
        return false;
    };
    settingsDialog_.Show(IsPanelFocused() && barMonitor_ ? barMonitor_ : ActiveMonitor(), page, current, capturing, save);
}

}  // namespace tn
