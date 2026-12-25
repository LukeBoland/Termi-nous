#include "LoadingScreen.h"
#include "GuardedProc.h"

#include <dwmapi.h>

#include <algorithm>

namespace tn {

namespace {

constexpr wchar_t kClass[] = L"TermiNousLoading";
constexpr float kWidth = 440.0f;  // DIPs
constexpr float kHeight = 132.0f;

COLORREF Colour(uint32_t rgb) { return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF); }

int Px(float dips, float scale) { return static_cast<int>(dips * scale + 0.5f); }

HFONT MakeFont(float dips, int weight, float scale) {
    return CreateFontW(-Px(dips, scale), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

void FillRound(HDC dc, const RECT& r, int round, COLORREF colour) {
    HBRUSH brush = CreateSolidBrush(colour);
    HPEN pen = CreatePen(PS_SOLID, 1, colour);
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, round, round);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

}  // namespace

LoadingScreen::~LoadingScreen() { Close(); }

void LoadingScreen::Show(HMONITOR monitor, const UiPalette& ui) {
    if (hwnd_) return;
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = GuardedWindowProc<Proc>;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_WAIT);
        wc.lpszClassName = kClass;
        registered = RegisterClassW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor, &mi)) return;
    const RECT& work = mi.rcWork;
    const int cx = (work.left + work.right) / 2, cy = (work.top + work.bottom) / 2;
    // Made at the monitor's middle first, so it has that monitor's DPI, then sized for it.
    hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"Termi-nous is loading",
                            WS_POPUP, cx, cy, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    if (!hwnd_) return;
    ui_ = ui;
    const UINT dpi = GetDpiForWindow(hwnd_);
    scale_ = dpi ? dpi / 96.0f : 1.0f;
    titleFont_ = MakeFont(20.0f, FW_SEMIBOLD, scale_);
    textFont_ = MakeFont(14.0f, FW_NORMAL, scale_);
    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    const int w = Px(kWidth, scale_), h = Px(kHeight, scale_);
    SetWindowPos(hwnd_, HWND_TOPMOST, cx - w / 2, cy - h / 2, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    Pump();
}

void LoadingScreen::Update(const std::wstring& text, size_t step, size_t steps) {
    if (!hwnd_) return;
    text_ = text;
    step_ = step;
    steps_ = steps;
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    Pump();
}

void LoadingScreen::Close() {
    if (hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    if (titleFont_) DeleteObject(titleFont_);
    if (textFont_) DeleteObject(textFont_);
    titleFont_ = textFont_ = nullptr;
}

void LoadingScreen::Pump() {
    // Only this window's messages: the panel's and the tab bar's wait for the message loop, once everything is ready.
    MSG msg;
    while (hwnd_ && PeekMessageW(&msg, hwnd_, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
}

void LoadingScreen::Paint() {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd_, &ps);
    RECT r{};
    GetClientRect(hwnd_, &r);
    // Drawn off-screen first, so the bar moving doesn't flicker.
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, r.right, r.bottom);
    HGDIOBJ oldBitmap = SelectObject(mem, bitmap);

    HBRUSH bg = CreateSolidBrush(Colour(ui_.chromeBg));
    FillRect(mem, &r, bg);
    DeleteObject(bg);
    HBRUSH border = CreateSolidBrush(Colour(ui_.divider));
    FrameRect(mem, &r, border);
    DeleteObject(border);

    SetBkMode(mem, TRANSPARENT);
    const int pad = Px(24.0f, scale_);
    HGDIOBJ oldFont = SelectObject(mem, titleFont_);
    SetTextColor(mem, Colour(ui_.tabActiveText));
    RECT title{pad, Px(20.0f, scale_), r.right - pad, Px(50.0f, scale_)};
    DrawTextW(mem, L"Termi-nous", -1, &title, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);

    SelectObject(mem, textFont_);
    SetTextColor(mem, Colour(ui_.tabInactiveText));
    RECT line{pad, Px(56.0f, scale_), r.right - pad, Px(80.0f, scale_)};
    DrawTextW(mem, text_.c_str(), static_cast<int>(text_.size()), &line,
              DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(mem, oldFont);

    // The bar: how many of the steps are done.
    const int barTop = Px(96.0f, scale_), barHeight = std::max(2, Px(6.0f, scale_));
    const RECT track{pad, barTop, r.right - pad, barTop + barHeight};
    FillRound(mem, track, barHeight, Colour(ui_.switchOffTrack));
    if (steps_ > 0) {
        const double done = std::min(1.0, static_cast<double>(step_) / static_cast<double>(steps_));
        const int width = static_cast<int>((track.right - track.left) * done + 0.5);
        if (width >= barHeight) {
            const RECT fill{track.left, track.top, track.left + width, track.bottom};
            FillRound(mem, fill, barHeight, Colour(ui_.switchOnTrack));
        }
    }

    BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(mem);
    EndPaint(hwnd_, &ps);
}

LRESULT CALLBACK LoadingScreen::Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<LoadingScreen*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_PAINT:
        if (self && self->hwnd_ == hwnd) {
            self->Paint();
            return 0;
        }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;  // a click on it leaves the focus where it was
    case WM_CLOSE:
        return 0;  // gone when everything has loaded, not before
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace tn
