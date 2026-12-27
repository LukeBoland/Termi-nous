#include "HostClockWindow.h"

#include <algorithm>
#include <ctime>

#include "BannerLayout.h"
#include "Timezone.h"
#include "Utf.h"
#include "GuardedProc.h"

namespace tn {

namespace {

constexpr wchar_t kClass[] = L"TermiNousHostClock";
constexpr UINT_PTR kTickTimer = 1;
constexpr UINT kTickMs = 100;
constexpr uint32_t kProductionFill = 0x7F1D1D;
constexpr uint32_t kProductionBorder = 0xFACC15;  // the amber of the production warnings

COLORREF Colour(uint32_t rgb) { return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF); }

}  // namespace

HostClockWindow::~HostClockWindow() {
    if (hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_);
    if (font_) DeleteObject(font_);
}

void HostClockWindow::MakeFont(float scale) {
    if (font_ && fontScale_ == scale) return;
    if (font_) DeleteObject(font_);
    // 25 DIPs, as the renderer's clock.
    font_ = CreateFontW(-static_cast<int>(25.0f * scale + 0.5f), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    fontScale_ = scale;
}

void HostClockWindow::Show(HWND parent, HWND over, const RECT& content, const std::string& tz, bool production,
                           const UiPalette& ui, float scale) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = GuardedWindowProc<Proc>;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClass;
        registered = RegisterClassW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }
    if (!parent) return;
    if (hwnd_ && GetParent(hwnd_) != parent) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (!hwnd_) {
        hwnd_ = CreateWindowExW(WS_EX_NOPARENTNOTIFY, kClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 1, 1, parent, nullptr,
                                GetModuleHandleW(nullptr), this);
        if (!hwnd_) return;
        SetTimer(hwnd_, kTickTimer, kTickMs, nullptr);
        box_ = {};
    }
    const std::wstring before = text_;
    bool redraw = production != production_ || scale != scale_ || !(ui == ui_);
    parent_ = parent;
    tz_ = tz;
    production_ = production;
    ui_ = ui;
    scale_ = scale > 0.0f ? scale : 1.0f;
    MakeFont(scale_);

    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    minute_ = now / 60;
    text_ = Utf8ToWide(FormatTimezoneClockBadge(now, tz));
    SIZE size{};
    if (HDC dc = GetDC(hwnd_)) {
        HGDIOBJ old = SelectObject(dc, font_);
        GetTextExtentPoint32W(dc, text_.c_str(), static_cast<int>(text_.size()), &size);
        SelectObject(dc, old);
        ReleaseDC(hwnd_, dc);
    }
    const RectF area{static_cast<float>(content.left), static_cast<float>(content.top), static_cast<float>(content.right),
                     static_cast<float>(content.bottom)};
    const RectF box = text_.empty() ? RectF{}
                                    : PlaceHostClock(area, static_cast<float>(size.cx) + 32.0f * scale_, 48.0f * scale_,
                                                     6.0f * scale_);
    placed_ = box.width() > 0.0f;
    if (!placed_) {
        ShowWindow(hwnd_, SW_HIDE);
        return;
    }
    const RECT r{static_cast<LONG>(box.left), static_cast<LONG>(box.top), static_cast<LONG>(box.right),
                 static_cast<LONG>(box.bottom)};
    const bool moved = !EqualRect(&r, &box_);
    box_ = r;
    if (moved) {
        const int w = r.right - r.left, h = r.bottom - r.top, round = static_cast<int>(16.0f * scale_);
        SetWindowRgn(hwnd_, CreateRoundRectRgn(0, 0, w + 1, h + 1, round, round), FALSE);
    }
    bool under = false;
    for (HWND w = GetWindow(hwnd_, GW_HWNDPREV); w && !under; w = GetWindow(w, GW_HWNDPREV)) under = w == over;
    if (moved || under)
        SetWindowPos(hwnd_, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
    redraw = redraw || moved || text_ != before;
    if (redraw) InvalidateRect(hwnd_, nullptr, TRUE);
    Tick();
}

void HostClockWindow::Hide() {
    placed_ = false;
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
}

void HostClockWindow::Tick() {
    if (!hwnd_) return;
    // Near the mouse: the cursor within 100 DIPs, over this window's own top-level window (not another program's).
    POINT cursor{};
    bool close = false;
    if (placed_ && GetCursorPos(&cursor)) {
        const HWND under = WindowFromPoint(cursor);
        if (under && GetAncestor(under, GA_ROOT) == GetAncestor(parent_, GA_ROOT)) {
            ScreenToClient(parent_, &cursor);
            const RectF box{static_cast<float>(box_.left), static_cast<float>(box_.top), static_cast<float>(box_.right),
                            static_cast<float>(box_.bottom)};
            close = HostClockHidden(box, static_cast<float>(cursor.x), static_cast<float>(cursor.y), 100.0f * scale_);
        }
    }
    nearMouse_ = close;
    const bool show = placed_ && !close;
    if (show != (IsWindowVisible(hwnd_) != FALSE)) ShowWindow(hwnd_, show ? SW_SHOWNA : SW_HIDE);
    // The next minute.
    if (placed_ && static_cast<int64_t>(std::time(nullptr)) / 60 != minute_) {
        const int64_t now = static_cast<int64_t>(std::time(nullptr));
        minute_ = now / 60;
        text_ = Utf8ToWide(FormatTimezoneClockBadge(now, tz_));
        InvalidateRect(hwnd_, nullptr, TRUE);
    }
}

void HostClockWindow::Paint() {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd_, &ps);
    RECT r{};
    GetClientRect(hwnd_, &r);
    const int round = static_cast<int>(16.0f * scale_);
    HBRUSH fill = CreateSolidBrush(Colour(production_ ? kProductionFill : ui_.paneHeaderInactiveBg));
    HPEN pen = CreatePen(PS_SOLID, std::max(1, static_cast<int>(1.5f * scale_)),
                         Colour(production_ ? kProductionBorder : ui_.divider));
    HGDIOBJ oldBrush = SelectObject(dc, fill);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, round, round);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    DeleteObject(fill);
    HGDIOBJ oldFont = SelectObject(dc, font_);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, Colour(production_ ? 0xFFFFFF : ui_.paneHeaderActiveText));
    DrawTextW(dc, text_.c_str(), static_cast<int>(text_.size()), &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, oldFont);
    EndPaint(hwnd_, &ps);
}

LRESULT CALLBACK HostClockWindow::Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<HostClockWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_TIMER:
            if (self && wParam == kTickTimer) self->Tick();
            return 0;
        case WM_PAINT:
            if (self) {
                self->Paint();
                return 0;
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_NCHITTEST:
            return HTTRANSPARENT;  // the mouse goes to what is under it (it is hidden by then anyway)
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_DESTROY:
            KillTimer(hwnd, kTickTimer);
            if (self && self->hwnd_ == hwnd) self->hwnd_ = nullptr;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace tn
