#include "SettingsDialog.h"

#include <commctrl.h>
#include <commdlg.h>
#include <uxtheme.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "Utf.h"

// Themed controls.
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace tn {

namespace {

enum : WORD {
    kIdTabs = 90,
    kIdList = 100, kIdUp, kIdDown, kIdAutoHide, kIdFocused, kIdPointer, kIdTerminal,
    kIdHosts = 120, kIdAdd, kIdEdit, kIdRemove,
    kIdName = 140, kIdSsh, kIdTelnet, kIdHost, kIdPort, kIdUserLabel, kIdUser, kIdKeyLabel, kIdKey, kIdBrowse, kIdNote,
};

constexpr const wchar_t* kButton = L"Button";
constexpr const wchar_t* kEditBox = L"Edit";
constexpr const wchar_t* kStatic = L"Static";
constexpr const wchar_t* kListBox = L"ListBox";
constexpr WORD kNoId = 0xFFFF;

// Builds a dialog template in memory, which avoids a resource script in both build systems.
class TemplateBuilder {
public:
    TemplateBuilder(const wchar_t* title, DWORD style, short x, short y, short width, short height, DWORD exStyle = 0) {
        DLGTEMPLATE t{};
        t.style = style | DS_SHELLFONT;
        t.dwExtendedStyle = exStyle;
        t.x = x;
        t.y = y;
        t.cx = width;
        t.cy = height;
        Append(&t, sizeof(t));
        Word(0);  // no menu
        Word(0);  // default dialog class
        Text(title);
        Word(9);
        Text(L"Segoe UI");
    }

    void Add(const wchar_t* cls, const wchar_t* text, WORD id, DWORD style, short x, short y, short w, short h,
             DWORD exStyle = 0) {
        while (data_.size() % 2) data_.push_back(0);  // items are DWORD aligned
        DLGITEMTEMPLATE t{};
        t.style = WS_CHILD | WS_VISIBLE | style;
        t.dwExtendedStyle = exStyle;
        t.x = x;
        t.y = y;
        t.cx = w;
        t.cy = h;
        t.id = id;
        Append(&t, sizeof(t));
        Text(cls);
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

std::string GetText(HWND hwnd, int id) {
    HWND control = GetDlgItem(hwnd, id);
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(control)) + 1, L'\0');
    text.resize(static_cast<size_t>(GetWindowTextW(control, text.data(), static_cast<int>(text.size()))));
    size_t first = text.find_first_not_of(L" \t"), last = text.find_last_not_of(L" \t");
    return first == std::wstring::npos ? std::string() : WideToUtf8(text.substr(first, last - first + 1));
}

void SetText(HWND hwnd, int id, const std::string& text) { SetDlgItemTextW(hwnd, id, Utf8ToWide(text).c_str()); }

// The modal dialog for one host.
struct HostEditor {
    Host host;
    const std::vector<Host>* all = nullptr;
    int index = -1;  // the host's position in `all`, or -1 when adding
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Host" : L"Edit Host",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 232, 164);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 48, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 62, 10, 160, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Type:", kNoId, SS_LEFT, 10, 30, 48, 9);
        t.Add(kButton, L"&SSH", kIdSsh, WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 62, 29, 50, 11);
        t.Add(kButton, L"&Telnet", kIdTelnet, BS_AUTORADIOBUTTON, 116, 29, 60, 11);
        t.Add(kStatic, L"&Host:", kNoId, SS_LEFT | WS_GROUP, 10, 48, 48, 9);
        t.Add(kEditBox, L"", kIdHost, WS_TABSTOP | ES_AUTOHSCROLL, 62, 46, 100, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 170, 48, 20, 9);
        t.Add(kEditBox, L"", kIdPort, WS_TABSTOP | ES_NUMBER, 192, 46, 30, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&User:", kIdUserLabel, SS_LEFT, 10, 66, 48, 9);
        t.Add(kEditBox, L"", kIdUser, WS_TABSTOP | ES_AUTOHSCROLL, 62, 64, 160, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Key file:", kIdKeyLabel, SS_LEFT, 10, 84, 48, 9);
        t.Add(kEditBox, L"", kIdKey, WS_TABSTOP | ES_AUTOHSCROLL, 62, 82, 116, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Browse...", kIdBrowse, WS_TABSTOP | BS_PUSHBUTTON, 182, 81, 40, 15);
        t.Add(kStatic, L"", kIdNote, SS_LEFT, 10, 104, 212, 30);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 141, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 141, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, Proc,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            reinterpret_cast<HostEditor*>(lParam)->hwnd = hwnd;
            reinterpret_cast<HostEditor*>(lParam)->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<HostEditor*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdSsh:
            case kIdTelnet: self->OnProtocol(); return TRUE;
            case kIdBrowse: self->OnBrowse(); return TRUE;
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    void OnInit() {
        const HWND owner = GetParent(hwnd);
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);  // like its owner
        RECT a{}, b{};
        if (owner && GetWindowRect(owner, &a) && GetWindowRect(hwnd, &b)) {
            SetWindowPos(hwnd, nullptr, (a.left + a.right - (b.right - b.left)) / 2,
                         (a.top + a.bottom - (b.bottom - b.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        SendDlgItemMessageW(hwnd, kIdPort, EM_LIMITTEXT, 5, 0);
        SetText(hwnd, kIdName, host.name);
        SetText(hwnd, kIdHost, host.host);
        SetText(hwnd, kIdPort, std::to_string(host.port));
        SetText(hwnd, kIdUser, host.user);
        SetText(hwnd, kIdKey, host.identityFile);
        CheckRadioButton(hwnd, kIdSsh, kIdTelnet, host.protocol == HostProtocol::Ssh ? kIdSsh : kIdTelnet);
        OnProtocol();
    }

    HostProtocol Protocol() const {
        return IsDlgButtonChecked(hwnd, kIdTelnet) == BST_CHECKED ? HostProtocol::Telnet : HostProtocol::Ssh;
    }

    void OnProtocol() {
        const bool ssh = Protocol() == HostProtocol::Ssh;
        for (int id : {kIdUserLabel, kIdUser, kIdKeyLabel, kIdKey, kIdBrowse}) EnableWindow(GetDlgItem(hwnd, id), ssh);
        SetDlgItemTextW(hwnd, kIdNote,
                        ssh ? L"User and key file are optional. SSH asks for a password when it needs one; "
                              L"passwords are not stored."
                            : L"Telnet is not encrypted: anyone on the network path can read what you send, "
                              L"including passwords.");
        // Move between the usual ports, but leave one the user has chosen.
        const std::string port = GetText(hwnd, kIdPort);
        if (port.empty() || port == std::to_string(DefaultPort(ssh ? HostProtocol::Telnet : HostProtocol::Ssh)))
            SetText(hwnd, kIdPort, std::to_string(DefaultPort(Protocol())));
    }

    void OnBrowse() {
        std::wstring path(32768, L'\0');
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = L"All files\0*.*\0";
        ofn.lpstrFile = path.data();
        ofn.nMaxFile = static_cast<DWORD>(path.size());
        ofn.lpstrTitle = L"Choose a private key";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) SetDlgItemTextW(hwnd, kIdKey, path.c_str());
    }

    void OnOk() {
        Host h;
        h.protocol = Protocol();
        h.name = GetText(hwnd, kIdName);
        h.host = GetText(hwnd, kIdHost);
        h.port = std::atoi(GetText(hwnd, kIdPort).c_str());
        if (h.protocol == HostProtocol::Ssh) {
            h.user = GetText(hwnd, kIdUser);
            h.identityFile = GetText(hwnd, kIdKey);
        }
        if (h.name.empty()) h.name = h.host;
        std::string error = h.host.empty() ? "Enter the host's name or IP address." : ValidateHost(h);
        for (size_t i = 0; error.empty() && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].protocol == h.protocol && (*all)[i].name == h.name)
                error = "There is already a host called \"" + h.name + "\" of this type.";
        }
        if (!error.empty()) {
            MessageBoxW(hwnd, Utf8ToWide(error).c_str(), L"Termi-nous", MB_ICONWARNING);
            return;
        }
        host = h;
        EndDialog(hwnd, IDOK);
    }
};

}  // namespace

void SettingsDialog::Show(HMONITOR monitor, Page page, const DialogSettings& initial,
                          std::function<std::wstring(size_t, const std::string&)> describe,
                          std::function<bool(HWND, const DialogSettings&)> onSave) {
    if (!hwnd_) {
        values_ = initial;
        monitor_ = monitor;
        firstPage_ = page;
        describe_ = std::move(describe);
        onSave_ = std::move(onSave);

        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&icc);

        TemplateBuilder t(L"Termi-nous Settings", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 290, 250);
        t.Add(WC_TABCONTROLW, L"", kIdTabs, WS_TABSTOP | WS_CLIPSIBLINGS, 7, 7, 276, 214);
        t.Add(kButton, L"Save", IDOK, WS_TABSTOP | WS_GROUP | BS_DEFPUSHBUTTON, 171, 228, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 229, 228, 54, 15);
        CreateDialogIndirectParamW(GetModuleHandleW(nullptr), t.get(), nullptr, DialogProc,
                                   reinterpret_cast<LPARAM>(this));
        if (!hwnd_) return;
    } else {
        ShowPage(page);
    }
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
}

void SettingsDialog::Close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

// Serves the dialog and its pages, which pass their notifications to it.
INT_PTR CALLBACK SettingsDialog::DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_INITDIALOG) SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
    auto* self = reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    return self ? self->OnMessage(hwnd, msg, wParam, lParam) : FALSE;
}

INT_PTR SettingsDialog::OnMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const bool main = (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD) == 0;
    switch (msg) {
        case WM_INITDIALOG:
            if (main) {
                hwnd_ = hwnd;
                OnInit();
            } else {
                EnableThemeDialogTexture(hwnd, ETDT_ENABLETAB);
            }
            return main;
        case WM_COMMAND:
            OnCommand(LOWORD(wParam), HIWORD(wParam));
            return TRUE;
        case WM_NOTIFY: {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom == kIdTabs && n->code == TCN_SELCHANGE) {
                ShowPage(static_cast<int>(SendMessageW(n->hwndFrom, TCM_GETCURSEL, 0, 0)));
            } else if (n->idFrom == kIdHosts) {
                if (n->code == LVN_ITEMCHANGED) UpdateButtons();
                else if (n->code == NM_DBLCLK && SelectedHost() >= 0) EditHost(SelectedHost());
                else if (n->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE)
                    RemoveHost();
            }
            return FALSE;
        }
        case WM_CLOSE:
            if (main) Close();
            return TRUE;
        case WM_NCDESTROY:
            if (main) {
                hwnd_ = nullptr;
                for (HWND& page : pages_) page = nullptr;
            }
            return FALSE;
    }
    return FALSE;
}

void SettingsDialog::OnInit() {
    HWND tabs = GetDlgItem(hwnd_, kIdTabs);
    const wchar_t* titles[] = {L"General", L"Hosts"};
    for (int i = 0; i < kPageCount; ++i) {
        TCITEMW item{};
        item.mask = TCIF_TEXT;
        item.pszText = const_cast<wchar_t*>(titles[i]);
        SendMessageW(tabs, TCM_INSERTITEMW, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&item));
    }

    const DWORD pageStyle = WS_CHILD | DS_CONTROL;
    TemplateBuilder general(L"", pageStyle, 10, 24, 270, 194, WS_EX_CONTROLPARENT);
    general.Add(kStatic, L"Tab &order:", kNoId, SS_LEFT, 8, 6, 180, 9);
    general.Add(kListBox, L"", kIdList, WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 8, 17,
                190, 92);
    general.Add(kButton, L"Move &Up", kIdUp, WS_TABSTOP | BS_PUSHBUTTON, 206, 17, 56, 15);
    general.Add(kButton, L"Move &Down", kIdDown, WS_TABSTOP | BS_PUSHBUTTON, 206, 36, 56, 15);
    general.Add(kButton, L"&Auto-hide (slide the tabs and terminal up when not in use)", kIdAutoHide,
                WS_TABSTOP | BS_AUTOCHECKBOX, 8, 116, 250, 11);
    general.Add(kButton, L"Show on", kNoId, BS_GROUPBOX, 8, 133, 254, 56);
    general.Add(kButton, L"The monitor with the &focused window", kIdFocused,
                WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 16, 145, 230, 11);
    general.Add(kButton, L"The monitor with the mouse &pointer", kIdPointer, BS_AUTORADIOBUTTON, 16, 159, 230, 11);
    general.Add(kButton, L"&The monitor Termi-nous is on now", kIdTerminal, BS_AUTORADIOBUTTON, 16, 173, 230, 11);

    TemplateBuilder hosts(L"", pageStyle, 10, 24, 270, 194, WS_EX_CONTROLPARENT);
    hosts.Add(kStatic, L"SSH and telnet &hosts:", kNoId, SS_LEFT, 8, 6, 180, 9);
    hosts.Add(WC_LISTVIEWW, L"", kIdHosts,
              WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 17, 190, 150);
    hosts.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 206, 17, 56, 15);
    hosts.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 206, 36, 56, 15);
    hosts.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 206, 55, 56, 15);
    hosts.Add(kStatic, L"Hosts in ~/.ssh/config are listed under SSH automatically.", kNoId, SS_LEFT, 8, 174, 250, 9);

    const DLGTEMPLATE* templates[] = {general.get(), hosts.get()};
    for (int i = 0; i < kPageCount; ++i) {
        pages_[i] = CreateDialogIndirectParamW(GetModuleHandleW(nullptr), templates[i], hwnd_, DialogProc,
                                               reinterpret_cast<LPARAM>(this));
        SetWindowPos(pages_[i], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);  // above the tab control
    }

    CheckDlgButton(pages_[kGeneral], kIdAutoHide, values_.autoHide ? BST_CHECKED : BST_UNCHECKED);
    WORD radio = values_.monitor == BarMonitor::Pointer    ? kIdPointer
                 : values_.monitor == BarMonitor::Terminal ? kIdTerminal
                                                           : kIdFocused;
    CheckRadioButton(pages_[kGeneral], kIdFocused, kIdTerminal, radio);
    FillOrder(0);

    HWND list = Item(kIdHosts);
    SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    RECT rc{};
    GetClientRect(list, &rc);
    const int width = rc.right - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(hwnd_));
    const wchar_t* columns[] = {L"Name", L"Type", L"Address"};
    const int percent[] = {36, 18, 46};
    for (int i = 0; i < 3; ++i) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.cx = width * percent[i] / 100;
        c.pszText = const_cast<wchar_t*>(columns[i]);
        SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&c));
    }
    FillHosts(0);
    ShowPage(firstPage_);

    MONITORINFO mi{sizeof(mi)};
    RECT w{};
    if (GetMonitorInfoW(monitor_, &mi) && GetWindowRect(hwnd_, &w)) {
        // The terminal panel is topmost, so the dialog has to be as well.
        SetWindowPos(hwnd_, HWND_TOPMOST, (mi.rcWork.left + mi.rcWork.right - (w.right - w.left)) / 2,
                     (mi.rcWork.top + mi.rcWork.bottom - (w.bottom - w.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void SettingsDialog::OnCommand(WORD id, WORD code) {
    switch (id) {
        case kIdList:
            if (code == LBN_SELCHANGE) UpdateButtons();
            break;
        case kIdUp: MoveSection(-1); break;
        case kIdDown: MoveSection(1); break;
        case kIdAdd: EditHost(-1); break;
        case kIdEdit:
            if (SelectedHost() >= 0) EditHost(SelectedHost());
            break;
        case kIdRemove: RemoveHost(); break;
        case IDOK:
            values_.autoHide = IsDlgButtonChecked(pages_[kGeneral], kIdAutoHide) == BST_CHECKED;
            values_.monitor = IsDlgButtonChecked(pages_[kGeneral], kIdPointer)    ? BarMonitor::Pointer
                              : IsDlgButtonChecked(pages_[kGeneral], kIdTerminal) ? BarMonitor::Terminal
                                                                                  : BarMonitor::Focused;
            if (!onSave_ || onSave_(hwnd_, values_)) Close();
            break;
        case IDCANCEL: Close(); break;
    }
}

HWND SettingsDialog::Item(int id) const {
    for (HWND page : pages_)
        if (HWND control = GetDlgItem(page, id)) return control;
    return nullptr;
}

void SettingsDialog::ShowPage(int page) {
    SendDlgItemMessageW(hwnd_, kIdTabs, TCM_SETCURSEL, static_cast<WPARAM>(page), 0);
    for (int i = 0; i < kPageCount; ++i) ShowWindow(pages_[i], i == page ? SW_SHOW : SW_HIDE);
}

void SettingsDialog::FillOrder(int selected) {
    HWND list = Item(kIdList);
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

void SettingsDialog::MoveSection(int delta) {
    int from = static_cast<int>(SendMessageW(Item(kIdList), LB_GETCURSEL, 0, 0));
    int to = from + delta;
    if (from < 0 || to < 0 || to >= static_cast<int>(values_.order.size())) return;
    std::swap(values_.order[static_cast<size_t>(from)], values_.order[static_cast<size_t>(to)]);
    FillOrder(to);
}

void SettingsDialog::FillHosts(int selected) {
    HWND list = Item(kIdHosts);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < values_.hosts.size(); ++i) {
        const Host& h = values_.hosts[i];
        std::string address = (h.user.empty() ? "" : h.user + "@") + h.host;
        if (h.port != DefaultPort(h.protocol)) address += " port " + std::to_string(h.port);
        const std::wstring cells[] = {Utf8ToWide(h.name), h.protocol == HostProtocol::Ssh ? L"SSH" : L"Telnet",
                                      Utf8ToWide(address)};
        for (int c = 0; c < 3; ++c) {
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = static_cast<int>(i);
            item.iSubItem = c;
            item.pszText = const_cast<wchar_t*>(cells[c].c_str());
            SendMessageW(list, c == 0 ? LVM_INSERTITEMW : LVM_SETITEMW, 0, reinterpret_cast<LPARAM>(&item));
        }
    }
    if (!values_.hosts.empty()) {
        LVITEMW item{};
        item.stateMask = item.state = LVIS_SELECTED | LVIS_FOCUSED;
        selected = std::clamp(selected, 0, static_cast<int>(values_.hosts.size()) - 1);
        SendMessageW(list, LVM_SETITEMSTATE, static_cast<WPARAM>(selected), reinterpret_cast<LPARAM>(&item));
        SendMessageW(list, LVM_ENSUREVISIBLE, static_cast<WPARAM>(selected), FALSE);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    UpdateButtons();
}

int SettingsDialog::SelectedHost() const {
    return static_cast<int>(SendMessageW(Item(kIdHosts), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
}

void SettingsDialog::EditHost(int index) {
    if (index >= static_cast<int>(values_.hosts.size())) return;
    HostEditor editor;
    editor.all = &values_.hosts;
    editor.index = index;
    if (index >= 0) editor.host = values_.hosts[static_cast<size_t>(index)];
    if (!editor.Run(hwnd_) || !hwnd_) return;
    if (index >= 0) {
        values_.hosts[static_cast<size_t>(index)] = editor.host;
    } else {
        values_.hosts.push_back(editor.host);
        index = static_cast<int>(values_.hosts.size()) - 1;
    }
    FillHosts(index);
}

void SettingsDialog::RemoveHost() {
    const int index = SelectedHost();
    if (index < 0 || index >= static_cast<int>(values_.hosts.size())) return;
    values_.hosts.erase(values_.hosts.begin() + index);
    FillHosts(index);
}

void SettingsDialog::UpdateButtons() {
    const int section = static_cast<int>(SendMessageW(Item(kIdList), LB_GETCURSEL, 0, 0));
    const bool host = SelectedHost() >= 0;
    // A disabled button must not keep the keyboard focus.
    auto enable = [&](int id, int fallback, bool on) {
        HWND button = Item(id);
        if (!on && GetFocus() == button) SetFocus(Item(fallback));
        EnableWindow(button, on);
    };
    enable(kIdUp, kIdList, section > 0);
    enable(kIdDown, kIdList, section >= 0 && section + 1 < static_cast<int>(values_.order.size()));
    enable(kIdEdit, kIdHosts, host);
    enable(kIdRemove, kIdHosts, host);
}

}  // namespace tn
