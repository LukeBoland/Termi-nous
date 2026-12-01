// AppWindow's screen-level tab bar: a topmost strip at the top of the active monitor, its section submenus, the
// system-wide hotkeys and the settings dialog.
#include <algorithm>
#include <cmath>

#include "AppWindow.h"
#include "Utf.h"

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
    wc.lpfnWndProc = StaticBarProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kBarClass;
    RegisterClassExW(&wc);
    bar_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kBarClass, L"Termi-nous Tab Bar",
                           WS_POPUP, 0, 0, 100, 36, nullptr, nullptr, hInstance, this);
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
    if (settings_.tabBarMonitor == BarMonitor::Focused) {
        HWND fg = GetForegroundWindow();
        if (fg && fg != bar_) return MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
        if (barMonitor_) return barMonitor_;
    }
    return MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
}

// Runs on a timer: follows the active monitor and slides the bar in or out.
void AppWindow::TickBar() {
    if (!bar_) return;
    const bool menu = renderState_.overlay == OverlayMode::SectionMenu;
    if (!menu) {
        HMONITOR monitor = ActiveMonitor();
        if (monitor != barMonitor_) {
            barMonitor_ = monitor;
            renderState_.tabBarReveal = 0.0f;
            pointerReveal_ = false;
            edgeSince_ = 0;
            InvalidateBar();
        }
    }
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(barMonitor_, &mi)) {
        barMonitor_ = nullptr;  // It was unplugged; pick another on the next tick.
        return;
    }

    POINT pt{};
    GetCursorPos(&pt);
    const float scale = barRenderer_.dpiScale();
    const int barW = static_cast<int>(std::ceil(renderState_.barWidth * scale));
    const int barLeft = mi.rcMonitor.left + (mi.rcMonitor.right - mi.rcMonitor.left - barW) / 2;
    const int barH = static_cast<int>(std::ceil(Renderer::kTabBarHeight * scale));
    const bool inSpan = pt.x >= barLeft && pt.x < barLeft + barW && pt.y >= mi.rcMonitor.top;
    const bool dragging = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (pointerReveal_ && inSpan && pt.y < mi.rcMonitor.top + barH + 8) {
        // Still over the bar.
    } else if (inSpan && pt.y < mi.rcMonitor.top + kRevealEdgePx && !dragging) {
        ULONGLONG now = GetTickCount64();
        if (edgeSince_ == 0) edgeSince_ = now;
        pointerReveal_ = now - edgeSince_ >= kRevealDwellMs;
    } else {
        edgeSince_ = 0;
        pointerReveal_ = false;
    }

    const bool blocked =
        !menu && (renderState_.focusMode || IsFullscreenApp(GetForegroundWindow(), mi.rcMonitor));
    const float target = !blocked && (menu || !settings_.tabBarAutoHide || pointerReveal_) ? 1.0f : 0.0f;
    float& reveal = renderState_.tabBarReveal;
    const float diff = target - reveal;
    if (diff != 0.0f) {
        reveal = std::fabs(diff) > 0.01f ? reveal + diff * 0.28f : target;
        InvalidateRect(bar_, nullptr, FALSE);
    }
    PlaceBar(mi.rcMonitor);
}

// Sizes the bar window to what is showing. It slides by growing in height rather than moving, since a position above
// the monitor's top edge may belong to another monitor.
void AppWindow::PlaceBar(const RECT& monitor) {
    if (monitor.left != barMonitorRect_.left || monitor.top != barMonitorRect_.top) {
        // Arrive on the monitor first, so that the layout below uses its DPI.
        barMonitorRect_ = monitor;
        barPlaced_ = RECT{};
        SetWindowPos(bar_, nullptr, monitor.left, monitor.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        barRenderer_.RefreshDpi();
        barDirty_ = true;
    }
    const float scale = barRenderer_.dpiScale();
    if (barDirty_) {
        barDirty_ = false;
        renderState_.activeTab = activeTab_;
        RefreshSections();
        barRenderer_.LayoutBar(renderState_, (monitor.right - monitor.left) / scale,
                               (monitor.bottom - monitor.top) / scale);
        InvalidateRect(bar_, nullptr, FALSE);
    }

    const bool menu = renderState_.overlay == OverlayMode::SectionMenu;
    const int w = static_cast<int>(std::ceil(renderState_.barWidth * scale));
    const int stripH = static_cast<int>(std::lround(Renderer::kTabBarHeight * renderState_.tabBarReveal * scale));
    if (stripH <= 0 && !menu) {
        if (IsWindowVisible(bar_)) ShowWindow(bar_, SW_HIDE);
        barPlaced_ = RECT{};
        return;
    }
    const int menuBottom = menu ? static_cast<int>(std::ceil(renderState_.menuRect.bottom * scale)) : 0;
    const int left = monitor.left + (monitor.right - monitor.left - w) / 2;
    RECT want{left, monitor.top, left + w, monitor.top + std::max(stripH, menuBottom)};
    RECT menuPx{};
    if (menu) {
        const RectF& m = renderState_.menuRect;
        menuPx = RECT{static_cast<LONG>(std::floor(m.left * scale)), static_cast<LONG>(std::floor(m.top * scale)),
                      static_cast<LONG>(std::ceil(m.right * scale)), menuBottom};
    }
    if (EqualRect(&want, &barPlaced_) && EqualRect(&menuPx, &barMenuPlaced_)) return;
    barPlaced_ = want;
    barMenuPlaced_ = menuPx;

    // Cut the window down to the strip and the menu, leaving the area beside the menu clickable.
    HRGN region = nullptr;
    if (menu) {
        region = CreateRectRgn(0, 0, w, stripH);
        HRGN menuRegion = CreateRectRgn(menuPx.left, menuPx.top, menuPx.right, menuPx.bottom);
        CombineRgn(region, region, menuRegion, RGN_OR);
        DeleteObject(menuRegion);
    }
    SetWindowRgn(bar_, region, FALSE);  // The window owns the region from here.
    SetWindowPos(bar_, HWND_TOPMOST, want.left, want.top, want.right - want.left, want.bottom - want.top,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(bar_, nullptr, FALSE);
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
    const float y = static_cast<float>(GET_Y_LPARAM(lParam)) / barRenderer_.dpiScale();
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
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
            OnBarMouseDown(x, y, msg == WM_RBUTTONDOWN);
            InvalidateBar();
            return 0;
        case WM_MOUSEMOVE:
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
        if (renderState_.menuRect.contains(x, y)) return;
    }
    for (const auto& hit : renderState_.sectionHits) {
        if (!hit.rect.contains(x, y)) continue;
        if (menuOpen && hit.sectionIndex == renderState_.menuSection) CancelSectionMenu();
        else OpenSectionMenu(hit.sectionIndex);
        return;
    }
    if (renderState_.newTabButtonRect.contains(x, y)) {
        CloseOverlay();
        if (rightButton) OpenOverlay(OverlayMode::NewSessionLauncher);
        else CreateNewTab(settings_.DefaultProfile());
        BringToFront();
        return;
    }
    if (menuOpen) CancelSectionMenu();
}

// Opens a section's submenu on its most recently used session. If it is already open, moves to the next row, so
// pressing the section's key again steps through it. Returns false if there is no such section.
bool AppWindow::OpenSectionMenu(size_t sectionIndex) {
    RefreshSections();
    if (sectionIndex >= renderState_.sections.size()) return false;
    InvalidateBar();
    if (renderState_.overlay == OverlayMode::SectionMenu && renderState_.menuSection == sectionIndex) {
        int count = std::max(1, static_cast<int>(renderState_.overlayItems.size()));
        renderState_.overlaySelected = (renderState_.overlaySelected + 1) % count;
        return true;
    }
    HWND fg = GetForegroundWindow();
    if (fg != bar_) menuReturnFocus_ = fg;
    if (renderState_.overlay == OverlayMode::None) TickBar();  // Settle which monitor is active first.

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
    renderState_.tabBarReveal = 1.0f;
    TickBar();
    SetForegroundWindow(bar_);  // The menu takes keyboard input.
    return true;
}

// Closes the submenu without choosing anything and returns to the window that was in use.
void AppWindow::CancelSectionMenu() {
    CloseOverlay();
    if (GetForegroundWindow() == bar_ && IsWindow(menuReturnFocus_)) SetForegroundWindow(menuReturnFocus_);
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

void AppWindow::BringToFront() {
    ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(hwnd_);
}

// Claims the system-wide hotkeys, using the keyboard hook for any that another program already holds.
void AppWindow::ApplyHotkeys() {
    UnregisterHotKey(hwnd_, kHotkeyToggle);
    UnregisterHotKey(hwnd_, kHotkeySettings);
    for (int i = 0; i < kMaxSectionKeys; ++i) UnregisterHotKey(hwnd_, kHotkeySection + i);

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
        int count = std::min(kMaxSectionKeys, static_cast<int>(renderState_.sections.size()));
        for (int i = 0; i < count; ++i) {
            claim(KeyChord{settings_.tabSwitchMods, VK_F1 + static_cast<unsigned>(i)}, kHotkeySection + i);
        }
    }
    if (!keyHook_.Start(hwnd_, taken)) {
        ShowStatusBanner("Some shortcuts are unavailable: the keyboard hook could not be installed", 6000);
    }
}

void AppWindow::OnHotkey(int id) {
    if (id == kHotkeyToggle) ToggleQuakeWindow();
    else if (id == kHotkeySettings) OpenSettingsDialog();
    else if (id >= kHotkeySection) OpenSectionMenu(static_cast<size_t>(id - kHotkeySection));
}

void AppWindow::OpenSettingsDialog() {
    if (renderState_.overlay == OverlayMode::SectionMenu) CloseOverlay();
    BarSettings current;
    RefreshSections();
    for (const auto& section : renderState_.sections) current.order.push_back(section.name);
    current.autoHide = settings_.tabBarAutoHide;
    current.monitor = settings_.tabBarMonitor;

    auto describe = [this](size_t index, const std::string& name) {
        std::string text = name;
        if (settings_.tabSwitchFKeys && index < kMaxSectionKeys) {
            text += "  (" + KeyChordToString(KeyChord{settings_.tabSwitchMods, VK_F1 + static_cast<unsigned>(index)}) + ")";
        }
        return Utf8ToWide(text);
    };
    auto save = [this](HWND dialog, const BarSettings& s) {
        Json order = Json::MakeArray();
        for (const auto& name : s.order) order.push(name);
        std::string error;
        if (UpdateSettingsFile({{"sectionOrder", order},
                                {"tabBarAutoHide", s.autoHide},
                                {"tabBarMonitor", BarMonitorName(s.monitor)}},
                               &error)) {
            ExecuteAction("reloadSettings");
            return true;
        }
        MessageBoxW(dialog, Utf8ToWide("The settings could not be saved: " + error).c_str(), L"Termi-nous",
                    MB_ICONERROR);
        return false;
    };
    settingsDialog_.Show(ActiveMonitor(), current, describe, save);
}

}  // namespace tn
