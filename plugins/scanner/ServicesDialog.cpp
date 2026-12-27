#include "ServicesDialog.h"

#include <algorithm>
#include <cstdlib>

#include "../PluginKit.h"
#include "DialogKit.h"
#include "GuardedProc.h"
#include "Utf.h"

namespace tn::scan {

namespace {

enum : WORD {
    kIdPort = 140, kIdName, kIdFor,
    kIdWith = 150,
    kIdList = 300, kIdAdd, kIdEdit, kIdRemove, kIdBuiltIn,
};

const HelpAt kHelp{"What each port is for"}, kHelpNew{"New open ports"};

// What an entry can be for: nothing, a plugin, or for Web Consoles, http or https.
struct Use {
    std::string plugin;
    bool https = false;
    std::string label;
};
std::vector<Use> Uses() {
    std::vector<Use> out{{"", false, "(none)"}};
    for (const auto& [id, name] : Plugins()) {
        out.push_back({id, false, id == "webconsoles" ? name + ", http" : name});
        if (id == "webconsoles") out.push_back({id, true, name + ", https"});
    }
    return out;
}

// The modal dialog for one entry.
struct ServiceEditor {
    Service service;
    const std::vector<Service>* all = nullptr;
    int index = -1;  // the entry's position in `all`, or -1 when adding
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Port Service" : L"Edit Port Service",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 212, 92);
        t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 10, 12, 48, 9);
        t.Add(kEditBox, L"", kIdPort, WS_TABSTOP | ES_NUMBER, 62, 10, 40, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Service:", kNoId, SS_LEFT, 10, 30, 48, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 62, 28, 140, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Add hosts &to:", kNoId, SS_LEFT, 10, 48, 48, 9);
        t.Add(kComboBox, L"", kIdFor, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 62, 46, 140, 140);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 90, 70, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 148, 70, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            reinterpret_cast<ServiceEditor*>(lParam)->hwnd = hwnd;
            reinterpret_cast<ServiceEditor*>(lParam)->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<ServiceEditor*>(GetWindowLongPtrW(hwnd, DWLP_USER));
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
        SendDlgItemMessageW(hwnd, kIdName, EM_LIMITTEXT, 60, 0);
        if (service.port) SetText(hwnd, kIdPort, std::to_string(service.port));
        SetText(hwnd, kIdName, service.name);
        int row = 0;
        for (const Use& u : Uses()) {
            SendDlgItemMessageW(hwnd, kIdFor, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(u.label).c_str()));
            if (u.plugin == service.plugin && u.https == (service.https && u.plugin == "webconsoles"))
                SendDlgItemMessageW(hwnd, kIdFor, CB_SETCURSEL, static_cast<WPARAM>(row), 0);
            ++row;
        }
    }

    void OnOk() {
        const std::vector<Use> uses = Uses();
        const LRESULT chosen = std::max<LRESULT>(SendDlgItemMessageW(hwnd, kIdFor, CB_GETCURSEL, 0, 0), 0);
        const Use& use = uses[static_cast<size_t>(chosen)];
        const Service s{std::atoi(GetText(hwnd, kIdPort).c_str()), GetText(hwnd, kIdName), use.plugin, use.https};
        if (const std::string error = ServiceError(s, *all, index); !error.empty()) {
            ErrorBox(hwnd, Utf8ToWide(error), kHelp, L"Network Scanner");
            return;
        }
        service = s;
        EndDialog(hwnd, IDOK);
    }
};

struct ListDialog {
    std::vector<Service> services;
    HWND hwnd = nullptr;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<ListDialog*>(lParam);
            self->hwnd = hwnd;
            CenterOnOwner(hwnd);
            SetColumns(self->List(), {{L"Port", 16}, {L"Service", 48}, {L"Add hosts to", 36}});
            self->Fill(0);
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
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdAdd: self->Edit(-1); return TRUE;
            case kIdEdit:
                if (self->Selected() >= 0) self->Edit(self->Selected());
                return TRUE;
            case kIdRemove: self->Remove(); return TRUE;
            case kIdBuiltIn:  // Cancel still undoes it
                self->services = BuiltInServices();
                self->Fill(0);
                return TRUE;
            case IDHELP: OpenHelp(kHelp); return TRUE;
            case IDOK: EndDialog(hwnd, IDOK); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    HWND List() const { return GetDlgItem(hwnd, kIdList); }
    int Selected() const {
        return static_cast<int>(SendMessageW(List(), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    }
    void Fill(int selected) {
        HWND list = List();
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < services.size(); ++i) {
            const Service& s = services[i];
            const std::string plugin = PluginName(s.plugin) + (s.plugin != "webconsoles" ? "" : s.https ? ", https" : ", http");
            SetRow(list, static_cast<int>(i), {std::to_wstring(s.port), Utf8ToWide(s.name), Utf8ToWide(plugin)});
        }
        SelectRow(list, selected, static_cast<int>(services.size()));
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
        if (index >= static_cast<int>(services.size())) return;
        ServiceEditor editor;
        editor.all = &services;
        editor.index = index;
        if (index >= 0) editor.service = services[static_cast<size_t>(index)];
        if (!editor.Run(hwnd)) return;
        if (index >= 0) services.erase(services.begin() + index);
        const auto place = std::lower_bound(services.begin(), services.end(), editor.service,
                                            [](const Service& a, const Service& b) { return a.port < b.port; });
        Fill(static_cast<int>(services.insert(place, editor.service) - services.begin()));
    }
    void Remove() {
        const int index = Selected();
        if (index < 0 || index >= static_cast<int>(services.size())) return;
        services.erase(services.begin() + index);
        Fill(index);
    }
};

// Which plugin each new port is to be opened with. Several rows can be selected, and are changed together.
struct PortsDialog {
    std::vector<NewPort> ports;
    const std::vector<Service>* services = nullptr;
    HWND hwnd = nullptr;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<PortsDialog*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<PortsDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom != kIdList) return FALSE;
            if (n->code == LVN_ITEMCHANGED) self->ShowChosen();
            return TRUE;
        }
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdWith:
                if (HIWORD(wParam) == CBN_SELCHANGE) self->Choose();
                return TRUE;
            case IDHELP: OpenHelp(kHelpNew); return TRUE;
            case IDOK:
                // A plugin's list of hosts open there would be saved over these without them.
                if (!IsWindowEnabled(plugin::MainWindow())) ErrorBox(hwnd, L"Close the window that is open in Termi-nous first.", kHelpNew, L"Network Scanner");
                else EndDialog(hwnd, IDOK);
                return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    HWND List() const { return GetDlgItem(hwnd, kIdList); }
    int Next(int after) const {
        return static_cast<int>(SendMessageW(List(), LVM_GETNEXTITEM, static_cast<WPARAM>(after), LVNI_SELECTED));
    }
    static size_t UseOf(const NewPort& p) {
        const std::vector<Use> uses = Uses();
        for (size_t i = 0; i < uses.size(); ++i)
            if (uses[i].plugin == p.plugin && (p.plugin != "webconsoles" || uses[i].https == p.https)) return i;
        return 0;
    }
    static std::string Label(const Use& use) { return use.plugin.empty() ? "(don't add)" : use.label; }

    void OnInit() {
        CenterOnOwner(hwnd);
        SetColumns(List(), {{L"Computer", 40}, {L"Open port", 32}, {L"Open with", 28}});
        for (const Use& u : Uses())
            SendDlgItemMessageW(hwnd, kIdWith, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(Label(u)).c_str()));
        const std::vector<Use> uses = Uses();
        for (size_t i = 0; i < ports.size(); ++i) {
            const NewPort& p = ports[i];
            const std::string computer = p.name.empty() || p.name == p.host ? p.host : p.name + " (" + p.host + ")";
            SetRow(List(), static_cast<int>(i), {Utf8ToWide(computer), Utf8ToWide(PortText(p.port, *services)), Utf8ToWide(Label(uses[UseOf(p)]))});
        }
        SelectRow(List(), 0, static_cast<int>(ports.size()));
        ShowChosen();
    }
    // The box shows what the first row selected has.
    void ShowChosen() {
        const int row = Next(-1);
        EnableWindow(GetDlgItem(hwnd, kIdWith), row >= 0);
        if (row >= 0) SendDlgItemMessageW(hwnd, kIdWith, CB_SETCURSEL, UseOf(ports[static_cast<size_t>(row)]), 0);
    }
    void Choose() {
        const LRESULT chosen = SendDlgItemMessageW(hwnd, kIdWith, CB_GETCURSEL, 0, 0);
        if (chosen < 0) return;
        const Use use = Uses()[static_cast<size_t>(chosen)];
        const std::wstring label = Utf8ToWide(Label(use));
        for (int row = Next(-1); row >= 0; row = Next(row)) {
            ports[static_cast<size_t>(row)].plugin = use.plugin;
            ports[static_cast<size_t>(row)].https = use.https;
            ListView_SetItemText(List(), row, 2, const_cast<wchar_t*>(label.c_str()));
        }
    }
};

}  // namespace

bool ChoosePlugins(HWND owner, std::vector<NewPort>& ports, const std::vector<Service>& services) {
    PortsDialog d;
    d.ports = ports;
    d.services = &services;
    TemplateBuilder t(L"Open Ports With", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 320, 190);
    t.Add(kStatic, L"Which &plugin should open each port? Select one or more, then choose below.", kNoId, SS_LEFT, 8, 8, 304, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList, WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 20, 304, 120);
    t.Add(kStatic, L"Open &with:", kNoId, SS_LEFT, 8, 149, 40, 9);
    t.Add(kComboBox, L"", kIdWith, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 50, 147, 140, 140);
    t.Add(kButton, L"&Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 8, 169, 54, 15);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 200, 169, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 258, 169, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<PortsDialog::Proc>,
                                reinterpret_cast<LPARAM>(&d)) != IDOK)
        return false;
    ports = std::move(d.ports);
    return true;
}

bool EditServices(HWND owner, std::vector<Service>& services) {
    ListDialog d;
    d.services = services;
    TemplateBuilder t(L"Port Services", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 300, 216);
    t.Add(kStatic, L"What is &probably on each port. An open port that isn't here is asked for a web page.", kNoId, SS_LEFT, 8, 8, 284, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 20, 216, 168);
    t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 232, 20, 60, 15);
    t.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 232, 39, 60, 15);
    t.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 232, 58, 60, 15);
    t.Add(kButton, L"&Built-in List", kIdBuiltIn, WS_TABSTOP | BS_PUSHBUTTON, 232, 86, 60, 15);
    t.Add(kButton, L"&Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 8, 195, 54, 15);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 180, 195, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 238, 195, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<ListDialog::Proc>,
                                reinterpret_cast<LPARAM>(&d)) != IDOK)
        return false;
    services = std::move(d.services);
    return true;
}

}  // namespace tn::scan
