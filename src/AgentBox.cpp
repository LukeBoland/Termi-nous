#include "AgentBox.h"

#include <commctrl.h>

#include <algorithm>
#include <fstream>

#include "Utf.h"

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace tn {

namespace {

constexpr wchar_t kClass[] = L"TermiNousAgentBox";
constexpr UINT_PTR kTimerLife = 1, kTimerTest = 2;
// A click or key meant for what was there before the window came up isn't an answer.
constexpr ULONGLONG kSettleMs = 800;

// Whether the message being handled came from a mouse, keyboard, pen or touch, and not from a program.
bool FromTheUser() {
    INPUT_MESSAGE_SOURCE source{};
    return GetCurrentInputMessageSource(&source) && (source.originId == IMO_HARDWARE || source.originId == IMO_SYSTEM);
}

// Kept out of the clipboard's history (Win+V) and what is synced to other devices.
bool CopyPrivately(HWND owner, const std::string& text) {
    const std::wstring wide = Utf8ToWide(text);
    const size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
    if (!OpenClipboard(owner)) return false;
    bool done = false;
    if (HGLOBAL mem = EmptyClipboard() ? GlobalAlloc(GMEM_MOVEABLE, bytes) : nullptr) {
        if (void* p = GlobalLock(mem)) {
            memcpy(p, wide.c_str(), bytes);
            GlobalUnlock(mem);
            // First the mark, so that the code is never there without it.
            HGLOBAL mark = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
            const bool marked = mark && SetClipboardData(RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"), mark);
            if (mark && !marked) GlobalFree(mark);
            done = marked && SetClipboardData(CF_UNICODETEXT, mem);
        }
        if (!done) GlobalFree(mem);
    }
    CloseClipboard();
    return done;
}

#ifdef TERMINOUS_TEST_HOOKS
// For the live test, in builds made for testing only (never one that is released, as it lets a program in without the
// user): the folder where the code is written, and an answer read.
std::wstring TestFolder() {
    wchar_t buf[MAX_PATH] = {};
    return GetEnvironmentVariableW(L"TN_TEST_AGENT_FOLDER", buf, MAX_PATH) ? std::wstring(buf) + L"\\" : std::wstring();
}
void TestWrite(const wchar_t* file, const std::string& text) {
    if (const std::wstring folder = TestFolder(); !folder.empty()) std::ofstream((folder + file).c_str(), std::ios::binary) << text;
}
#endif

}  // namespace

AgentBox::AgentBox(HINSTANCE instance, HMONITOR monitor, Contents contents, std::function<void(int)> chosen)
    : contents_(std::move(contents)), chosen_(std::move(chosen)) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);

    MONITORINFO info{sizeof(info), {}, {}, 0};
    GetMonitorInfoW(monitor, &info);
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    // With a button on the taskbar, so that the keyboard can get to it: it doesn't take the keyboard by itself.
    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_APPWINDOW | WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT;
    hwnd_ = CreateWindowExW(exStyle, kClass, contents_.title.c_str(), style, info.rcWork.left, info.rcWork.top, 100, 100, nullptr, nullptr,
                            instance, this);
    if (!hwnd_) {
        problem_ = LastErrorMessage();
        return;
    }
    if (!contents_.code.empty() && !SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE)) {
        problem_ = L"Windows can't keep it out of screenshots here: " + LastErrorMessage();
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return;
    }
    const UINT dpi = GetDpiForWindow(hwnd_);
    const auto px = [dpi](int n) { return MulDiv(n, static_cast<int>(dpi), 96); };
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi);
    font_ = CreateFontIndirectW(&metrics.lfMessageFont);
    LOGFONTW big = metrics.lfMessageFont;
    big.lfHeight = -px(40);
    big.lfWeight = FW_SEMIBOLD;
    wcscpy_s(big.lfFaceName, L"Consolas");
    codeFont_ = CreateFontIndirectW(&big);

    const int width = px(500), margin = px(18), inner = width - 2 * margin;
    int y = margin;
    const auto child = [&](const wchar_t* cls, const std::wstring& text, DWORD childStyle, int x, int top, int w, int h, int id) {
        HWND c = CreateWindowExW(0, cls, text.c_str(), WS_CHILD | WS_VISIBLE | childStyle, x, top, w, h, hwnd_,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
        return c;
    };
    HDC dc = GetDC(hwnd_);
    const HGDIOBJ old = SelectObject(dc, font_);
    RECT measured{0, 0, inner, 0};
    DrawTextW(dc, contents_.text.c_str(), -1, &measured, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    std::vector<int> widths;
    for (const std::wstring& b : contents_.buttons) {
        SIZE size{};
        GetTextExtentPoint32W(dc, b.c_str(), static_cast<int>(b.size()), &size);
        widths.push_back(std::max(px(88), static_cast<int>(size.cx) + px(24)));
    }
    SelectObject(dc, old);
    ReleaseDC(hwnd_, dc);
    child(L"Static", contents_.text, SS_NOPREFIX, margin, y, inner, measured.bottom, 0);
    y += measured.bottom + px(12);
    if (!contents_.code.empty()) {
        codeRect_ = RECT{margin, y, margin + inner, y + px(64)};
        y = codeRect_.bottom + px(12);
    }
    if (!contents_.detail.empty()) {
        std::wstring lines;
        for (wchar_t c : contents_.detail) lines += c == L'\n' ? std::wstring(L"\r\n") : std::wstring(1, c);
        HWND edit = child(L"Edit", L"", WS_TABSTOP | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, margin, y, inner, px(150), 0);
        SendMessageW(edit, EM_SETLIMITTEXT, 0, 0);
        SetWindowTextW(edit, lines.c_str());
        stops_.push_back(edit);
        y += px(150) + px(12);
    }
    firstButton_ = stops_.size();
    const int buttonHeight = px(28);
    int x = width - margin;
    for (size_t i = 0; i < contents_.buttons.size(); ++i) {  // "no" at the right
        x -= widths[i];
        stops_.push_back(child(L"Button", contents_.buttons[i], WS_TABSTOP | (i == 0 ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON), x, y, widths[i], buttonHeight,
                               static_cast<int>(100 + i)));
        x -= px(8);
    }
    y += buttonHeight + margin;
    for (HWND s : stops_) SetWindowSubclass(s, ChildProc, 1, reinterpret_cast<DWORD_PTR>(this));

    RECT frame{0, 0, width, y};
    AdjustWindowRectExForDpi(&frame, style, FALSE, exStyle, dpi);
    const int w = frame.right - frame.left, h = frame.bottom - frame.top;
    // Seen, but the keyboard stays where it is: what is being typed must not answer.
    SetWindowPos(hwnd_, HWND_TOPMOST, (info.rcWork.left + info.rcWork.right - w) / 2, (info.rcWork.top + info.rcWork.bottom - h) / 2, w, h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    FLASHWINFO flash{sizeof(flash), hwnd_, FLASHW_TRAY, 3, 0};
    FlashWindowEx(&flash);
    shownAt_ = GetTickCount64();
    SetTimer(hwnd_, kTimerLife, contents_.lifeMs, nullptr);
#ifdef TERMINOUS_TEST_HOOKS
    if (!TestFolder().empty()) {
        if (contents_.code.empty()) TestWrite(L"question.txt", WideToUtf8(contents_.text + L"\n\n" + contents_.detail));
        else TestWrite(L"code.txt", contents_.code);
        SetTimer(hwnd_, kTimerTest, 100, nullptr);
    }
#endif
}

AgentBox::~AgentBox() {
    chosen_ = nullptr;
    if (hwnd_) DestroyWindow(hwnd_);
    if (font_) DeleteObject(font_);
    if (codeFont_) DeleteObject(codeFont_);
    SecureZeroMemory(contents_.code.data(), contents_.code.size());
}

void AgentBox::TestAnswer() {
#ifdef TERMINOUS_TEST_HOOKS
    const std::wstring file = TestFolder() + L"answer.txt";
    int button = -1;
    {
        std::ifstream in(file.c_str());
        if (!(in >> button)) return;
    }
    DeleteFileW(file.c_str());
    Answer(button);
#endif
}

void AgentBox::Choose(int button) {
    if (!chosen_) return;
    KillTimer(hwnd_, kTimerLife);
    KillTimer(hwnd_, kTimerTest);
    ShowWindow(hwnd_, SW_HIDE);
    const auto chosen = std::move(chosen_);
    chosen_ = nullptr;
    chosen(button);
}

void AgentBox::Answer(int button) {
    if (button == 0 || contents_.code.empty()) return Choose(button);
    SetWindowTextW(stops_[firstButton_ + static_cast<size_t>(button)], CopyPrivately(hwnd_, contents_.code) ? L"Copied" : L"Try Again");
}

// A button was pressed by the user, or by a program, which can only say no.
void AgentBox::Press(HWND child) {
    const auto at = std::find(stops_.begin() + static_cast<std::ptrdiff_t>(firstButton_), stops_.end(), child);
    if (at == stops_.end()) return;
    const int button = static_cast<int>(at - stops_.begin()) - static_cast<int>(firstButton_);
    if (button == 0 || (FromTheUser() && GetTickCount64() - shownAt_ >= kSettleMs)) Answer(button);
}

void AgentBox::MoveFocus(HWND from, bool back) {
    const auto at = std::find(stops_.begin(), stops_.end(), from);
    const size_t i = at == stops_.end() ? firstButton_ : static_cast<size_t>(at - stops_.begin());
    SetFocus(stops_[(i + (back ? stops_.size() - 1 : 1)) % stops_.size()]);
}

void AgentBox::Paint() {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd_, &ps);
    // To this window on the screen only, not into a picture that another program asks for (PrintWindow, WM_PRINT).
    if (!contents_.code.empty() && !InSendMessage()) {
        HBRUSH back = CreateSolidBrush(RGB(240, 244, 250));
        FillRect(dc, &codeRect_, back);
        DeleteObject(back);
        const HGDIOBJ old = SelectObject(dc, codeFont_);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(20, 40, 90));
        DrawTextA(dc, contents_.code.c_str(), static_cast<int>(contents_.code.size()), &codeRect_, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old);
    }
    EndPaint(hwnd_, &ps);
}

LRESULT CALLBACK AgentBox::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
    auto* self = reinterpret_cast<AgentBox*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) switch (msg) {
        case WM_PAINT:
            self->Paint();
            return 0;
        case WM_CTLCOLORSTATIC:
            SetBkColor(reinterpret_cast<HDC>(wParam), GetSysColor(COLOR_WINDOW));
            SetTextColor(reinterpret_cast<HDC>(wParam), GetSysColor(COLOR_WINDOWTEXT));
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
        case WM_ACTIVATE:
            if (LOWORD(wParam) != WA_INACTIVE && self->stops_.size() > self->firstButton_) {
                SetFocus(self->stops_[self->firstButton_]);  // "no"
                return 0;
            }
            break;
        case WM_TIMER:
            if (wParam == kTimerLife) self->Choose(0);
            else self->TestAnswer();
            return 0;
        case WM_CLOSE:
            self->Choose(0);
            return 0;
        case WM_COMMAND:  // what the buttons say was pressed counts for nothing: see ChildProc
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK AgentBox::ChildProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    auto* self = reinterpret_cast<AgentBox*>(data);
    switch (msg) {
        case WM_KEYDOWN:
            if (wParam == VK_TAB) self->MoveFocus(hwnd, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
            else if (wParam == VK_ESCAPE) self->Choose(0);
            else if ((wParam == VK_RETURN || wParam == VK_SPACE) && !(lParam & (1 << 30))) self->Press(hwnd);  // not one held down
            else break;
            return 0;
        case WM_LBUTTONDOWN:
            self->pressed_ = FromTheUser() ? hwnd : nullptr;
            break;
        case WM_LBUTTONUP: {
            const bool here = self->pressed_ == hwnd;
            self->pressed_ = nullptr;
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const LRESULT result = DefSubclassProc(hwnd, msg, wParam, lParam);
            if (here && PtInRect(&rc, POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)})) self->Press(hwnd);
            return result;
        }
        case BM_CLICK:  // from a program, or a screen reader; it can say no
            if (self->stops_.size() > self->firstButton_ && hwnd == self->stops_[self->firstButton_]) self->Choose(0);
            return 0;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

}  // namespace tn
