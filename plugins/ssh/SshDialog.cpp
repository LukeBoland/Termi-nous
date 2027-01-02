// The SSH Hosts and Tunnels window: the saved hosts and tunnels, and the boxes for editing one.
#include "SshDialog.h"

#include "DialogKit.h"
#include "../PluginKit.h"

#include <algorithm>
#include <commdlg.h>
#include <cstdlib>

#include "SecretVault.h"
#include "Timezone.h"
#include "Utf.h"
#include "GuardedProc.h"

#pragma comment(lib, "comdlg32.lib")

namespace tn {

namespace {

enum : WORD {
    kIdName = 140, kIdHost, kIdPort, kIdUserLabel, kIdUser, kIdKeyLabel, kIdKey, kIdBrowse, kIdNote, kIdJump,
    kIdAgent, kIdPasswordFrom, kIdChoosePassword, kIdProduction, kIdTimezone, kIdOptions,
    kIdTunnelHost = 170, kIdLocal, kIdRemote, kIdDynamic, kIdListenLabel, kIdBind, kIdListenPort, kIdTargetLabel,
    kIdTarget, kIdTargetPort,
    kIdAutoStart = 190, kIdTargetPortLabel,
    kIdHosts = 300, kIdAdd, kIdEdit, kIdRemove,
    kIdTunnels = 310, kIdTunnelAdd, kIdTunnelEdit, kIdTunnelRemove,
};

// The modal dialog for one host.
struct HostEditor {
    Host host;
    const std::vector<Host>* all = nullptr;
    int index = -1;  // the host's position in `all`, or -1 when adding
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Host" : L"Edit Host",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 232, 290);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 48, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 62, 10, 160, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Host:", kNoId, SS_LEFT, 10, 30, 48, 9);
        t.Add(kEditBox, L"", kIdHost, WS_TABSTOP | ES_AUTOHSCROLL, 62, 28, 100, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 170, 30, 20, 9);
        t.Add(kEditBox, L"", kIdPort, WS_TABSTOP | ES_NUMBER, 192, 28, 30, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&User:", kIdUserLabel, SS_LEFT, 10, 48, 48, 9);
        t.Add(kEditBox, L"", kIdUser, WS_TABSTOP | ES_AUTOHSCROLL, 62, 46, 160, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Key file:", kIdKeyLabel, SS_LEFT, 10, 66, 48, 9);
        t.Add(kEditBox, L"", kIdKey, WS_TABSTOP | ES_AUTOHSCROLL, 62, 64, 116, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Browse...", kIdBrowse, WS_TABSTOP | BS_PUSHBUTTON, 182, 63, 40, 15);
        t.Add(kStatic, L"&Jump via:", kNoId, SS_LEFT, 10, 84, 48, 9);
        t.Add(kEditBox, L"", kIdJump, WS_TABSTOP | ES_AUTOHSCROLL, 62, 82, 160, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"SSH op&tions:", kNoId, SS_LEFT, 10, 102, 52, 9);
        t.Add(kEditBox, L"", kIdOptions, WS_TABSTOP | ES_AUTOHSCROLL, 62, 100, 160, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Forward my SSH agent (only to hosts you trust)", kIdAgent, WS_TABSTOP | BS_AUTOCHECKBOX,
              10, 118, 212, 11);
        t.Add(kStatic, L"Pass&word from:", kNoId, SS_LEFT, 10, 136, 52, 9);
        t.Add(kComboBox, L"", kIdPasswordFrom, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 62, 134, 140, 120);
        t.Add(kButton, L"...", kIdChoosePassword, WS_TABSTOP | BS_PUSHBUTTON, 204, 134, 18, 13);
        t.Add(kStatic, L"Time&zone:", kNoId, SS_LEFT, 10, 154, 52, 9);
        t.Add(kComboBox, L"", kIdTimezone, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 62, 152, 160, 120);
        t.Add(kButton, L"P&roduction system (show warning banner)", kIdProduction, WS_TABSTOP | BS_AUTOCHECKBOX,
              10, 172, 212, 11);
        t.Add(kStatic, L"All but the host are optional. Jump via: [user@]host[:port] to go through first, several "
                       L"separated by commas. SSH options: ssh's settings as Key=Value, separated by spaces, such as "
                       L"MACs=hmac-sha2-256-etm@openssh.com ServerAliveInterval=30. Password from: the Secret Vault's, "
                       L"Credential Manager's or a password manager's entry (... chooses one), offered in the password "
                       L"box of tunnels and the files sidebar. Passwords are never stored in the settings.",
              kIdNote, SS_LEFT, 10, 188, 212, 72);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 267, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 267, 54, 15);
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
            case kIdBrowse: self->OnBrowse(); return TRUE;
            case kIdChoosePassword: {
                std::string ref = GetText(hwnd, kIdPasswordFrom);
                if (plugin::ChooseSavedPassword(hwnd, ref)) SetText(hwnd, kIdPasswordFrom, ref);
                return TRUE;
            }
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
        SetText(hwnd, kIdUser, host.user);
        SetText(hwnd, kIdKey, host.identityFile);
        SetText(hwnd, kIdJump, host.jumpHost);
        SetText(hwnd, kIdOptions, JoinSshOptions(host.options));
        SendDlgItemMessageW(hwnd, kIdOptions, EM_LIMITTEXT, 8000, 0);
        CheckDlgButton(hwnd, kIdAgent, host.forwardAgent ? BST_CHECKED : BST_UNCHECKED);
        // The saved passwords there are (names only), as choices; any other may be typed.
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
        h.name = GetText(hwnd, kIdName);
        h.host = GetText(hwnd, kIdHost);
        h.port = std::atoi(GetText(hwnd, kIdPort).c_str());
        h.user = GetText(hwnd, kIdUser);
        h.identityFile = GetText(hwnd, kIdKey);
        h.jumpHost = GetText(hwnd, kIdJump);
        h.options = ParseSshOptions(GetText(hwnd, kIdOptions));
        h.forwardAgent = IsDlgButtonChecked(hwnd, kIdAgent) == BST_CHECKED;
        h.passwordFrom = GetText(hwnd, kIdPasswordFrom);
        h.production = IsDlgButtonChecked(hwnd, kIdProduction) == BST_CHECKED;
        h.timezone = GetText(hwnd, kIdTimezone);
        if (h.name.empty()) h.name = h.host;
        std::string error = h.host.empty() ? "Enter the host's name or IP address." : ValidateHost(h);
        if (error.empty()) error = TypedTimezoneError(h.timezone);
        for (size_t i = 0; error.empty() && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].name == h.name)
                error = "There is already a host called \"" + h.name + "\".";
        }
        if (!error.empty()) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Each host"});
            return;
        }
        host = h;
        EndDialog(hwnd, IDOK);
    }
};

// The modal dialog for one tunnel.
struct TunnelEditor {
    Tunnel tunnel;
    const std::vector<Tunnel>* all = nullptr;
    const std::vector<Host>* hosts = nullptr;
    int index = -1;  // the tunnel's position in `all`, or -1 when adding
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Tunnel" : L"Edit Tunnel",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 252, 190);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 58, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 72, 10, 170, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Through host:", kNoId, SS_LEFT, 10, 30, 58, 9);
        t.Add(kComboBox, L"", kIdTunnelHost, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 72, 28, 170, 120);
        t.Add(kStatic, L"Type:", kNoId, SS_LEFT, 10, 48, 58, 9);
        t.Add(kButton, L"&Local", kIdLocal, WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 72, 47, 44, 11);
        t.Add(kButton, L"&Remote", kIdRemote, BS_AUTORADIOBUTTON, 118, 47, 48, 11);
        t.Add(kButton, L"&Dynamic (SOCKS)", kIdDynamic, BS_AUTORADIOBUTTON, 168, 47, 74, 11);
        t.Add(kStatic, L"", kIdListenLabel, SS_LEFT | WS_GROUP, 10, 66, 60, 9);
        t.Add(kEditBox, L"", kIdBind, WS_TABSTOP | ES_AUTOHSCROLL, 72, 64, 100, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 178, 66, 20, 9);
        t.Add(kEditBox, L"", kIdListenPort, WS_TABSTOP | ES_NUMBER, 200, 64, 42, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Connect to:", kIdTargetLabel, SS_LEFT, 10, 84, 60, 9);
        t.Add(kEditBox, L"", kIdTarget, WS_TABSTOP | ES_AUTOHSCROLL, 72, 82, 100, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"P&ort:", kIdTargetPortLabel, SS_LEFT, 178, 84, 20, 9);
        t.Add(kEditBox, L"", kIdTargetPort, WS_TABSTOP | ES_NUMBER, 200, 82, 42, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Start when Termi-nous starts", kIdAutoStart, WS_TABSTOP | BS_AUTOCHECKBOX, 10, 102, 230, 11);
        t.Add(kStatic, L"", kIdNote, SS_LEFT, 10, 120, 232, 44);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 134, 168, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 192, 168, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            reinterpret_cast<TunnelEditor*>(lParam)->hwnd = hwnd;
            reinterpret_cast<TunnelEditor*>(lParam)->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<TunnelEditor*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdLocal:
            case kIdRemote:
            case kIdDynamic: self->OnType(); return TRUE;
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SetText(hwnd, kIdName, tunnel.name);
        for (const Host& h : *hosts) {
            const std::wstring name = Utf8ToWide(h.name);
            const LRESULT row =
                SendDlgItemMessageW(hwnd, kIdTunnelHost, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
            if (h.name == tunnel.host || (tunnel.host.empty() && row == 0))
                SendDlgItemMessageW(hwnd, kIdTunnelHost, CB_SETCURSEL, static_cast<WPARAM>(row), 0);
        }
        for (int id : {kIdListenPort, kIdTargetPort}) SendDlgItemMessageW(hwnd, id, EM_LIMITTEXT, 5, 0);
        SetText(hwnd, kIdBind, tunnel.bindAddress);
        if (tunnel.listenPort) SetText(hwnd, kIdListenPort, std::to_string(tunnel.listenPort));
        SetText(hwnd, kIdTarget, tunnel.targetHost);
        if (tunnel.targetPort) SetText(hwnd, kIdTargetPort, std::to_string(tunnel.targetPort));
        CheckDlgButton(hwnd, kIdAutoStart, tunnel.autoStart ? BST_CHECKED : BST_UNCHECKED);
        CheckRadioButton(hwnd, kIdLocal, kIdDynamic,
                         tunnel.type == TunnelType::Remote    ? kIdRemote
                         : tunnel.type == TunnelType::Dynamic ? kIdDynamic
                                                              : kIdLocal);
        OnType();
    }

    TunnelType Type() const {
        if (IsDlgButtonChecked(hwnd, kIdRemote) == BST_CHECKED) return TunnelType::Remote;
        if (IsDlgButtonChecked(hwnd, kIdDynamic) == BST_CHECKED) return TunnelType::Dynamic;
        return TunnelType::Local;
    }

    void OnType() {
        const TunnelType type = Type();
        for (int id : {kIdTargetLabel, kIdTarget, kIdTargetPortLabel, kIdTargetPort})
            EnableWindow(GetDlgItem(hwnd, id), type != TunnelType::Dynamic);
        SetDlgItemTextW(hwnd, kIdListenLabel, type == TunnelType::Remote ? L"L&isten on server:" : L"L&isten here on:");
        SetDlgItemTextW(
            hwnd, kIdNote,
            type == TunnelType::Local
                ? L"Connections to the port here are carried to the destination, which is reached from the server. "
                  L"Leave the address empty to accept connections from this computer only."
            : type == TunnelType::Remote
                ? L"Connections to the port on the server are carried back to the destination, which is reached "
                  L"from this computer. Leave the address empty for the server's own connections only; others need "
                  L"GatewayPorts in the server's settings."
                : L"A SOCKS proxy here: programs set to use it make their connections from the server. Leave the "
                  L"address empty to accept connections from this computer only.");
    }

    void OnOk() {
        Tunnel t;
        t.name = GetText(hwnd, kIdName);
        t.host = GetText(hwnd, kIdTunnelHost);
        t.type = Type();
        t.bindAddress = GetText(hwnd, kIdBind);
        if (t.bindAddress == "localhost") t.bindAddress.clear();
        t.listenPort = std::atoi(GetText(hwnd, kIdListenPort).c_str());
        if (t.type != TunnelType::Dynamic) {
            t.targetHost = GetText(hwnd, kIdTarget);
            t.targetPort = std::atoi(GetText(hwnd, kIdTargetPort).c_str());
        } else {
            t.targetPort = 0;
        }
        t.autoStart = IsDlgButtonChecked(hwnd, kIdAutoStart) == BST_CHECKED;
        std::string error = ValidateTunnel(t, *hosts);
        for (size_t i = 0; error.empty() && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].name == t.name)
                error = "There is already a tunnel called \"" + t.name + "\".";
        }
        if (!error.empty()) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Each tunnel"});
            return;
        }
        tunnel = t;
        EndDialog(hwnd, IDOK);
    }
};

// The lists of hosts and tunnels.
struct ListDialog {
    SshSettings values;
    SshDialogStart start = SshDialogStart::List;
    HWND hwnd = nullptr;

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
            const bool del = n->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE;
            if (n->idFrom == kIdHosts) {
                if (n->code == LVN_ITEMCHANGED) self->UpdateButtons();
                else if (n->code == NM_DBLCLK && self->Selected(kIdHosts) >= 0) self->EditHost(self->Selected(kIdHosts));
                else if (del) self->RemoveHost();
                return TRUE;
            }
            if (n->idFrom == kIdTunnels) {
                if (n->code == LVN_ITEMCHANGED) self->UpdateButtons();
                else if (n->code == NM_DBLCLK && self->Selected(kIdTunnels) >= 0) self->EditTunnel(self->Selected(kIdTunnels));
                else if (del) self->RemoveTunnel();
                return TRUE;
            }
            return FALSE;
        }
        if (msg == kMsgStart) {
            if (self->start == SshDialogStart::AddHost) self->EditHost(-1);
            else if (self->start == SshDialogStart::AddTunnel) self->EditTunnel(-1);
            return TRUE;
        }
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdAdd: self->EditHost(-1); return TRUE;
            case kIdEdit:
                if (self->Selected(kIdHosts) >= 0) self->EditHost(self->Selected(kIdHosts));
                return TRUE;
            case kIdRemove: self->RemoveHost(); return TRUE;
            case kIdTunnelAdd: self->EditTunnel(-1); return TRUE;
            case kIdTunnelEdit:
                if (self->Selected(kIdTunnels) >= 0) self->EditTunnel(self->Selected(kIdTunnels));
                return TRUE;
            case kIdTunnelRemove: self->RemoveTunnel(); return TRUE;
            case IDOK: EndDialog(hwnd, IDOK); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    HWND Item(int id) const { return GetDlgItem(hwnd, id); }
    int Selected(int listId) const {
        return static_cast<int>(SendMessageW(Item(listId), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SetColumns(Item(kIdHosts), {{L"Name", 40}, {L"Address", 60}});
        SetColumns(Item(kIdTunnels), {{L"Name", 22}, {L"Through", 22}, {L"Forward", 56}});
        FillHosts(0);
        FillTunnels(0);
        if (start != SshDialogStart::List) PostMessageW(hwnd, kMsgStart, 0, 0);
    }

    void FillHosts(int selected) {
        HWND list = Item(kIdHosts);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < values.hosts.size(); ++i) {
            const Host& h = values.hosts[i];
            std::string address = (h.user.empty() ? "" : h.user + "@") + h.host;
            if (h.port != 22) address += " port " + std::to_string(h.port);
            if (!h.jumpHost.empty()) address += " via " + h.jumpHost;
            SetRow(list, static_cast<int>(i), {Utf8ToWide(h.name), Utf8ToWide(address)});
        }
        SelectRow(list, selected, static_cast<int>(values.hosts.size()));
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        UpdateButtons();
    }

    void FillTunnels(int selected) {
        HWND list = Item(kIdTunnels);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < values.tunnels.size(); ++i) {
            const Tunnel& t = values.tunnels[i];
            SetRow(list, static_cast<int>(i),
                   {Utf8ToWide(t.name), t.host.empty() ? std::wstring(L"(choose a host)") : Utf8ToWide(t.host),
                    Utf8ToWide(DescribeTunnel(t))});
        }
        SelectRow(list, selected, static_cast<int>(values.tunnels.size()));
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        UpdateButtons();
    }

    void UpdateButtons() {
        const bool host = Selected(kIdHosts) >= 0, tunnel = Selected(kIdTunnels) >= 0;
        // A disabled button must not keep the keyboard focus.
        auto enable = [&](int id, int fallback, bool on) {
            HWND button = Item(id);
            if (!on && GetFocus() == button) SetFocus(Item(fallback));
            EnableWindow(button, on);
        };
        enable(kIdEdit, kIdHosts, host);
        enable(kIdRemove, kIdHosts, host);
        enable(kIdTunnelEdit, kIdTunnels, tunnel);
        enable(kIdTunnelRemove, kIdTunnels, tunnel);
    }

    void EditHost(int index) {
        if (index >= static_cast<int>(values.hosts.size())) return;
        HostEditor editor;
        editor.all = &values.hosts;
        editor.index = index;
        if (index >= 0) editor.host = values.hosts[static_cast<size_t>(index)];
        if (!editor.Run(hwnd)) return;
        if (index >= 0) {
            // Tunnels follow their host to its new name.
            const Host& before = values.hosts[static_cast<size_t>(index)];
            for (Tunnel& t : values.tunnels)
                if (t.host == before.name) t.host = editor.host.name;
            values.hosts[static_cast<size_t>(index)] = editor.host;
        } else {
            values.hosts.push_back(editor.host);
            index = static_cast<int>(values.hosts.size()) - 1;
        }
        FillHosts(index);
        FillTunnels(Selected(kIdTunnels));
    }

    void RemoveHost() {
        const int index = Selected(kIdHosts);
        if (index < 0 || index >= static_cast<int>(values.hosts.size())) return;
        const std::string name = values.hosts[static_cast<size_t>(index)].name;
        std::string users;
        for (const Tunnel& t : values.tunnels)
            if (t.host == name) users += "\n    " + t.name;
        if (!users.empty()) {
            const std::string question =
                "These tunnels go through " + name + ":\n" + users + "\n\nRemove the host and these tunnels?";
            if (MessageBoxW(hwnd, Utf8ToWide(question).c_str(), L"Termi-nous", MB_ICONQUESTION | MB_YESNO) != IDYES)
                return;
            values.tunnels.erase(std::remove_if(values.tunnels.begin(), values.tunnels.end(),
                                                [&](const Tunnel& t) { return t.host == name; }),
                                 values.tunnels.end());
            FillTunnels(0);
        }
        values.hosts.erase(values.hosts.begin() + index);
        FillHosts(index);
    }

    void EditTunnel(int index) {
        if (index >= static_cast<int>(values.tunnels.size())) return;
        if (values.hosts.empty()) {
            ErrorBox(hwnd, L"Tunnels go through a saved SSH host. Add one first.", HelpAt{"Tunnels"}, L"Termi-nous", MB_ICONINFORMATION);
            return;
        }
        TunnelEditor editor;
        editor.all = &values.tunnels;
        editor.hosts = &values.hosts;
        editor.index = index;
        if (index >= 0) editor.tunnel = values.tunnels[static_cast<size_t>(index)];
        if (!editor.Run(hwnd)) return;
        if (index >= 0) {
            values.tunnels[static_cast<size_t>(index)] = editor.tunnel;
        } else {
            values.tunnels.push_back(editor.tunnel);
            index = static_cast<int>(values.tunnels.size()) - 1;
        }
        FillTunnels(index);
    }

    void RemoveTunnel() {
        const int index = Selected(kIdTunnels);
        if (index < 0 || index >= static_cast<int>(values.tunnels.size())) return;
        values.tunnels.erase(values.tunnels.begin() + index);
        FillTunnels(index);
    }
};

}  // namespace

bool EditSshSettings(HWND owner, SshSettings& settings, SshDialogStart start) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    ListDialog d;
    d.values = settings;
    d.start = start;
    const DWORD list = WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER;
    TemplateBuilder t(L"SSH Hosts and Tunnels", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0,
                      270, 274);
    t.Add(kStatic, L"SSH &hosts:", kNoId, SS_LEFT, 8, 8, 180, 9);
    t.Add(WC_LISTVIEWW, L"", kIdHosts, list, 8, 19, 190, 90);
    t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 206, 19, 56, 15);
    t.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 206, 38, 56, 15);
    t.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 206, 57, 56, 15);
    t.Add(kStatic, L"Hosts in ~/.ssh/config are listed under SSH automatically.", kNoId, SS_LEFT, 8, 112, 254, 9);
    t.Add(kStatic, L"SSH &tunnels (port forwards):", kNoId, SS_LEFT, 8, 130, 180, 9);
    t.Add(WC_LISTVIEWW, L"", kIdTunnels, list, 8, 141, 190, 80);
    t.Add(kButton, L"A&dd...", kIdTunnelAdd, WS_TABSTOP | BS_PUSHBUTTON, 206, 141, 56, 15);
    t.Add(kButton, L"Ed&it...", kIdTunnelEdit, WS_TABSTOP | BS_PUSHBUTTON, 206, 160, 56, 15);
    t.Add(kButton, L"Re&move", kIdTunnelRemove, WS_TABSTOP | BS_PUSHBUTTON, 206, 179, 56, 15);
    t.Add(kStatic,
          L"Tunnels log in with the host's key or the SSH agent, or ask for a password. Start and stop them from the "
          L"SSH menu.",
          kNoId, SS_LEFT, 8, 225, 254, 20);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 150, 252, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 208, 252, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<ListDialog::Proc>,
                                reinterpret_cast<LPARAM>(&d)) != IDOK)
        return false;
    settings = d.values;
    return true;
}

}  // namespace tn
