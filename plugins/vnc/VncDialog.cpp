// The VNC Hosts window, the box for editing one, the box asking for a computer, and the password box.
#include "VncDialog.h"

#include "DialogKit.h"
#include "../PluginKit.h"

#include <cstdlib>

#include "SecretVault.h"
#include "Timezone.h"
#include "Utf.h"
#include "GuardedProc.h"

namespace tn {

namespace {

enum : WORD {
    kIdName = 140, kIdHost, kIdPort, kIdViewOnly, kIdAddress, kIdPassword, kIdRemember, kIdPrompt, kIdPasswordFrom, kIdChoosePassword,
    kIdProduction, kIdTimezone,
    kIdList = 300, kIdAdd, kIdEdit, kIdRemove,
};

// The modal dialog for one host.
struct HostEditor {
    VncHost host;
    const std::vector<VncHost>* all = nullptr;
    int index = -1;  // the host's position in `all`, or -1 when adding
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add VNC Host" : L"Edit VNC Host",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 240, 190);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 52, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 66, 10, 164, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Computer:", kNoId, SS_LEFT, 10, 30, 52, 9);
        t.Add(kEditBox, L"", kIdHost, WS_TABSTOP | ES_AUTOHSCROLL, 66, 28, 104, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 176, 30, 20, 9);
        t.Add(kEditBox, L"", kIdPort, WS_TABSTOP | ES_NUMBER, 198, 28, 32, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Display :1 is port 5901, :2 is 5902, and so on.", kNoId, SS_LEFT, 66, 44, 164, 9);
        t.Add(kButton, L"&View only (no keyboard or mouse)", kIdViewOnly, WS_TABSTOP | BS_AUTOCHECKBOX, 66, 60, 164, 11);
        t.Add(kStatic, L"Pass&word from:", kNoId, SS_LEFT, 10, 80, 54, 9);
        t.Add(kComboBox, L"", kIdPasswordFrom, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 66, 78, 144, 120);
        t.Add(kButton, L"...", kIdChoosePassword, WS_TABSTOP | BS_PUSHBUTTON, 212, 78, 18, 13);
        t.Add(kStatic, L"A saved password: the Secret Vault's, Credential Manager's or a password manager's (... "
                       L"chooses one). Empty: asked for, and remembered if you choose.", kNoId, SS_LEFT, 66, 94, 164, 26);
        t.Add(kStatic, L"Time&zone:", kNoId, SS_LEFT, 10, 126, 52, 9);
        t.Add(kComboBox, L"", kIdTimezone, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 66, 124, 164, 120);
        t.Add(kButton, L"P&roduction system (show warning banner)", kIdProduction, WS_TABSTOP | BS_AUTOCHECKBOX,
              66, 144, 164, 11);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 118, 167, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 176, 167, 54, 15);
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
            case kIdChoosePassword: {
                std::string ref = GetText(hwnd, kIdPasswordFrom);
                if (plugin::ChooseSavedPassword(hwnd, ref)) SetText(hwnd, kIdPasswordFrom, ref);
                return TRUE;
            }
        }
        return FALSE;
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SendDlgItemMessageW(hwnd, kIdPort, EM_LIMITTEXT, 5, 0);
        SetText(hwnd, kIdName, host.name);
        SetText(hwnd, kIdHost, host.host);
        SetText(hwnd, kIdPort, std::to_string(host.port));
        CheckDlgButton(hwnd, kIdViewOnly, host.viewOnly ? BST_CHECKED : BST_UNCHECKED);
        for (const std::string& ref : ListCredentialRefs())
            SendDlgItemMessageW(hwnd, kIdPasswordFrom, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(ref).c_str()));
        SetText(hwnd, kIdPasswordFrom, host.passwordFrom);
        EnableComboFilter(GetDlgItem(hwnd, kIdPasswordFrom));
        CheckDlgButton(hwnd, kIdProduction, host.production ? BST_CHECKED : BST_UNCHECKED);
        for (const std::string& tz : CommonTimezones())
            SendDlgItemMessageW(hwnd, kIdTimezone, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(tz).c_str()));
        SetText(hwnd, kIdTimezone, host.timezone);
        EnableComboFilter(GetDlgItem(hwnd, kIdTimezone));
    }

    void OnOk() {
        VncHost h;
        h.name = GetText(hwnd, kIdName);
        h.host = GetText(hwnd, kIdHost);
        h.port = std::atoi(GetText(hwnd, kIdPort).c_str());
        h.viewOnly = IsDlgButtonChecked(hwnd, kIdViewOnly) == BST_CHECKED;
        h.passwordFrom = GetText(hwnd, kIdPasswordFrom);
        h.production = IsDlgButtonChecked(hwnd, kIdProduction) == BST_CHECKED;
        h.timezone = GetText(hwnd, kIdTimezone);
        if (h.name.empty()) h.name = h.host;
        std::string error = ValidateVncHost(h);
        if (error.empty()) error = TypedTimezoneError(h.timezone);
        for (size_t i = 0; error.empty() && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].name == h.name)
                error = "There is already a VNC host called \"" + h.name + "\".";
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
    std::vector<VncHost> hosts;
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
        SetColumns(List(), {{L"Name", 40}, {L"Computer", 36}, {L"", 24}});
        Fill(0);
        if (startEditing != -2) PostMessageW(hwnd, kMsgStart, 0, 0);
    }
    void Fill(int selected) {
        HWND list = List();
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < hosts.size(); ++i) {
            const VncHost& h = hosts[i];
            SetRow(list, static_cast<int>(i),
                   {Utf8ToWide(h.name), Utf8ToWide(VncAddress(h.host, h.port)), h.viewOnly ? L"view only" : L""});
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

struct AddressBox {
    std::string address;
    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            CenterOnOwner(hwnd);
            return TRUE;
        }
        auto* self = reinterpret_cast<AddressBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK) {
            std::string host;
            int port = 0;
            if (!ParseVncAddress(GetText(hwnd, kIdAddress), host, port)) {
                ErrorBox(hwnd, L"Enter a computer's name or IP address, with :display (such as :1) or ::port after it if "
                            L"it isn't display 0 (port 5900).", HelpAt{"An address typed in"});
                return TRUE;
            }
            self->address = VncAddress(host, port);
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
};

struct PasswordBox {
    std::wstring prompt;
    std::string password;
    bool remember = false;
    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<PasswordBox*>(lParam);
            SetDlgItemTextW(hwnd, kIdPrompt, self->prompt.c_str());
            SendDlgItemMessageW(hwnd, kIdPassword, EM_LIMITTEXT, 64, 0);
            CenterOnOwner(hwnd);
            SetForegroundWindow(hwnd);
            SetFocus(GetDlgItem(hwnd, kIdPassword));
            return FALSE;  // the focus is set
        }
        auto* self = reinterpret_cast<PasswordBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK) {
            wchar_t text[80] = {};
            GetDlgItemTextW(hwnd, kIdPassword, text, 80);
            self->password = WideToUtf8(text);
            SecureZeroMemory(text, sizeof(text));
            self->remember = IsDlgButtonChecked(hwnd, kIdRemember) == BST_CHECKED;
            SetDlgItemTextW(hwnd, kIdPassword, L"");
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            SetDlgItemTextW(hwnd, kIdPassword, L"");
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
};

}  // namespace

bool EditVncHosts(HWND owner, std::vector<VncHost>& hosts, bool addOne) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    ListDialog d;
    d.hosts = hosts;
    d.startEditing = addOne ? -1 : -2;
    TemplateBuilder t(L"VNC Hosts", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 290, 196);
    t.Add(kStatic, L"Saved VNC &hosts:", kNoId, SS_LEFT, 8, 8, 200, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 19, 210, 150);
    t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 226, 19, 56, 15);
    t.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 226, 38, 56, 15);
    t.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 226, 57, 56, 15);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 170, 176, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 228, 176, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<ListDialog::Proc>,
                                reinterpret_cast<LPARAM>(&d)) != IDOK)
        return false;
    hosts = d.hosts;
    return true;
}

bool AskVncAddress(HWND owner, std::string& address) {
    AddressBox box;
    TemplateBuilder t(L"VNC Connection", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 232, 68);
    t.Add(kStatic, L"&Computer (name or IP address, and :display or ::port):", kNoId, SS_LEFT, 10, 8, 212, 9);
    t.Add(kEditBox, L"", kIdAddress, WS_TABSTOP | ES_AUTOHSCROLL, 10, 20, 212, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"Connect", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 46, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 46, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<AddressBox::Proc>, reinterpret_cast<LPARAM>(&box)) != IDOK)
        return false;
    address = box.address;
    return true;
}

bool AskVncPassword(HWND owner, const std::string& address, bool retry, std::string& password, bool& remember) {
    PasswordBox box;
    box.prompt = Utf8ToWide((retry ? "That password was refused. The password for " : "The password for the VNC server at ") +
                            address + ":");
    TemplateBuilder t(L"VNC Password", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 232, 98);
    t.Add(kStatic, L"", kIdPrompt, SS_LEFT, 10, 8, 212, 18);
    t.Add(kEditBox, L"", kIdPassword, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 10, 28, 212, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"&Remember it (in Windows Credential Manager)", kIdRemember, WS_TABSTOP | BS_AUTOCHECKBOX, 10, 46, 212, 11);
    t.Add(kStatic, L"VNC uses only the first 8 characters of a password.", kNoId, SS_LEFT, 10, 60, 212, 9);
    t.Add(kButton, L"Connect", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 76, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 76, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<PasswordBox::Proc>, reinterpret_cast<LPARAM>(&box)) != IDOK)
        return false;
    password = std::move(box.password);
    remember = box.remember;
    return true;
}

}  // namespace tn
