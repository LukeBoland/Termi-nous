#include "AllHostsDialog.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>
#include <string>
#include <vector>

#include "Config.h"
#include "DialogKit.h"
#include "GuardedProc.h"
#include "HostLookup.h"
#include "Plugins.h"
#include "Timezone.h"

namespace tn {

namespace {

constexpr HelpAt kHelp{"All your hosts in one window"};
constexpr DWORD kDialogStyle = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
constexpr DWORD kListStyle = WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER;

enum : WORD {
    kIdFind = 700,
    kIdHosts,
    kIdAdd,
    kIdEdit,
    kIdRemove,
    kIdPluginSettings,
    kIdCount,
    kIdName = 720,
    kIdAddress,
    kIdProduction,
    kIdTimezone,
    kIdType,
    kIdMac,
    kIdPorts,
    kIdPort,
    kIdPortName,
    kIdSetName,
    kIdSeenBy = 740,  // and those after it, one for each of kSeers
};

struct Seer {
    const char* id;
    const wchar_t* label;
};
constexpr Seer kSeers[] = {
    {"ssh", L"SSH"}, {"telnet", L"Telnet"}, {"ftp", L"FTP"}, {"rdp", L"Remote Desktop"}, {"vnc", L"VNC"}, {"rcon", L"RCON"},
    {"webconsoles", L"Web Consoles"}, {"cloud", L"Cloud && VMs"}, {kMapPlugin, L"Network Map"},
};

std::string PluginLabel(const std::string& id) {
    if (id == "cloud") return "Cloud & VMs";  // && is for a control
    for (const Seer& s : kSeers)
        if (id == s.id) return WideToUtf8(s.label);
    return id;
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// "aa:bb:cc:dd:ee:ff" from any usual way to write it; empty if it isn't one.
std::string MacFrom(const std::string& text) {
    std::string digits, out;
    for (const char c : text) {
        if (std::isxdigit(static_cast<unsigned char>(c))) digits += c;
        else if (std::string(":-. ").find(c) == std::string::npos) return {};
    }
    if (digits.size() != 12) return {};
    for (size_t i = 0; i < 12; i += 2) out += (i ? ":" : "") + Lower(digits.substr(i, 2));
    return out;
}

int Selected(HWND list) { return static_cast<int>(SendMessageW(list, LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED)); }

struct EditBox {
    PluginManager* plugins = nullptr;
    HWND hwnd = nullptr;
    const HostRecord* before = nullptr;  // null for a new one
    HostRecord host;
    std::vector<int> ports;  // the rows

    bool Show(HWND owner) {
        TemplateBuilder t(before ? L"Edit Host" : L"Add Host", kDialogStyle, 0, 0, 340, 302);
        const auto label = [&](const wchar_t* text, short y) { t.Add(kStatic, text, kNoId, SS_LEFT, 10, static_cast<short>(y + 2), 60, 9); };
        label(L"&Name:", 10);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 74, 10, 256, 13, WS_EX_CLIENTEDGE);
        label(L"&Address:", 27);
        t.Add(kEditBox, L"", kIdAddress, WS_TABSTOP | ES_AUTOHSCROLL, 74, 27, 256, 13, WS_EX_CLIENTEDGE);
        label(L"&Timezone:", 44);
        t.Add(kComboBox, L"", kIdTimezone, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 74, 44, 120, 140);
        t.Add(kButton, L"&Production (PROD)", kIdProduction, WS_TABSTOP | (host.productionDiffers ? BS_AUTO3STATE : BS_AUTOCHECKBOX), 204, 45, 126, 11);
        label(L"T&ype:", 61);
        t.Add(kComboBox, L"", kIdType, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 74, 61, 90, 160);
        t.Add(kStatic, L"&MAC address:", kNoId, SS_LEFT, 172, 63, 50, 9);
        t.Add(kEditBox, L"", kIdMac, WS_TABSTOP | ES_AUTOHSCROLL, 224, 61, 106, 13, WS_EX_CLIENTEDGE);

        t.Add(kButton, L"Plugins that can see this host", kNoId, BS_GROUPBOX, 10, 80, 320, 62);
        for (size_t i = 0; i < std::size(kSeers); ++i)
            t.Add(kButton, kSeers[i].label, static_cast<WORD>(kIdSeenBy + i), WS_TABSTOP | BS_AUTOCHECKBOX, static_cast<short>(18 + 104 * (i % 3)),
                  static_cast<short>(92 + 12 * (i / 3)), 100, 10);
        t.Add(kStatic, L"Clearing one hides the host there and keeps its settings.", kNoId, SS_LEFT, 18, 129, 304, 9);

        t.Add(kStatic, L"P&orts:", kNoId, SS_LEFT, 10, 148, 60, 9);
        t.Add(WC_LISTVIEWW, L"", kIdPorts, kListStyle, 10, 158, 320, 82);
        t.Add(kStatic, L"Po&rt:", kNoId, SS_LEFT, 10, 249, 20, 9);
        t.Add(kEditBox, L"", kIdPort, WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL, 32, 247, 38, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Ca&lled:", kNoId, SS_LEFT, 78, 249, 28, 9);
        t.Add(kEditBox, L"", kIdPortName, WS_TABSTOP | ES_AUTOHSCROLL, 108, 247, 158, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Set", kIdSetName, WS_TABSTOP | BS_PUSHBUTTON, 272, 246, 58, 15);

        t.Add(kButton, L"Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 10, 279, 50, 15);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 218, 279, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 276, 279, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>, reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    HWND Item(int id) const { return GetDlgItem(hwnd, id); }

    void Init() {
        CenterOnOwner(hwnd);
        SetText(hwnd, kIdName, host.name);
        SetText(hwnd, kIdAddress, host.host);
        for (const std::string& tz : CommonTimezones()) SendMessageW(Item(kIdTimezone), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(tz).c_str()));
        SetText(hwnd, kIdTimezone, host.timezone);
        EnableComboFilter(Item(kIdTimezone));
        CheckDlgButton(hwnd, kIdProduction, host.productionDiffers ? BST_INDETERMINATE : host.production ? BST_CHECKED : BST_UNCHECKED);
        for (size_t i = 0; i < HostTypes().size(); ++i) {
            SendMessageW(Item(kIdType), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(HostTypes()[i].label).c_str()));
            if (i == 0 || host.type == HostTypes()[i].id) SendMessageW(Item(kIdType), CB_SETCURSEL, i, 0);
        }
        SetText(hwnd, kIdMac, host.mac);
        for (size_t i = 0; i < std::size(kSeers); ++i) CheckDlgButton(hwnd, static_cast<int>(kIdSeenBy + i), host.seenBy.count(kSeers[i].id) ? BST_CHECKED : BST_UNCHECKED);
        // A cloud host needs to know where it runs, which its own window asks.
        const bool cloud = std::any_of(host.uses.begin(), host.uses.end(), [](const HostUse& u) { return u.plugin == "cloud"; });
        EnableWindow(Item(kIdSeenBy + 7), cloud);
        SendMessageW(Item(kIdName), EM_LIMITTEXT, 100, 0);
        SendMessageW(Item(kIdPort), EM_LIMITTEXT, 5, 0);
        SendMessageW(Item(kIdPortName), EM_LIMITTEXT, 100, 0);
        SetColumns(Item(kIdPorts), {{L"Port", 14}, {L"Called", 38}, {L"Used by", 48}});
        ListPorts(0);
    }

    void ListPorts(int select) {
        std::map<int, std::string> used;
        for (const HostUse& u : host.uses)
            if (u.port > 0) used[u.port] += (used[u.port].empty() ? "" : ", ") + PluginLabel(u.plugin) + (u.name == host.name ? "" : " (" + u.name + ")");
        for (const auto& [port, name] : host.portNames) used[port];
        ports.clear();
        SendMessageW(Item(kIdPorts), LVM_DELETEALLITEMS, 0, 0);
        int row = 0;
        for (const auto& [port, by] : used) {
            const auto name = host.portNames.find(port);
            SetRow(Item(kIdPorts), row, {std::to_wstring(port), name == host.portNames.end() ? L"" : Utf8ToWide(name->second), Utf8ToWide(by)});
            ports.push_back(port);
            if (port == select) SelectRow(Item(kIdPorts), row, row + 1);
            ++row;
        }
    }

    // What is typed under the list. False, having said why, if it can't be used.
    bool SetPortName() {
        const std::string text = GetText(hwnd, kIdPort);
        std::string name = GetText(hwnd, kIdPortName);
        if (text.empty() && name.empty()) return true;
        const int port = std::atoi(text.c_str());
        if (port < 1 || port > 65535) {
            ErrorBox(hwnd, L"The port must be between 1 and 65535.", kHelp);
            SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(Item(kIdPort)), TRUE);
            return false;
        }
        std::erase_if(name, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
        if (name.empty()) host.portNames.erase(port);
        else host.portNames[port] = name;
        ListPorts(port);
        return true;
    }

    void Ok() {
        if (!SetPortName()) return;
        host.name = GetText(hwnd, kIdName);
        host.host = GetText(hwnd, kIdAddress);
        host.timezone = GetText(hwnd, kIdTimezone);
        const UINT production = IsDlgButtonChecked(hwnd, kIdProduction);
        if (production != BST_INDETERMINATE) {
            host.production = production == BST_CHECKED;
            host.productionDiffers = false;
        }
        const LRESULT type = SendMessageW(Item(kIdType), CB_GETCURSEL, 0, 0);
        host.type = type > 0 ? HostTypes()[static_cast<size_t>(type)].id : "";
        const std::string mac = GetText(hwnd, kIdMac);
        host.mac = MacFrom(mac);
        host.seenBy.clear();
        for (size_t i = 0; i < std::size(kSeers); ++i)
            if (IsDlgButtonChecked(hwnd, static_cast<int>(kIdSeenBy + i)) == BST_CHECKED) host.seenBy.insert(kSeers[i].id);
        std::string error;
        if (!mac.empty() && host.mac.empty()) error = "A MAC address has six pairs of the digits 0-9 and a-f, such as 00:11:22:33:44:55.";
        // One that is there already may be older than the check.
        else if (!before || host.timezone != before->timezone) error = TypedTimezoneError(host.timezone);
        if (error.empty() && plugins->SaveHostRecord(before, &host, error)) {
            EndDialog(hwnd, IDOK);
            return;
        }
        ErrorBox(hwnd, Utf8ToWide(error), kHelp);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<EditBox*>(lParam);
            self->hwnd = hwnd;
            self->Init();
            return TRUE;
        }
        auto* self = reinterpret_cast<EditBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* n = reinterpret_cast<const NMLISTVIEW*>(lParam);
            if (n->hdr.idFrom != kIdPorts) return FALSE;
            if (n->hdr.code == LVN_ITEMCHANGED && (n->uNewState & LVIS_SELECTED) && n->iItem >= 0 && static_cast<size_t>(n->iItem) < self->ports.size()) {
                const int port = self->ports[static_cast<size_t>(n->iItem)];
                const auto name = self->host.portNames.find(port);
                SetText(hwnd, kIdPort, std::to_string(port));
                SetText(hwnd, kIdPortName, name == self->host.portNames.end() ? "" : name->second);
            } else if (n->hdr.code == NM_DBLCLK) {
                SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(self->Item(kIdPortName)), TRUE);
            }
            return TRUE;
        }
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case IDOK: self->Ok(); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
            case IDHELP: OpenHelp(kHelp); return TRUE;
            case kIdSetName: self->SetPortName(); return TRUE;
        }
        return FALSE;
    }
};

struct HostsBox {
    PluginManager* plugins = nullptr;
    HWND hwnd = nullptr;
    std::vector<HostRecord> hosts;
    std::vector<size_t> shown;  // the rows: which of `hosts` each is

    void Show(HWND owner) {
        TemplateBuilder t(L"All Hosts", kDialogStyle, 0, 0, 480, 280);
        t.Add(kStatic, L"&Find:", kNoId, SS_LEFT, 10, 12, 24, 9);
        t.Add(kEditBox, L"", kIdFind, WS_TABSTOP | ES_AUTOHSCROLL, 36, 10, 180, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"", kIdCount, SS_RIGHT | SS_NOPREFIX, 226, 12, 244, 9);
        t.Add(WC_LISTVIEWW, L"", kIdHosts, kListStyle, 10, 28, 460, 222);
        t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 10, 257, 50, 15);
        t.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_DEFPUSHBUTTON, 64, 257, 50, 15);
        t.Add(kButton, L"&Remove...", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 118, 257, 54, 15);
        t.Add(kButton, L"&Plugin settings...", kIdPluginSettings, WS_TABSTOP | BS_PUSHBUTTON, 176, 257, 76, 15);
        t.Add(kButton, L"Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 362, 257, 50, 15);
        t.Add(kButton, L"Close", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 416, 257, 54, 15);
        DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>, reinterpret_cast<LPARAM>(this));
    }

    HWND Item(int id) const { return GetDlgItem(hwnd, id); }

    static std::string PortsOf(const HostRecord& h) {
        std::map<int, std::string> ports = h.portNames;
        for (const HostUse& u : h.uses)
            if (u.port > 0) ports.emplace(u.port, "");
        std::string out;
        for (const auto& [port, name] : ports) out += (out.empty() ? "" : ", ") + std::to_string(port) + (name.empty() ? "" : " " + name);
        return out;
    }
    static std::string SeenBy(const HostRecord& h) {
        std::string out;
        for (const Seer& s : kSeers)
            if (h.seenBy.count(s.id)) out += (out.empty() ? "" : ", ") + PluginLabel(s.id);
        return out;
    }
    static const char* Production(const HostRecord& h) { return h.productionDiffers ? "In part" : h.production ? "PROD" : ""; }

    const HostRecord* Chosen() const {
        const int row = Selected(Item(kIdHosts));
        return row >= 0 && static_cast<size_t>(row) < shown.size() ? &hosts[shown[static_cast<size_t>(row)]] : nullptr;
    }

    void Read(const std::string& select) {
        hosts = AllHosts(ReadSettingsRoot());
        std::stable_sort(hosts.begin(), hosts.end(), [](const HostRecord& a, const HostRecord& b) { return Lower(a.name) < Lower(b.name); });
        List(select);
    }
    void List(const std::string& select) {
        const HWND list = Item(kIdHosts);
        const std::string find = Lower(GetText(hwnd, kIdFind));
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        shown.clear();
        int chosen = 0;
        for (size_t i = 0; i < hosts.size(); ++i) {
            const HostRecord& h = hosts[i];
            const std::string cells[] = {h.name, h.host, Production(h), h.timezone, SeenBy(h), PortsOf(h)};
            std::string all = h.mac;
            for (const std::string& c : cells) all += "\n" + c;
            for (const HostUse& u : h.uses) all += "\n" + u.name;
            if (Lower(all).find(find) == std::string::npos) continue;
            if (h.name == select) chosen = static_cast<int>(shown.size());
            SetRow(list, static_cast<int>(shown.size()), {Utf8ToWide(cells[0]), Utf8ToWide(cells[1]), Utf8ToWide(cells[2]), Utf8ToWide(cells[3]),
                                                          Utf8ToWide(cells[4]), Utf8ToWide(cells[5])});
            shown.push_back(i);
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        SelectRow(list, chosen, static_cast<int>(shown.size()));
        SetText(hwnd, kIdCount, shown.size() == hosts.size() ? std::to_string(hosts.size()) + (hosts.size() == 1 ? " host" : " hosts")
                                                             : std::to_string(shown.size()) + " of " + std::to_string(hosts.size()) + " hosts");
        Enable();
    }
    void Enable() const {
        for (const int id : {kIdEdit, kIdRemove, kIdPluginSettings}) EnableWindow(Item(id), Chosen() != nullptr);
    }

    void Edit(bool add) {
        const HostRecord* chosen = add ? nullptr : Chosen();
        if (!add && !chosen) return;
        const HostRecord before = chosen ? *chosen : HostRecord{};
        EditBox box;
        box.plugins = plugins;
        box.before = add ? nullptr : &before;
        box.host = before;
        if (add) box.host.seenBy.insert(kMapPlugin);
        if (!box.Show(hwnd)) return;
        if (add) SetDlgItemTextW(hwnd, kIdFind, L"");  // so that it shows
        Read(box.host.name);
    }
    void Remove() {
        const HostRecord* chosen = Chosen();
        if (!chosen) return;
        const HostRecord host = *chosen;
        std::string text = "Remove " + host.name + (host.host.empty() || host.host == host.name ? "" : " (" + host.host + ")") + "?";
        std::string plugins_;
        for (const Seer& s : kSeers) {
            const auto count = std::count_if(host.uses.begin(), host.uses.end(), [&](const HostUse& u) { return u.plugin == s.id; });
            if (count) plugins_ += "\n- " + PluginLabel(s.id) + (count > 1 ? ": " + std::to_string(count) + " entries" : "");
        }
        if (!plugins_.empty()) text += "\n\nThis also removes it, with its settings, from:" + plugins_;
        if (!host.portNames.empty()) text += "\n\nThe names of its ports go too.";
        if (MessageBoxW(hwnd, Utf8ToWide(text).c_str(), L"All Hosts", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        std::string error;
        if (!plugins->SaveHostRecord(&host, nullptr, error)) ErrorBox(hwnd, Utf8ToWide(error), kHelp);
        Read("");
    }
    // The windows of the plugins that have the host: user names, saved passwords and the like are set there.
    void PluginSettings() {
        const HostRecord* chosen = Chosen();
        if (!chosen) return;
        const std::string name = chosen->name;
        const HMENU menu = CreatePopupMenu();
        for (size_t i = 0; i < std::size(kSeers); ++i)
            if (chosen->seenBy.count(kSeers[i].id))
                AppendMenuW(menu, MF_STRING | (plugins->IsLoaded(kSeers[i].id) ? 0u : MF_GRAYED), i + 1, (std::wstring(kSeers[i].label) + L"...").c_str());
        if (GetMenuItemCount(menu) <= 0) AppendMenuW(menu, MF_STRING | MF_GRAYED, 100, L"No plugin sees this host");
        RECT rc{};
        GetWindowRect(Item(kIdPluginSettings), &rc);
        const int id = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_BOTTOMALIGN, rc.left, rc.top, 0, hwnd, nullptr);
        DestroyMenu(menu);
        if (id < 1 || static_cast<size_t>(id) > std::size(kSeers)) return;
        plugins->ShowSettings(kSeers[id - 1].id, hwnd);
        Read(name);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<HostsBox*>(lParam);
            self->hwnd = hwnd;
            CenterOnOwner(hwnd);
            SetColumns(self->Item(kIdHosts), {{L"Name", 20}, {L"Address", 16}, {L"PROD", 7}, {L"Timezone", 14}, {L"Seen by", 22}, {L"Ports", 21}});
            self->Read("");
            return TRUE;
        }
        auto* self = reinterpret_cast<HostsBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom != kIdHosts) return FALSE;
            if (n->code == LVN_ITEMCHANGED) self->Enable();
            else if (n->code == NM_DBLCLK) self->Edit(false);
            else if (n->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE) self->Remove();
            return TRUE;
        }
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdFind:
                if (HIWORD(wParam) == EN_CHANGE) {
                    const HostRecord* chosen = self->Chosen();
                    self->List(chosen ? chosen->name : "");
                }
                return TRUE;
            case kIdAdd: self->Edit(true); return TRUE;
            case kIdEdit: self->Edit(false); return TRUE;
            case kIdRemove: self->Remove(); return TRUE;
            case kIdPluginSettings: self->PluginSettings(); return TRUE;
            case IDHELP: OpenHelp(kHelp); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }
};

}  // namespace

void ShowAllHostsDialog(HWND owner, PluginManager& plugins) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    HostsBox box;
    box.plugins = &plugins;
    box.Show(owner);
}

}  // namespace tn
