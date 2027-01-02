#include "DetachedWindow.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <dwmapi.h>

#include "BannerLayout.h"
#include "Paste.h"
#include "KittyKeys.h"
#include "PaneGrid.h"
#include "ShellPaths.h"
#include "SmartLinks.h"
#include "Utf.h"
#include "GuardedProc.h"

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

namespace tn {

namespace {

constexpr const wchar_t* kDetachedClass = L"TermiNousDetachedWindowClass";

uint8_t DetachedModifiers() {
    uint8_t m = 0;
    if (GetKeyState(VK_CONTROL) & 0x8000) m |= kModCtrl;
    if (GetKeyState(VK_MENU) & 0x8000) m |= kModAlt;
    if (GetKeyState(VK_SHIFT) & 0x8000) m |= kModShift;
    if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) m |= kModWin;
    return m;
}

}  // namespace

DetachedWindow::~DetachedWindow() { DestroySilently(); }

bool DetachedWindow::Create(HINSTANCE hInstance, const DetachedHost& host, std::unique_ptr<Tab> tab, int width,
                            int height) {
    if (!tab || !host.settings) return false;
    host_ = host;
    tabs_.clear();
    tabs_.push_back(std::move(tab));
    renderState_.settings = host_.settings;
    renderState_.tabs = &tabs_;
    renderState_.activeTab = 0;

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = GuardedWindowProc<StaticWndProc>;
        wc.hInstance = hInstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
        wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
        if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wc.hIconSm = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                                   LR_DEFAULTCOLOR));
        wc.lpszClassName = kDetachedClass;
        RegisterClassExW(&wc);
        classRegistered = true;
    }

    bool hasProd = false;
    {
        std::vector<PaneSession*> panes;
        CollectPanes(tabs_[0]->root.get(), panes);
        for (PaneSession* p : panes) hasProd = hasProd || p->profile().production;
    }
    const std::wstring title = Utf8ToWide((hasProd ? "[PRODUCTION] " : "") + tabs_[0]->EffectiveTitle() + " - Termi-nous");
    lastTitle_ = title;
    HWND hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, kDetachedClass, title.c_str(),
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, width, height,
                                nullptr, nullptr, hInstance, this);
    if (!hwnd) return false;

    accessibility_.Attach(hwnd_, [this] { return BuildAccessibilitySnapshot(); });

    if (HMENU sys = GetSystemMenu(hwnd_, FALSE)) {
        InsertMenuW(sys, 0, MF_BYPOSITION | MF_STRING, kSysCmdMergeTab,
                    L"Merge Back into Main Window\tCtrl+Shift+M");
        InsertMenuW(sys, 1, MF_BYPOSITION | MF_STRING, kSysCmdMergePane,
                    L"Merge into Active Tab as Split Pane");
        InsertMenuW(sys, 2, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
        UpdateSystemMenuState();
    }

    ApplyBackdrop();
    if (!renderer_.Initialize(hwnd_)) {
        DestroySilently();
        return false;
    }
    const UINT dpi = GetDpiForWindow(hwnd_);
    if (dpi > 0) renderer_.SetDpi(static_cast<float>(dpi));
    renderer_.SetFont(host_.settings->fontFace, static_cast<float>(host_.settings->fontSize));

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    ResizePanesToLayout();
    SetForegroundWindow(hwnd_);
    return true;
}

void DetachedWindow::DestroySilently() {
    silentDestroy_ = true;
    accessibility_.Detach();
    if (hwnd_ && IsWindow(hwnd_)) {
        DestroyWindow(hwnd_);
    }
    hwnd_ = nullptr;
}

// As AppWindow::ForgetLayout.
void DetachedWindow::ForgetLayout() {
    renderState_.paneLayouts.clear();
    renderState_.dividerHits.clear();
    if (hwnd_ && GetCapture() == hwnd_) ReleaseCapture();
}

std::unique_ptr<Tab> DetachedWindow::TakeTab() {
    if (tabs_.empty()) return nullptr;
    ForgetLayout();
    std::unique_ptr<Tab> out = std::move(tabs_[0]);
    tabs_.clear();
    return out;
}

bool DetachedWindow::OwnsPane(uint64_t id) const {
    const Tab* t = tab();
    if (!t) return false;
    std::vector<const PaneSession*> panes;
    CollectPanesConst(t->root.get(), panes);
    for (const PaneSession* p : panes) {
        if (p->id() == id) return true;
    }
    return false;
}

PaneSession* DetachedWindow::FindPane(uint64_t id) {
    Tab* t = tab();
    if (!t) return nullptr;
    std::vector<PaneSession*> panes;
    CollectPanes(t->root.get(), panes);
    for (PaneSession* p : panes) {
        if (p->id() == id) return p;
    }
    return nullptr;
}

void DetachedWindow::CollectAllPanes(std::vector<PaneSession*>& out) const {
    const Tab* t = tab();
    if (!t) return;
    CollectPanes(t->root.get(), out);
}

void DetachedWindow::Repaint() {
    if (hwnd_ && IsWindow(hwnd_)) InvalidateRect(hwnd_, nullptr, FALSE);
}

void DetachedWindow::UpdateTitle() {
    if (!hwnd_ || !tab()) return;
    bool hasProd = false;
    std::vector<PaneSession*> panes;
    CollectPanes(tab()->root.get(), panes);
    for (PaneSession* p : panes) hasProd = hasProd || p->profile().production;
    const std::wstring next = Utf8ToWide((hasProd ? "[PRODUCTION] " : "") + tab()->EffectiveTitle() + " - Termi-nous");
    if (next != lastTitle_) {
        lastTitle_ = next;
        SetWindowTextW(hwnd_, next.c_str());
        accessibility_.NotifyNameChanged();
    }
    UpdateSystemMenuState();
}

void DetachedWindow::ApplySettings() {
    if (!hwnd_ || !host_.settings) return;
    ApplyBackdrop();
    renderer_.ForgetBackgroundImages();
    renderer_.SetFont(host_.settings->fontFace, static_cast<float>(host_.settings->fontSize));
    ResizePanesToLayout();
    Repaint();
}

void DetachedWindow::SetCursorBlink(bool on) {
    renderState_.cursorBlinkOn = on;
    Repaint();
}

void DetachedWindow::TickClocks() {
    if (!renderer_.hostClocks().empty() && std::time(nullptr) / 60 != renderer_.hostClockMinute()) Repaint();
}

void DetachedWindow::TrackClockHover(float x, float y) {
    bool changed = false;
    for (const RectF& clock : renderer_.hostClocks())
        changed = changed || HostClockHidden(clock, renderState_.mouseX, renderState_.mouseY) != HostClockHidden(clock, x, y);
    renderState_.mouseX = x;
    renderState_.mouseY = y;
    if (x >= 0.0f && !mouseTracked_ && hwnd_) {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd_, 0};
        mouseTracked_ = TrackMouseEvent(&t) != FALSE;
    }
    if (changed) Repaint();
}

void DetachedWindow::ResizePanesToLayout() {
    if (!hwnd_ || !tab() || !host_.settings) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const float scale = renderer_.dpiScale();
    const float w = static_cast<float>(rc.right - rc.left) / scale;
    const float h = static_cast<float>(rc.bottom - rc.top) / scale;
    const RectF area{0.0f, 0.0f, std::max(100.0f, w), std::max(60.0f, h)};

    std::vector<PaneLayout> layouts;
    std::vector<DividerHit> divs;
    ComputePaneLayout(tab()->root.get(), tab()->zoomedPane, area, Renderer::kPaneGap, layouts, divs);
    FitPanesToLayout(layouts, *host_.settings, renderState_.fontZoomDelta, Renderer::kPaneHeaderHeight,
                     [this](const PaneFont& font) {
                         renderer_.SetFont(font.face, font.size);
                         return CellMetrics{renderer_.cellWidth(), renderer_.cellHeight()};
                     });
}

void DetachedWindow::ApplyBackdrop() {
    if (!hwnd_ || !host_.settings) return;
    BOOL dark = (host_.settings->theme != "light") ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    int backdropType = 1;  // DWMSBT_NONE
    if (host_.settings->backdrop == "mica") backdropType = 2;
    else if (host_.settings->backdrop == "acrylic") backdropType = 3;
    DwmSetWindowAttribute(hwnd_, DWMWA_SYSTEMBACKDROP_TYPE, &backdropType, sizeof(backdropType));
}

void DetachedWindow::UpdateSystemMenuState() {
    if (!hwnd_ || !tab()) return;
    HMENU sys = GetSystemMenu(hwnd_, FALSE);
    if (!sys) return;
    const bool singlePane = tab()->root && tab()->root->isLeaf();
    EnableMenuItem(sys, kSysCmdMergePane, MF_BYCOMMAND | (singlePane ? MF_ENABLED : MF_GRAYED));
}

AccessibleSnapshot DetachedWindow::BuildAccessibilitySnapshot() {
    const Tab* t = tab();
    const PaneSession* p = t ? t->activePane : nullptr;
    if (!p) {
        AccessibleSnapshot snap;
        snap.name = L"Termi-nous";
        return snap;
    }
    AccessibleSnapshot snap = BuildTerminalSnapshot(p->terminal());
    snap.name = Utf8ToWide(BuildAccessibleWindowName(p->DisplayTitle(), t->section, p->terminal().workingDirectory(),
                                                     renderState_.privacyMode, p->isRecording(), p->isElevated()));
    return snap;
}

LRESULT CALLBACK DetachedWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    DetachedWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<DetachedWindow*>(cs->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<DetachedWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->WndProc(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT DetachedWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            // The cursor shows whether typing goes to the terminal.
            renderState_.keyboardFocus = msg == WM_SETFOCUS;
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;  // and on to Windows' own handling
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize = POINT{360, 200};
            return 0;
        }
        case WM_SIZE: {
            const UINT w = LOWORD(lParam), h = HIWORD(lParam);
            renderer_.Resize(w, h);
            ResizePanesToLayout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_DPICHANGED: {
            const UINT dpi = HIWORD(wParam);
            if (dpi > 0) renderer_.SetDpi(static_cast<float>(dpi));
            if (const auto* suggested = reinterpret_cast<const RECT*>(lParam)) {
                SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                             suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            ResizePanesToLayout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            renderState_.activeTab = 0;
            renderer_.Render(renderState_);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;

        case WM_SYSCOMMAND: {
            const UINT cmd = static_cast<UINT>(wParam & 0xFFF0);
            if (cmd == kSysCmdMergeTab && !actionPosted_ && host_.mainHwnd) {
                actionPosted_ = true;
                PostMessageW(host_.mainHwnd, WM_APP_DETACHED_ACTION, kDetachedActionMergeTab,
                             reinterpret_cast<LPARAM>(this));
                return 0;
            }
            if (cmd == kSysCmdMergePane && !actionPosted_ && host_.mainHwnd) {
                actionPosted_ = true;
                PostMessageW(host_.mainHwnd, WM_APP_DETACHED_ACTION, kDetachedActionMergePane,
                             reinterpret_cast<LPARAM>(this));
                return 0;
            }
            break;
        }

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (HandleKeyDown(static_cast<UINT>(wParam), lParam)) return 0;
            break;

        case WM_CHAR:
        case WM_SYSCHAR:
            if (HandleChar(static_cast<wchar_t>(wParam))) return 0;
            break;

        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            SetFocus(hwnd_);
            const float x = static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale();
            const float y = static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale();
            OnMouseDown(x, y, false);
            return 0;
        }
        case WM_RBUTTONDOWN: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale();
            const float y = static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale();
            OnMouseDown(x, y, true);
            return 0;
        }
        case WM_MOUSEMOVE: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale();
            const float y = static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale();
            TrackClockHover(x, y);
            OnMouseMove(x, y);
            return 0;
        }
        case WM_MOUSELEAVE:
            mouseTracked_ = false;
            TrackClockHover(-1.0f, -1.0f);
            if (renderState_.linkHover) {
                renderState_.linkHover = false;
                Repaint();
            }
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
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
        case WM_LBUTTONUP: {
            const float x = static_cast<float>(GET_X_LPARAM(lParam)) / renderer_.dpiScale();
            const float y = static_cast<float>(GET_Y_LPARAM(lParam)) / renderer_.dpiScale();
            OnMouseUp(x, y);
            return 0;
        }
        case WM_CAPTURECHANGED:
            draggingPane_ = nullptr;
            draggingPaneMoved_ = false;
            draggingDivider_ = nullptr;
            selecting_ = false;
            selectingPane_ = nullptr;
            return 0;
        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (DetachedModifiers() & kModCtrl) {
                renderState_.fontZoomDelta =
                    std::clamp(renderState_.fontZoomDelta + (delta > 0 ? 1.0 : -1.0), -6.0, 24.0);
                ResizePanesToLayout();
            } else if (PaneSession* p = activePane()) {
                p->ScrollBy(delta > 0 ? 3 : -3);
            }
            Repaint();
            return 0;
        }
        case WM_DROPFILES:
            HandleFileDrop(reinterpret_cast<HDROP>(wParam));
            return 0;

        case WM_GETOBJECT: {
            LRESULT uiaRes = 0;
            if (accessibility_.HandleGetObject(wParam, lParam, uiaRes)) return uiaRes;
            return DefWindowProcW(hwnd_, msg, wParam, lParam);
        }

        case WM_CLOSE:
            if (!silentDestroy_ && !actionPosted_ && host_.mainHwnd) {
                actionPosted_ = true;
                PostMessageW(host_.mainHwnd, WM_APP_DETACHED_ACTION, kDetachedActionClosed,
                             reinterpret_cast<LPARAM>(this));
                return 0;
            }
            DestroyWindow(hwnd_);
            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
            hwnd_ = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

bool DetachedWindow::HandleKeyDown(UINT vk, LPARAM lParam) {
    (void)lParam;
    const uint8_t mods = DetachedModifiers();

    // Built-in detached window shortcuts.
    if (mods == (kModCtrl | kModShift)) {
        if (vk == 'M' && !actionPosted_ && host_.mainHwnd) {
            actionPosted_ = true;
            PostMessageW(host_.mainHwnd, WM_APP_DETACHED_ACTION, kDetachedActionMergeTab,
                         reinterpret_cast<LPARAM>(this));
            return true;
        }
        if (vk == 'C') { CopySelectionToClipboard(); return true; }
        if (vk == 'V') { PasteFromClipboard(); return true; }
        if (vk == 'D') { SplitActive(SplitAxis::Horizontal); return true; }
        if (vk == 'W') { CloseActivePane(); return true; }
        if (vk == 'O') { FocusNextPane(); return true; }
        if (vk == 'Z') {
            if (Tab* t = tab()) {
                t->zoomedPane = (t->zoomedPane == t->activePane) ? nullptr : t->activePane;
                ResizePanesToLayout();
                Repaint();
            }
            return true;
        }
    }
    if (mods == (kModAlt | kModShift)) {
        if (vk == VK_OEM_PLUS) { SplitActive(SplitAxis::Horizontal); return true; }
        if (vk == VK_OEM_MINUS) { SplitActive(SplitAxis::Vertical); return true; }
    }
    if (mods == kModCtrl) {
        if (vk == VK_OEM_PLUS || vk == VK_ADD) {
            renderState_.fontZoomDelta = std::min(24.0, renderState_.fontZoomDelta + 1.0);
            ResizePanesToLayout();
            Repaint();
            return true;
        }
        if (vk == VK_OEM_MINUS || vk == VK_SUBTRACT) {
            renderState_.fontZoomDelta = std::max(-6.0, renderState_.fontZoomDelta - 1.0);
            ResizePanesToLayout();
            Repaint();
            return true;
        }
        if (vk == '0' || vk == VK_NUMPAD0) {
            renderState_.fontZoomDelta = 0.0;
            ResizePanesToLayout();
            Repaint();
            return true;
        }
    }
    if (mods == kModShift) {
        if (vk == VK_PRIOR) {
            if (PaneSession* p = activePane()) { p->ScrollBy(p->terminal().rows()); Repaint(); }
            return true;
        }
        if (vk == VK_NEXT) {
            if (PaneSession* p = activePane()) { p->ScrollBy(-p->terminal().rows()); Repaint(); }
            return true;
        }
    }

    PaneSession* pane = activePane();
    if (!pane) return false;

    if (const int flags = pane->terminal().keyboardFlags()) {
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
                if ((mods & kModCtrl) && (mods & kModAlt)) break;
                char32_t cp = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR) & 0x7FFF;
                if (cp >= U'A' && cp <= U'Z') cp = cp - U'A' + U'a';
                if (cp >= 0x20 && cp <= 0x7E) seq = KittyEncode(KittyKey::Text, cp, kmods, flags);
                break;
            }
        }
        if (!seq.empty()) {
            pane->ScrollToBottom();
            pane->ClearSelection();
            SendToActiveOrBroadcast(seq);
            Repaint();
            return true;
        }
    }

    if (host_.translateKey) {
        const std::string vt = host_.translateKey(vk, mods, pane->terminal().appCursorKeys());
        if (!vt.empty()) {
            pane->ScrollToBottom();
            pane->ClearSelection();
            SendToActiveOrBroadcast(vt);
            Repaint();
            return true;
        }
    }
    return false;
}

bool DetachedWindow::HandleChar(wchar_t ch) {
    if (ch < 0x20 && ch != L'\r' && ch != L'\n' && ch != L'\t' && ch != 0x1B) return true;
    PaneSession* pane = activePane();
    if (!pane) return false;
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
    std::string utf8 = WideToUtf8(w);
    if (ch == L'\r') utf8 = "\r";
    pane->ScrollToBottom();
    pane->ClearSelection();
    SendToActiveOrBroadcast(utf8);
    Repaint();
    return true;
}

void DetachedWindow::SendToActiveOrBroadcast(const std::string& bytes) {
    Tab* t = tab();
    if (!t) return;
    if (t->broadcastInput) {
        std::vector<PaneSession*> panes;
        CollectPanes(t->root.get(), panes);
        for (PaneSession* p : panes) p->SendInput(bytes);
    } else if (t->activePane) {
        t->activePane->SendInput(bytes);
    }
}

void DetachedWindow::CopySelectionToClipboard() {
    PaneSession* p = activePane();
    if (!p || !p->hasSelection() || p->isSelectionEmpty()) return;
    const std::u32string sel = p->SelectedText();
    if (sel.empty()) return;
    if (host_.setClipboard) host_.setClipboard(U32ToWide(sel));
}

void DetachedWindow::PasteFromClipboard() {
    PaneSession* p = activePane();
    if (!p) return;
    if (!OpenClipboard(hwnd_)) return;
    std::wstring text;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* s = static_cast<const wchar_t*>(GlobalLock(h))) {
            text = s;
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    text = TrimPastedLine(text);  // one line copied with a line break after it: without it
    if (text.empty()) return;
    // It may ask, and this window or the pane be closed or merged back meanwhile.
    const HWND me = hwnd_;
    const uint64_t id = p->id();
    if (host_.checkPasteSafety && !host_.checkPasteSafety(text)) return;
    if (!IsWindow(me) || !activePane() || activePane()->id() != id) return;
    std::string utf8 = WideToUtf8(text);
    if (p->terminal().bracketedPaste()) utf8 = PasteBytes(utf8, true);
    p->ScrollToBottom();
    SendToActiveOrBroadcast(utf8);
    Repaint();
}

void DetachedWindow::SplitActive(SplitAxis axis) {
    Tab* t = tab();
    if (!t || !t->activePane || !host_.createPane) return;
    const Profile& prof = t->activePane->profile();
    const std::string cwd = t->activePane->terminal().workingDirectory();
    const HWND me = hwnd_;
    const uint64_t from = t->activePane->id();
    auto newPane = host_.createPane(prof, cwd);
    // As in AppWindow::SplitActivePane, and this window may be gone too.
    if (!IsWindow(me) || !activePane() || activePane()->id() != from) return;
    t = tab();
    if (SplitPaneNode(t->root.get(), t->activePane, axis, newPane)) {
        t->zoomedPane = nullptr;
        t->activePane = newPane.get();
        ResizePanesToLayout();
        UpdateTitle();
        Repaint();
    }
}

void DetachedWindow::CloseActivePane() {
    Tab* t = tab();
    if (!t || !t->activePane) return;
    if (t->root->isLeaf()) {
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        return;
    }
    ForgetLayout();
    PaneSession* closing = t->activePane;
    if (t->zoomedPane == closing) t->zoomedPane = nullptr;
    // Out of the tree, and no longer the active pane, before it goes: closing it can send messages that walk them.
    if (std::shared_ptr<PaneSession> gone = ExtractPaneNode(t->root, closing)) {
        std::vector<PaneSession*> remaining;
        CollectPanes(t->root.get(), remaining);
        t->activePane = remaining.empty() ? nullptr : remaining.front();
        if (host_.closingPane) host_.closingPane(gone);
        gone.reset();
        ResizePanesToLayout();
        UpdateTitle();
        Repaint();
    }
}

void DetachedWindow::FocusNextPane() {
    Tab* t = tab();
    if (!t || !t->activePane) return;
    std::vector<PaneSession*> panes;
    CollectPanes(t->root.get(), panes);
    if (panes.size() <= 1) return;
    auto it = std::find(panes.begin(), panes.end(), t->activePane);
    const size_t idx = (it == panes.end()) ? 0 : (static_cast<size_t>(it - panes.begin()) + 1) % panes.size();
    t->activePane = panes[idx];
    t->activePane->ClearAlerts();
    UpdateTitle();
    Repaint();
}

void DetachedWindow::HandleFileDrop(HDROP hDrop) {
    PaneSession* pane = activePane();
    if (!pane) {
        DragFinish(hDrop);
        return;
    }
    const auto shell = filesearch::ShellOf(pane->profile().kind, pane->profile().commandLine);
    const UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    std::string combined;
    for (UINT i = 0; i < count; ++i) {
        const UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
        std::wstring buf(len + 1, L'\0');
        DragQueryFileW(hDrop, i, buf.data(), len + 1);
        buf.resize(len);
        const std::string utf8 = WideToUtf8(buf);
        if (!combined.empty()) combined += ' ';
        combined += filesearch::DroppedPath(utf8, shell);
    }
    DragFinish(hDrop);
    if (!combined.empty()) {
        pane->SendInput(combined);
        Repaint();
    }
}

void DetachedWindow::OnMouseDown(float x, float y, bool rightButton) {
    if (rightButton) {
        PaneSession* p = activePane();
        if (p && p->hasSelection() && !p->isSelectionEmpty()) {
            CopySelectionToClipboard();
            p->ClearSelection();
            Repaint();
        } else {
            PasteFromClipboard();
        }
        return;
    }
    for (const auto& d : renderState_.dividerHits) {
        RectF hit = d.barRect;
        hit.left -= 3;
        hit.right += 3;
        hit.top -= 3;
        hit.bottom += 3;
        if (hit.contains(x, y)) {
            draggingDivider_ = d.node;
            SetCapture(hwnd_);
            return;
        }
    }
    for (const auto& pl : renderState_.paneLayouts) {
        if (!pl.bounds.contains(x, y)) continue;
        if (Tab* t = tab()) {
            t->activePane = pl.pane;
            pl.pane->ClearAlerts();
            UpdateTitle();
        }
        if (y < pl.bounds.top + Renderer::kPaneHeaderHeight && renderState_.paneLayouts.size() > 1) {
            draggingPane_ = pl.pane;
            draggingPaneStartX_ = x;
            draggingPaneStartY_ = y;
            draggingPaneMoved_ = false;
            SetCapture(hwnd_);
            Repaint();
            return;
        }
        const int64_t foldPrompt = FoldAt(pl.pane, pl.bounds, y);
        if (foldPrompt >= 0) {
            pl.pane->ToggleFold(foldPrompt);
            Repaint();
            return;
        }
        // Ctrl+Click on a link follows it in the browser, as in the main window.
        int64_t absLine = 0;
        int col = 0;
        if (ScreenToCell(pl.pane, pl.bounds, x, y, absLine, col)) {
            const std::string uri = LinkTargetAt(pl.pane->terminal(), absLine, col);
            if ((DetachedModifiers() & kModCtrl) && !uri.empty() && IsWebTarget(uri)) {
                ShellExecuteW(hwnd_, L"open", Utf8ToWide(uri).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return;
            }
        }
        ScreenToBoundary(pl.pane, pl.bounds, x, y, absLine, col);
        const bool block = (DetachedModifiers() & kModAlt) != 0;
        pl.pane->BeginSelection(absLine, col, block);
        selecting_ = true;
        selectingPane_ = pl.pane;
        selectingBounds_ = pl.bounds;
        SetCapture(hwnd_);
        Repaint();
        return;
    }
}

void DetachedWindow::OnMouseMove(float x, float y) {
    // A link under the mouse shows a hand (WM_SETCURSOR) and "Ctrl+Click to follow" (the renderer).
    const bool link = !draggingPane_ && !draggingDivider_ && !selecting_ && LinkHoverAt(x, y);
    if (link != renderState_.linkHover) {
        renderState_.linkHover = link;
        Repaint();
    }
    if (draggingPane_) {
        if (!draggingPaneMoved_ && std::hypot(x - draggingPaneStartX_, y - draggingPaneStartY_) >= 8.0f) {
            draggingPaneMoved_ = true;
        }
        if (draggingPaneMoved_) SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
        return;
    }
    if (draggingDivider_) {
        const RectF& r = draggingDivider_->bounds;
        if (draggingDivider_->axis == SplitAxis::Horizontal && r.width() > 20.0f) {
            draggingDivider_->ratio = std::clamp((x - r.left) / r.width(), 0.1f, 0.9f);
        } else if (draggingDivider_->axis == SplitAxis::Vertical && r.height() > 20.0f) {
            draggingDivider_->ratio = std::clamp((y - r.top) / r.height(), 0.1f, 0.9f);
        }
        ResizePanesToLayout();
        Repaint();
        return;
    }
    if (selecting_ && selectingPane_) {
        int64_t absLine = 0;
        int col = 0;
        ScreenToBoundary(selectingPane_, selectingBounds_, x, y, absLine, col);
        selectingPane_->UpdateSelection(absLine, col);
        Repaint();
    }
}

void DetachedWindow::OnMouseUp(float x, float y) {
    if (draggingPane_) {
        PaneSession* dragged = draggingPane_;
        const bool moved = draggingPaneMoved_;
        draggingPane_ = nullptr;
        draggingPaneMoved_ = false;
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (moved && tab()) {
            for (const auto& pl : renderState_.paneLayouts) {
                if (pl.bounds.contains(x, y) && pl.pane != dragged) {
                    if (SwapPanes(tab()->root.get(), dragged, pl.pane)) {
                        tab()->activePane = dragged;
                        ResizePanesToLayout();
                        UpdateTitle();
                        Repaint();
                    }
                    break;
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
        if (selectingPane_ && host_.settings && host_.settings->copyOnSelect && !selectingPane_->isSelectionEmpty()) {
            CopySelectionToClipboard();
        }
        selectingPane_ = nullptr;
        ReleaseCapture();
        Repaint();
    }
}

bool DetachedWindow::ScreenToCell(PaneSession* pane, const RectF& paneBounds, float x, float y, int64_t& absLineOut,
                                  int& colOut) const {
    if (!pane || !host_.settings) return false;
    const RectF content = renderer_.PaneContentRect(paneBounds, static_cast<float>(host_.settings->padding));
    if (!content.contains(x, y)) return false;
    const int row = static_cast<int>((y - content.top) / std::max(1.0f, renderer_.cellHeight()));
    const int col = static_cast<int>((x - content.left) / std::max(1.0f, renderer_.cellWidth()));
    const auto view = pane->ViewRows();
    if (row < 0 || row >= static_cast<int>(view.size()) || view[row].hidden > 0) return false;
    absLineOut = view[row].line;
    colOut = std::clamp(col, 0, pane->terminal().cols() - 1);
    return true;
}

bool DetachedWindow::LinkHoverAt(float x, float y) {
    if (!host_.settings) return false;
    for (const auto& pl : renderState_.paneLayouts) {
        if (!pl.bounds.contains(x, y)) continue;
        int64_t absLine = 0;
        int col = 0;
        if (!ScreenToCell(pl.pane, pl.bounds, x, y, absLine, col)) return false;
        const std::string uri = LinkTargetAt(pl.pane->terminal(), absLine, col);
        return !uri.empty() && IsWebTarget(uri);  // only what a Ctrl+Click here opens
    }
    return false;
}

void DetachedWindow::ScreenToBoundary(PaneSession* pane, const RectF& paneBounds, float x, float y,
                                      int64_t& absLineOut, int& colOut) const {
    if (!pane || !host_.settings) return;
    const RectF content = renderer_.PaneContentRect(paneBounds, static_cast<float>(host_.settings->padding));
    const float cw = std::max(1.0f, renderer_.cellWidth());
    const float ch = std::max(1.0f, renderer_.cellHeight());
    const auto view = pane->ViewRows();
    const int row = std::clamp(static_cast<int>(std::floor((y - content.top) / ch)), 0,
                               std::max(0, static_cast<int>(view.size()) - 1));
    absLineOut = view.empty() ? 0 : view[row].line;
    colOut = std::clamp(static_cast<int>(std::floor((x - content.left) / cw + 0.5f)), 0, pane->terminal().cols());
}

int64_t DetachedWindow::FoldAt(PaneSession* pane, const RectF& paneBounds, float y) const {
    if (!pane || !host_.settings) return -1;
    const RectF content = renderer_.PaneContentRect(paneBounds, static_cast<float>(host_.settings->padding));
    if (y < content.top || y >= content.bottom) return -1;
    const int row = static_cast<int>((y - content.top) / std::max(1.0f, renderer_.cellHeight()));
    const auto view = pane->ViewRows();
    if (row < 0 || row >= static_cast<int>(view.size()) || view[row].hidden <= 0) return -1;
    return view[row].prompt;
}

}  // namespace tn
