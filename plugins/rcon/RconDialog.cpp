// The RCON Servers list dialog, Add/Edit server dialog, ad-hoc address dialog, and password prompt.
#include "RconDialog.h"

#include <cstdlib>
#include <string>

#include "../PluginKit.h"
#include "DialogKit.h"
#include "SecretVault.h"
#include "Timezone.h"
#include "Utf.h"
#include "GuardedProc.h"

namespace tn::rcon {

namespace {

enum : WORD {
    kIdName = 140,
    kIdHost,
    kIdPort,
    kIdGame,
    kIdColorCodes,
    kIdPasswordFrom,
    kIdChoosePassword,
    kIdTimezone,
    kIdProduction,
    kIdAddress,
    kIdPassword,
    kIdPrompt,
    kIdList = 300,
    kIdAdd,
    kIdEdit,
    kIdRemove,
};

struct GamePreset {
    const char* id;
    const wchar_t* label;
};

constexpr GamePreset kPresets[] = {
    {"minecraft", L"Minecraft / Palworld (port 25575)"},
    {"source", L"Source / CS2 / Ark (port 27015)"},
    {"factorio", L"Factorio (port 27015)"},
    {"other", L"Other Source RCON server"},
};

int PresetIndex(const std::string& game) {
    for (size_t i = 0; i < std::size(kPresets); ++i)
        if (game == kPresets[i].id) return static_cast<int>(i);
    return -1;
}

std::string PresetIdAt(int index) {
    if (index < 0 || index >= static_cast<int>(std::size(kPresets))) return "minecraft";
    return kPresets[index].id;
}

std::string FormatAddress(const std::string& host, int port) {
    if (host.find(':') != std::string::npos && host.front() != '[')
        return "[" + host + "]:" + std::to_string(port);
    return host + ":" + std::to_string(port);
}

bool ParseAddress(const std::string& raw, std::string& host, int& port) {
    std::string s = raw;
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    if (s.empty()) return false;
    port = 25575;
    if (s.front() == '[') {
        const size_t close = s.find(']');
        if (close == std::string::npos || close == 1) return false;
        host = s.substr(0, close + 1);  // with its brackets, as a host is kept
        if (close + 1 < s.size()) {
            if (s[close + 1] != ':') return false;
            const std::string p = s.substr(close + 2);
            if (p.empty()) return false;
            for (char c : p)
                if (c < '0' || c > '9') return false;
            port = std::atoi(p.c_str());
        }
    } else {
        const size_t colon = s.rfind(':');
        if (colon != std::string::npos && s.find(':') == colon) {
            host = s.substr(0, colon);
            const std::string p = s.substr(colon + 1);
            if (p.empty()) return false;
            for (char c : p)
                if (c < '0' || c > '9') return false;
            port = std::atoi(p.c_str());
        } else {
            host = s;
        }
    }
    RconServer probe;
    probe.name = host;
    probe.host = host;
    probe.port = port;
    return ValidateRconServer(probe).empty();
}

struct ServerEditor {
    RconServer server;
    const std::vector<RconServer>* all = nullptr;
    int index = -1;
    HWND hwnd = nullptr;
    std::string ownGame;  // a game settings.json names that the list doesn't offer, kept as it is

    std::string GameAt(int sel) const {
        if (!ownGame.empty() && sel == static_cast<int>(std::size(kPresets))) return ownGame;
        return PresetIdAt(sel);
    }

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add RCON Server" : L"Edit RCON Server",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 250, 212);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 54, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 68, 10, 172, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Game:", kNoId, SS_LEFT, 10, 30, 54, 9);
        t.Add(kComboBox, L"", kIdGame, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 68, 28, 172, 90);
        t.Add(kStatic, L"&Host:", kNoId, SS_LEFT, 10, 48, 54, 9);
        t.Add(kEditBox, L"", kIdHost, WS_TABSTOP | ES_AUTOHSCROLL, 68, 46, 112, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 184, 48, 20, 9);
        t.Add(kEditBox, L"", kIdPort, WS_TABSTOP | ES_NUMBER, 206, 46, 34, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Translate game colour codes (\u00A7)", kIdColorCodes, WS_TABSTOP | BS_AUTOCHECKBOX, 68, 65, 172, 11);
        t.Add(kStatic, L"Pass&word from:", kNoId, SS_LEFT, 10, 84, 56, 9);
        t.Add(kComboBox, L"", kIdPasswordFrom, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 68, 82, 152, 120);
        t.Add(kButton, L"...", kIdChoosePassword, WS_TABSTOP | BS_PUSHBUTTON, 222, 82, 18, 13);
        t.Add(kStatic,
              L"Saved password (Secret Vault, Credential Manager, or password manager). Leave empty to prompt when "
              L"connecting.",
              kNoId, SS_LEFT, 68, 98, 172, 22);
        t.Add(kStatic, L"Time&zone:", kNoId, SS_LEFT, 10, 128, 54, 9);
        t.Add(kComboBox, L"", kIdTimezone, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 68, 126, 172, 120);
        t.Add(kButton, L"P&roduction server (show warning banner)", kIdProduction, WS_TABSTOP | BS_AUTOCHECKBOX,
              68, 148, 172, 11);
        t.Add(kStatic, L"Source RCON sends commands over TCP. Use an SSH tunnel or VPN when reaching public servers.",
              kNoId, SS_LEFT, 10, 165, 230, 18);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 128, 188, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 186, 188, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<ServerEditor*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<ServerEditor*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
            case kIdGame:
                if (HIWORD(wParam) == CBN_SELCHANGE) self->OnGameChanged();
                return TRUE;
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
        for (const GamePreset& gp : kPresets)
            SendDlgItemMessageW(hwnd, kIdGame, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(gp.label));
        int preset = PresetIndex(server.game);
        if (preset < 0 && !server.game.empty()) {
            ownGame = server.game;
            std::wstring label = Utf8ToWide(ownGame.substr(0, 40));
            for (wchar_t& c : label)
                if (c < 0x20 || c == 0x7F) c = L' ';
            label += L" (from settings.json)";
            SendDlgItemMessageW(hwnd, kIdGame, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
            preset = static_cast<int>(std::size(kPresets));
        }
        SendDlgItemMessageW(hwnd, kIdGame, CB_SETCURSEL, static_cast<WPARAM>(preset < 0 ? 0 : preset), 0);
        SetText(hwnd, kIdName, server.name);
        SetText(hwnd, kIdHost, server.host);
        SetText(hwnd, kIdPort, std::to_string(server.port));
        CheckDlgButton(hwnd, kIdColorCodes, server.colorCodes ? BST_CHECKED : BST_UNCHECKED);
        for (const std::string& ref : ListCredentialRefs())
            SendDlgItemMessageW(hwnd, kIdPasswordFrom, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(ref).c_str()));
        SetText(hwnd, kIdPasswordFrom, server.passwordFrom);
        EnableComboFilter(GetDlgItem(hwnd, kIdPasswordFrom));
        for (const std::string& tz : CommonTimezones())
            SendDlgItemMessageW(hwnd, kIdTimezone, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(tz).c_str()));
        SetText(hwnd, kIdTimezone, server.timezone);
        EnableComboFilter(GetDlgItem(hwnd, kIdTimezone));
        CheckDlgButton(hwnd, kIdProduction, server.production ? BST_CHECKED : BST_UNCHECKED);
    }

    void OnGameChanged() {
        const int sel = static_cast<int>(SendDlgItemMessageW(hwnd, kIdGame, CB_GETCURSEL, 0, 0));
        const int curPort = std::atoi(GetText(hwnd, kIdPort).c_str());
        if (curPort == 0 || curPort == 25575 || curPort == 27015)
            SetText(hwnd, kIdPort, std::to_string(DefaultPortForGame(GameAt(sel))));
    }

    void OnOk() {
        RconServer s;
        s.name = GetText(hwnd, kIdName);
        s.host = GetText(hwnd, kIdHost);
        s.port = std::atoi(GetText(hwnd, kIdPort).c_str());
        const int sel = static_cast<int>(SendDlgItemMessageW(hwnd, kIdGame, CB_GETCURSEL, 0, 0));
        s.game = GameAt(sel);
        s.colorCodes = IsDlgButtonChecked(hwnd, kIdColorCodes) == BST_CHECKED;
        s.passwordFrom = GetText(hwnd, kIdPasswordFrom);
        s.timezone = GetText(hwnd, kIdTimezone);
        s.production = IsDlgButtonChecked(hwnd, kIdProduction) == BST_CHECKED;
        if (s.name.empty()) s.name = s.host;
        std::string error = ValidateRconServer(s);
        if (error.empty()) error = TypedTimezoneError(s.timezone);
        for (size_t i = 0; error.empty() && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].name == s.name)
                error = "There is already an RCON server called \"" + s.name + "\".";
        }
        if (!error.empty()) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Each server"});
            return;
        }
        server = std::move(s);
        EndDialog(hwnd, IDOK);
    }
};

struct ListDialog {
    std::vector<RconServer> servers;
    HWND hwnd = nullptr;
    int startEditing = -2;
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
            else if (n->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE)
                self->Remove();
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
        SetColumns(List(), {{L"Name", 34}, {L"Server", 36}, {L"Game", 18}, {L"Env", 12}});
        Fill(0);
        if (startEditing != -2) PostMessageW(hwnd, kMsgStart, 0, 0);
    }

    void Fill(int selected) {
        HWND list = List();
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < servers.size(); ++i) {
            const RconServer& s = servers[i];
            SetRow(list, static_cast<int>(i),
                   {Utf8ToWide(s.name), Utf8ToWide(FormatAddress(s.host, s.port)), Utf8ToWide(s.game),
                    s.production ? L"PROD" : L""});
        }
        SelectRow(list, selected, static_cast<int>(servers.size()));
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
        if (index >= static_cast<int>(servers.size())) return;
        ServerEditor editor;
        editor.all = &servers;
        editor.index = index;
        if (index >= 0) editor.server = servers[static_cast<size_t>(index)];
        if (!editor.Run(hwnd)) return;
        if (index >= 0) {
            servers[static_cast<size_t>(index)] = std::move(editor.server);
        } else {
            servers.push_back(std::move(editor.server));
            index = static_cast<int>(servers.size()) - 1;
        }
        Fill(index);
    }

    void Remove() {
        const int index = Selected();
        if (index < 0 || index >= static_cast<int>(servers.size())) return;
        servers.erase(servers.begin() + index);
        Fill(index);
    }
};

struct AddressBox {
    std::string host;
    int port = 25575;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            CenterOnOwner(hwnd);
            return TRUE;
        }
        auto* self = reinterpret_cast<AddressBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK) {
            if (!ParseAddress(GetText(hwnd, kIdAddress), self->host, self->port)) {
                ErrorBox(hwnd, L"Enter a game server host or IP address, optionally followed by :port (default 25575).", HelpAt{"Each server"});
                return TRUE;
            }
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

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<PasswordBox*>(lParam);
            SetDlgItemTextW(hwnd, kIdPrompt, self->prompt.c_str());
            SendDlgItemMessageW(hwnd, kIdPassword, EM_LIMITTEXT, 256, 0);
            CenterOnOwner(hwnd);
            SetForegroundWindow(hwnd);
            SetFocus(GetDlgItem(hwnd, kIdPassword));
            return FALSE;
        }
        auto* self = reinterpret_cast<PasswordBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK) {
            wchar_t text[260] = {};
            GetDlgItemTextW(hwnd, kIdPassword, text, 260);
            self->password = WideToUtf8(text);
            SecureZeroMemory(text, sizeof(text));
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

bool EditRconServers(HWND owner, std::vector<RconServer>& servers, bool addOne) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    ListDialog d;
    d.servers = servers;
    d.startEditing = addOne ? -1 : -2;
    TemplateBuilder t(L"RCON Game Servers", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 310, 196);
    t.Add(kStatic, L"Saved &RCON servers:", kNoId, SS_LEFT, 8, 8, 210, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 19, 230, 150);
    t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 246, 19, 56, 15);
    t.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 246, 38, 56, 15);
    t.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 246, 57, 56, 15);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 190, 176, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 248, 176, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<ListDialog::Proc>,
                                reinterpret_cast<LPARAM>(&d)) != IDOK)
        return false;
    servers = std::move(d.servers);
    return true;
}

bool AskRconAddress(HWND owner, std::string& host, int& port) {
    AddressBox box;
    TemplateBuilder t(L"RCON Connection", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 238, 68);
    t.Add(kStatic, L"&Server (host or IP, optional :port, default 25575):", kNoId, SS_LEFT, 10, 8, 218, 9);
    t.Add(kEditBox, L"", kIdAddress, WS_TABSTOP | ES_AUTOHSCROLL, 10, 20, 218, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"Connect", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 116, 46, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 174, 46, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<AddressBox::Proc>,
                                reinterpret_cast<LPARAM>(&box)) != IDOK)
        return false;
    host = std::move(box.host);
    port = box.port;
    return true;
}

bool AskRconPassword(HWND owner, const std::string& label, std::string& password) {
    PasswordBox box;
    box.prompt = Utf8ToWide("RCON password for " + label + ":");
    TemplateBuilder t(L"RCON Password", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 232, 74);
    t.Add(kStatic, L"", kIdPrompt, SS_LEFT, 10, 8, 212, 12);
    t.Add(kEditBox, L"", kIdPassword, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 10, 24, 212, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"Connect", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 50, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 50, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<PasswordBox::Proc>,
                                reinterpret_cast<LPARAM>(&box)) != IDOK)
        return false;
    password = std::move(box.password);
    return true;
}

}  // namespace tn::rcon
