#include "SettingsDialog.h"

#include <commctrl.h>

#include <utility>

// Themed controls.
#pragma comment(lib, "comctl32.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace tn {

namespace {

enum : WORD { kIdList = 100, kIdUp, kIdDown, kIdAutoHide, kIdFocused, kIdPointer, kIdTerminal };

// Builds a dialog template in memory, which avoids a resource script in both build systems.
class TemplateBuilder {
public:
    TemplateBuilder(const wchar_t* title, short width, short height) {
        DLGTEMPLATE t{};
        t.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SHELLFONT;
        t.cx = width;
        t.cy = height;
        Append(&t, sizeof(t));
        Word(0);  // no menu
        Word(0);  // default dialog class
        Text(title);
        Word(9);
        Text(L"Segoe UI");
    }

    void Add(WORD cls, const wchar_t* text, WORD id, DWORD style, short x, short y, short w, short h) {
        while (data_.size() % 2) data_.push_back(0);  // items are DWORD aligned
        DLGITEMTEMPLATE t{};
        t.style = WS_CHILD | WS_VISIBLE | style;
        t.x = x;
        t.y = y;
        t.cx = w;
        t.cy = h;
        t.id = id;
        Append(&t, sizeof(t));
        Word(0xFFFF);
        Word(cls);
        Text(text);
        Word(0);  // no creation data
        ++reinterpret_cast<DLGTEMPLATE*>(data_.data())->cdit;
    }

    const DLGTEMPLATE* get() const { return reinterpret_cast<const DLGTEMPLATE*>(data_.data()); }

private:
    void Word(WORD w) { data_.push_back(w); }
    void Text(const wchar_t* s) {
        do Word(static_cast<WORD>(*s));
        while (*s++);
    }
    void Append(const void* p, size_t bytes) {
        const WORD* w = static_cast<const WORD*>(p);
        data_.insert(data_.end(), w, w + bytes / sizeof(WORD));
    }

    std::vector<WORD> data_;
};

constexpr WORD kButton = 0x0080, kStatic = 0x0082, kListBox = 0x0083;

}  // namespace

void SettingsDialog::Show(HMONITOR monitor, const BarSettings& initial,
                          std::function<std::wstring(size_t, const std::string&)> describe,
                          std::function<bool(HWND, const BarSettings&)> onSave) {
    if (!hwnd_) {
        values_ = initial;
        monitor_ = monitor;
        describe_ = std::move(describe);
        onSave_ = std::move(onSave);

        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&icc);

        TemplateBuilder t(L"Termi-nous Settings", 260, 226);
        t.Add(kStatic, L"Tab &order:", 0xFFFF, SS_LEFT, 10, 8, 180, 9);
        t.Add(kListBox, L"", kIdList, WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 10, 19,
              178, 92);
        t.Add(kButton, L"Move &Up", kIdUp, WS_TABSTOP | BS_PUSHBUTTON, 196, 19, 54, 15);
        t.Add(kButton, L"Move &Down", kIdDown, WS_TABSTOP | BS_PUSHBUTTON, 196, 38, 54, 15);
        t.Add(kButton, L"&Auto-hide (slide the tabs and terminal up when not in use)", kIdAutoHide,
              WS_TABSTOP | BS_AUTOCHECKBOX, 10, 118, 240, 11);
        t.Add(kButton, L"Show on", 0xFFFF, BS_GROUPBOX, 10, 135, 240, 56);
        t.Add(kButton, L"The monitor with the &focused window", kIdFocused, WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 18, 147, 220, 11);
        t.Add(kButton, L"The monitor with the mouse &pointer", kIdPointer, BS_AUTORADIOBUTTON, 18, 161, 220, 11);
        t.Add(kButton, L"&The monitor Termi-nous is on now", kIdTerminal, BS_AUTORADIOBUTTON, 18, 175, 220, 11);
        t.Add(kButton, L"Save", IDOK, WS_TABSTOP | WS_GROUP | BS_DEFPUSHBUTTON, 138, 202, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 196, 202, 54, 15);
        CreateDialogIndirectParamW(GetModuleHandleW(nullptr), t.get(), nullptr, DialogProc,
                                   reinterpret_cast<LPARAM>(this));
        if (!hwnd_) return;
    }
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
}

void SettingsDialog::Close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

INT_PTR CALLBACK SettingsDialog::DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_INITDIALOG) {
        reinterpret_cast<SettingsDialog*>(lParam)->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
    }
    auto* self = reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    return self ? self->OnMessage(msg, wParam) : FALSE;
}

INT_PTR SettingsDialog::OnMessage(UINT msg, WPARAM wParam) {
    switch (msg) {
        case WM_INITDIALOG: {
            FillList(0);
            CheckDlgButton(hwnd_, kIdAutoHide, values_.autoHide ? BST_CHECKED : BST_UNCHECKED);
            WORD radio = values_.monitor == BarMonitor::Pointer    ? kIdPointer
                         : values_.monitor == BarMonitor::Terminal ? kIdTerminal
                                                                   : kIdFocused;
            CheckRadioButton(hwnd_, kIdFocused, kIdTerminal, radio);
            MONITORINFO mi{sizeof(mi)};
            RECT rc{};
            if (GetMonitorInfoW(monitor_, &mi) && GetWindowRect(hwnd_, &rc)) {
                // The terminal panel is topmost, so the dialog has to be as well.
                SetWindowPos(hwnd_, HWND_TOPMOST, (mi.rcWork.left + mi.rcWork.right - (rc.right - rc.left)) / 2,
                             (mi.rcWork.top + mi.rcWork.bottom - (rc.bottom - rc.top)) / 2, 0, 0,
                             SWP_NOSIZE | SWP_NOACTIVATE);
            }
            return TRUE;
        }
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case kIdList:
                    if (HIWORD(wParam) == LBN_SELCHANGE) UpdateButtons();
                    return TRUE;
                case kIdUp: Move(-1); return TRUE;
                case kIdDown: Move(1); return TRUE;
                case IDOK:
                    values_.autoHide = IsDlgButtonChecked(hwnd_, kIdAutoHide) == BST_CHECKED;
                    values_.monitor = IsDlgButtonChecked(hwnd_, kIdPointer)    ? BarMonitor::Pointer
                                      : IsDlgButtonChecked(hwnd_, kIdTerminal) ? BarMonitor::Terminal
                                                                               : BarMonitor::Focused;
                    if (!onSave_ || onSave_(hwnd_, values_)) Close();
                    return TRUE;
                case IDCANCEL: Close(); return TRUE;
            }
            break;
        case WM_CLOSE: Close(); return TRUE;
        case WM_NCDESTROY: hwnd_ = nullptr; return FALSE;
    }
    return FALSE;
}

void SettingsDialog::FillList(int selected) {
    HWND list = GetDlgItem(hwnd_, kIdList);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < values_.order.size(); ++i) {
        std::wstring text = describe_(i, values_.order[i]);
        SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
    }
    SendMessageW(list, LB_SETCURSEL, static_cast<WPARAM>(selected), 0);
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    UpdateButtons();
}

void SettingsDialog::Move(int delta) {
    int from = static_cast<int>(SendDlgItemMessageW(hwnd_, kIdList, LB_GETCURSEL, 0, 0));
    int to = from + delta;
    if (from < 0 || to < 0 || to >= static_cast<int>(values_.order.size())) return;
    std::swap(values_.order[static_cast<size_t>(from)], values_.order[static_cast<size_t>(to)]);
    FillList(to);
}

void SettingsDialog::UpdateButtons() {
    int sel = static_cast<int>(SendDlgItemMessageW(hwnd_, kIdList, LB_GETCURSEL, 0, 0));
    // A disabled button must not keep the keyboard focus.
    auto enable = [&](int id, bool on) {
        HWND button = GetDlgItem(hwnd_, id);
        if (!on && GetFocus() == button) SetFocus(GetDlgItem(hwnd_, kIdList));
        EnableWindow(button, on);
    };
    enable(kIdUp, sel > 0);
    enable(kIdDown, sel >= 0 && sel + 1 < static_cast<int>(values_.order.size()));
}

}  // namespace tn
