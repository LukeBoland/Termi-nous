// The Telnet Hosts window: the saved hosts, and the box for editing one.
#include "TelnetDialog.h"

#include "DialogKit.h"

#include <cstdlib>

#include "Timezone.h"
#include "Utf.h"
#include "GuardedProc.h"

namespace tn {

namespace {

enum : WORD {
    kIdName = 140, kIdHost, kIdPort, kIdProduction, kIdTimezone,
    kIdList = 300, kIdAdd, kIdEdit, kIdRemove,
};

// The modal dialog for one host.
struct HostEditor {
    TelnetHost host;
    const std::vector<TelnetHost>* all = nullptr;
    int index = -1;  // the host's position in `all`, or -1 when adding
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Telnet Host" : L"Edit Telnet Host",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 232, 142);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 48, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 62, 10, 160, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Host:", kNoId, SS_LEFT, 10, 30, 48, 9);
        t.Add(kEditBox, L"", kIdHost, WS_TABSTOP | ES_AUTOHSCROLL, 62, 28, 100, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 170, 30, 20, 9);
        t.Add(kEditBox, L"", kIdPort, WS_TABSTOP | ES_NUMBER, 192, 28, 30, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Time&zone:", kNoId, SS_LEFT, 10, 48, 48, 9);
        t.Add(kComboBox, L"", kIdTimezone, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 62, 46, 160, 120);
        t.Add(kButton, L"P&roduction system (show warning banner)", kIdProduction, WS_TABSTOP | BS_AUTOCHECKBOX,
              10, 66, 212, 11);
        t.Add(kStatic,
              L"Telnet is not encrypted: anyone on the network path can read what you send, including passwords.",
              kNoId, SS_LEFT, 10, 84, 212, 26);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 120, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 120, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>,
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
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SendDlgItemMessageW(hwnd, kIdPort, EM_LIMITTEXT, 5, 0);
        SetText(hwnd, kIdName, host.name);
        SetText(hwnd, kIdHost, host.host);
        SetText(hwnd, kIdPort, std::to_string(host.port));
        CheckDlgButton(hwnd, kIdProduction, host.production ? BST_CHECKED : BST_UNCHECKED);
        for (const std::string& tz : CommonTimezones())
            SendDlgItemMessageW(hwnd, kIdTimezone, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(tz).c_str()));
        SetText(hwnd, kIdTimezone, host.timezone);
        EnableComboFilter(GetDlgItem(hwnd, kIdTimezone));
    }

    void OnOk() {
        TelnetHost h;
        h.name = GetText(hwnd, kIdName);
        h.host = GetText(hwnd, kIdHost);
        h.port = std::atoi(GetText(hwnd, kIdPort).c_str());
        h.production = IsDlgButtonChecked(hwnd, kIdProduction) == BST_CHECKED;
        h.timezone = GetText(hwnd, kIdTimezone);
        if (h.name.empty()) h.name = h.host;
        std::string error = ValidateTelnetHost(h);
        if (error.empty()) error = TypedTimezoneError(h.timezone);
        for (size_t i = 0; error.empty() && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].name == h.name)
                error = "There is already a telnet host called \"" + h.name + "\".";
        }
        if (!error.empty()) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Each host"});
            return;
        }
        host = h;
        EndDialog(hwnd, IDOK);
    }
};

// The list of hosts.
struct ListDialog {
    std::vector<TelnetHost> hosts;
    HWND hwnd = nullptr;
    int startEditing = -2;  // -1 adds one at once

    static constexpr UINT kMsgStart = WM_APP + 1;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<ListDialog*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<ListDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom != kIdList) return FALSE;
            if (n->code == LVN_ITEMCHANGED) self->UpdateButtons();
            else if (n->code == NM_DBLCLK && self->Selected() >= 0) self->Edit(self->Selected());
            else if (n->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE) self->Remove();
            return TRUE;
        }
        if (msg == kMsgStart) {
            self->Edit(self->startEditing);
            return TRUE;
        }
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdAdd: self->Edit(-1); return TRUE;
            case kIdEdit:
                if (self->Selected() >= 0) self->Edit(self->Selected());
                return TRUE;
            case kIdRemove: self->Remove(); return TRUE;
            case IDOK: EndDialog(hwnd, IDOK); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    HWND List() const { return GetDlgItem(hwnd, kIdList); }
    int Selected() const {
        return static_cast<int>(SendMessageW(List(), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    }
    void OnInit() {
        CenterOnOwner(hwnd);
        SetColumns(List(), {{L"Name", 45}, {L"Address", 55}});
        Fill(0);
        if (startEditing != -2) PostMessageW(hwnd, kMsgStart, 0, 0);
    }
    void Fill(int selected) {
        HWND list = List();
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < hosts.size(); ++i) {
            const TelnetHost& h = hosts[i];
            std::string address = h.host;
            if (h.port != 23) address += " port " + std::to_string(h.port);
            SetRow(list, static_cast<int>(i), {Utf8ToWide(h.name), Utf8ToWide(address)});
        }
        SelectRow(list, selected, static_cast<int>(hosts.size()));
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        UpdateButtons();
    }
    void UpdateButtons() {
        const bool any = Selected() >= 0;
        EnableWindow(GetDlgItem(hwnd, kIdEdit), any);
        EnableWindow(GetDlgItem(hwnd, kIdRemove), any);
    }
    void Edit(int index) {
        if (index >= static_cast<int>(hosts.size())) return;
        HostEditor editor;
        editor.all = &hosts;
        editor.index = index;
        if (index >= 0) editor.host = hosts[static_cast<size_t>(index)];
        if (!editor.Run(hwnd)) return;
        if (index >= 0) {
            hosts[static_cast<size_t>(index)] = editor.host;
        } else {
            hosts.push_back(editor.host);
            index = static_cast<int>(hosts.size()) - 1;
        }
        Fill(index);
    }
    void Remove() {
        const int index = Selected();
        if (index < 0 || index >= static_cast<int>(hosts.size())) return;
        hosts.erase(hosts.begin() + index);
        Fill(index);
    }
};

}  // namespace

bool EditTelnetHosts(HWND owner, std::vector<TelnetHost>& hosts, bool addOne) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    ListDialog d;
    d.hosts = hosts;
    d.startEditing = addOne ? -1 : -2;
    TemplateBuilder t(L"Telnet Hosts", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 270, 196);
    t.Add(kStatic, L"Saved telnet &hosts:", kNoId, SS_LEFT, 8, 8, 180, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 19, 190, 150);
    t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 206, 19, 56, 15);
    t.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 206, 38, 56, 15);
    t.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 206, 57, 56, 15);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 150, 176, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 208, 176, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<ListDialog::Proc>,
                                reinterpret_cast<LPARAM>(&d)) != IDOK)
        return false;
    hosts = d.hosts;
    return true;
}

}  // namespace tn
