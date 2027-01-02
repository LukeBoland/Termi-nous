// The Network Map's dialogs: the controllers, the SNMP sign-in, one device, the names of its ports, and one connection.
#include "../PluginKit.h"
#include "DialogKit.h"
#include "GuardedProc.h"
#include "Netmap.h"
#include "SecretVault.h"

#include <algorithm>
#include <cstdlib>

namespace tn::netmap {

namespace {

enum : WORD {
    kIdList = 300,
    kIdAdd,
    kIdEdit,
    kIdRemove,
    kIdType,
    kIdName,
    kIdAddress,
    kIdOmadacId,
    kIdClientId,
    kIdSecret,
    kIdChooseSecret,
    kIdForget,
    kIdHint,
    kIdVersion,
    kIdPort,
    kIdCommunity,
    kIdChooseCommunity,
    kIdUser,
    kIdAuth,
    kIdAuthFrom,
    kIdChooseAuth,
    kIdPrivacy,
    kIdPrivacyFrom,
    kIdChoosePrivacy,
    kIdKind,
    kIdMac,
    kIdSpeed,
    kIdPortHere,
    kIdPortThere,
    kIdVlan,
};

constexpr DWORD kDialogStyle = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;

// A dialog that is an object: Init when it opens, Command for its controls.
struct Dialog {
    HWND hwnd = nullptr;
    virtual ~Dialog() = default;
    virtual void Init() = 0;
    virtual bool Command(WORD id, WORD code) = 0;
    virtual bool Notify(const NMHDR*) { return false; }

    bool Run(const TemplateBuilder& t, HWND owner) {
        return DialogBoxIndirectParamW(plugin::Module(), t.get(), owner, GuardedDialogProc<Proc>, reinterpret_cast<LPARAM>(this)) == IDOK;
    }
    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<Dialog*>(lParam);
            self->hwnd = hwnd;
            CenterOnOwner(hwnd);
            self->Init();
            return TRUE;
        }
        auto* self = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) return self->Notify(reinterpret_cast<const NMHDR*>(lParam));
        if (msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return self->Command(LOWORD(wParam), HIWORD(wParam));
    }

    HWND Item(int id) const { return GetDlgItem(hwnd, id); }
    int Chosen(int id) const { return std::max(0, static_cast<int>(SendMessageW(Item(id), CB_GETCURSEL, 0, 0))); }
    void Offer(int id, std::initializer_list<const wchar_t*> choices, int chosen) const {
        for (const wchar_t* c : choices) SendMessageW(Item(id), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(c));
        SendMessageW(Item(id), CB_SETCURSEL, static_cast<WPARAM>(chosen), 0);
    }
    void OfferSaved(int id, const std::string& ref) const {
        for (const std::string& r : ListCredentialRefs()) SendMessageW(Item(id), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(r).c_str()));
        SetText(hwnd, id, ref);
        EnableComboFilter(Item(id));
    }
    void ChooseSaved(int id) const {
        std::string ref = GetText(hwnd, id);
        if (plugin::ChooseSavedPassword(hwnd, ref)) SetText(hwnd, id, ref);
    }
    void Enable(std::initializer_list<int> ids, bool on) const {
        for (const int id : ids) EnableWindow(Item(id), on);
    }
};

// A label and a field of saved passwords with the button that chooses among them.
void AddSaved(TemplateBuilder& t, const wchar_t* label, WORD id, WORD choose, short y) {
    t.Add(kStatic, label, kNoId, SS_LEFT, 10, static_cast<short>(y + 2), 72, 9);
    t.Add(kComboBox, L"", id, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 84, y, 162, 120);
    t.Add(kButton, L"...", choose, WS_TABSTOP | BS_PUSHBUTTON, 248, y, 18, 13);
}

struct ControllerBox : Dialog {
    Controller controller;
    std::vector<Controller> others;

    bool Show(HWND owner, bool isNew) {
        TemplateBuilder t(isNew ? L"Add Controller" : L"Edit Controller", kDialogStyle, 0, 0, 276, 216);
        t.Add(kStatic, L"&Kind:", kNoId, SS_LEFT, 10, 12, 72, 9);
        t.Add(kComboBox, L"", kIdType, WS_TABSTOP | CBS_DROPDOWNLIST, 84, 10, 182, 60);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 30, 72, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 84, 28, 182, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Address:", kNoId, SS_LEFT, 10, 48, 72, 9);
        t.Add(kEditBox, L"", kIdAddress, WS_TABSTOP | ES_AUTOHSCROLL, 84, 46, 182, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Omada ID:", kNoId, SS_LEFT, 10, 66, 72, 9);
        t.Add(kEditBox, L"", kIdOmadacId, WS_TABSTOP | ES_AUTOHSCROLL, 84, 64, 182, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"C&lient ID:", kNoId, SS_LEFT, 10, 84, 72, 9);
        t.Add(kEditBox, L"", kIdClientId, WS_TABSTOP | ES_AUTOHSCROLL, 84, 82, 182, 13, WS_EX_CLIENTEDGE);
        AddSaved(t, L"Key or &secret from:", kIdSecret, kIdChooseSecret, 100);
        t.Add(kStatic, L"", kIdHint, SS_LEFT | SS_NOPREFIX, 84, 117, 182, 50);
        t.Add(kButton, L"&Forget the certificate trusted for it", kIdForget, WS_TABSTOP | BS_AUTOCHECKBOX, 84, 171, 182, 11);
        t.Add(kButton, L"Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 10, 194, 44, 15);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 154, 194, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 212, 194, 54, 15);
        return Run(t, owner);
    }
    void Init() override {
        Offer(kIdType, {L"UniFi Network", L"TP-Link Omada"}, controller.type == Controller::Type::Omada ? 1 : 0);
        SetText(hwnd, kIdName, controller.name);
        SetText(hwnd, kIdAddress, controller.address);
        SetText(hwnd, kIdOmadacId, controller.omadacId);
        SetText(hwnd, kIdClientId, controller.clientId);
        OfferSaved(kIdSecret, controller.secretFrom);
        Enable({kIdForget}, !controller.certificate.empty());
        TypeChanged();
    }
    void TypeChanged() const {
        const bool omada = Chosen(kIdType) == 1;
        Enable({kIdOmadacId, kIdClientId}, omada);
        SetText(hwnd, kIdHint, omada ? "A saved password with the client secret, or with an API key if Client ID is empty. Both, and the Omada ID, are "
                                       "made on the controller under Settings > Platform Integration > Open API. Let it only view."
                                     : "A saved password with an API key, made in UniFi Network under Settings > Control Plane > Integrations. It needs "
                                       "UniFi Network 9 or later.");
    }
    bool Command(WORD id, WORD code) override {
        switch (id) {
            case kIdType:
                if (code == CBN_SELCHANGE) TypeChanged();
                return true;
            case kIdChooseSecret: ChooseSaved(kIdSecret); return true;
            case IDHELP: OpenHelp(HelpAt{"Controllers"}); return true;
            case IDOK: {
                Controller c;
                c.type = Chosen(kIdType) == 1 ? Controller::Type::Omada : Controller::Type::UniFi;
                c.name = GetText(hwnd, kIdName);
                c.address = GetText(hwnd, kIdAddress);
                if (c.type == Controller::Type::Omada) {
                    c.omadacId = GetText(hwnd, kIdOmadacId);
                    c.clientId = GetText(hwnd, kIdClientId);
                }
                c.secretFrom = GetText(hwnd, kIdSecret);
                if (c.name.empty()) c.name = c.type == Controller::Type::Omada ? "Omada" : "UniFi";
                // The certificate trusted is that of one address.
                if (c.address == controller.address && IsDlgButtonChecked(hwnd, kIdForget) != BST_CHECKED) c.certificate = controller.certificate;
                if (const std::string why = ControllerError(c, others); !why.empty()) {
                    ErrorBox(hwnd, Utf8ToWide(why), HelpAt{"Controllers"});
                    return true;
                }
                controller = std::move(c);
                EndDialog(hwnd, IDOK);
                return true;
            }
        }
        return false;
    }
};

struct ControllersBox : Dialog {
    std::vector<Controller> controllers;

    bool Show(HWND owner) {
        TemplateBuilder t(L"Network Map: Controllers", kDialogStyle, 0, 0, 310, 156);
        t.Add(kStatic, L"&Controllers to read devices and connections from:", kNoId, SS_LEFT, 8, 8, 230, 9);
        t.Add(WC_LISTVIEWW, L"", kIdList, WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 19, 230, 108);
        t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 246, 19, 56, 15);
        t.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 246, 38, 56, 15);
        t.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 246, 57, 56, 15);
        t.Add(kButton, L"Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 8, 135, 44, 15);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 190, 135, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 248, 135, 54, 15);
        return Run(t, owner);
    }
    void Init() override {
        SetColumns(Item(kIdList), {{L"Name", 32}, {L"Kind", 29}, {L"Address", 39}});
        Fill(0);
    }
    int Selected() const { return static_cast<int>(SendMessageW(Item(kIdList), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED)); }
    void Fill(int selected) const {
        SendMessageW(Item(kIdList), LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < controllers.size(); ++i)
            SetRow(Item(kIdList), static_cast<int>(i),
                   {Utf8ToWide(controllers[i].name), controllers[i].type == Controller::Type::Omada ? L"TP-Link Omada" : L"UniFi Network",
                    Utf8ToWide(controllers[i].address)});
        SelectRow(Item(kIdList), selected, static_cast<int>(controllers.size()));
        Enable({kIdEdit, kIdRemove}, Selected() >= 0);
    }
    void Edit(int index) {
        ControllerBox box;
        box.others = controllers;
        if (index >= 0) {
            box.controller = controllers[static_cast<size_t>(index)];
            box.others.erase(box.others.begin() + index);
        }
        if (!box.Show(hwnd, index < 0)) return;
        if (index >= 0) controllers[static_cast<size_t>(index)] = box.controller;
        else controllers.push_back(box.controller);
        Fill(index >= 0 ? index : static_cast<int>(controllers.size()) - 1);
    }
    bool Notify(const NMHDR* n) override {
        if (n->idFrom != kIdList) return false;
        if (n->code == LVN_ITEMCHANGED) Enable({kIdEdit, kIdRemove}, Selected() >= 0);
        else if (n->code == NM_DBLCLK && Selected() >= 0) Edit(Selected());
        return true;
    }
    bool Command(WORD id, WORD) override {
        const int at = Selected();
        switch (id) {
            case kIdAdd: Edit(-1); return true;
            case kIdEdit:
                if (at >= 0) Edit(at);
                return true;
            case kIdRemove:
                if (at < 0) return true;
                controllers.erase(controllers.begin() + at);
                Fill(at);
                return true;
            case IDHELP: OpenHelp(HelpAt{"Controllers"}); return true;
            case IDOK: EndDialog(hwnd, IDOK); return true;
        }
        return false;
    }
};

struct SnmpBox : Dialog {
    SnmpSettings settings;

    bool Show(HWND owner) {
        TemplateBuilder t(L"Network Map: SNMP Sign-in", kDialogStyle, 0, 0, 276, 234);
        t.Add(kStatic, L"&Version:", kNoId, SS_LEFT, 10, 12, 72, 9);
        t.Add(kComboBox, L"", kIdVersion, WS_TABSTOP | CBS_DROPDOWNLIST, 84, 10, 100, 60);
        t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 196, 12, 24, 9);
        t.Add(kEditBox, L"", kIdPort, WS_TABSTOP | ES_NUMBER, 222, 10, 44, 13, WS_EX_CLIENTEDGE);
        AddSaved(t, L"&Community from:", kIdCommunity, kIdChooseCommunity, 30);
        t.Add(kStatic, L"&User name:", kNoId, SS_LEFT, 10, 52, 72, 9);
        t.Add(kEditBox, L"", kIdUser, WS_TABSTOP | ES_AUTOHSCROLL, 84, 50, 182, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Authentication:", kNoId, SS_LEFT, 10, 72, 72, 9);
        t.Add(kComboBox, L"", kIdAuth, WS_TABSTOP | CBS_DROPDOWNLIST, 84, 70, 100, 80);
        AddSaved(t, L"Pass&word from:", kIdAuthFrom, kIdChooseAuth, 88);
        t.Add(kStatic, L"P&rivacy:", kNoId, SS_LEFT, 10, 110, 72, 9);
        t.Add(kComboBox, L"", kIdPrivacy, WS_TABSTOP | CBS_DROPDOWNLIST, 84, 108, 100, 80);
        AddSaved(t, L"Password fro&m:", kIdPrivacyFrom, kIdChoosePrivacy, 126);
        t.Add(kStatic,
              L"The community and passwords are kept as saved passwords (Secret Vault, Credential Manager or a password manager). This sign-in is "
              L"used for each device you choose to ask. Version 2c sends the community unprotected, to every one of them: version 3 with "
              L"authentication and privacy doesn't.",
              kNoId, SS_LEFT | SS_NOPREFIX, 10, 148, 256, 50);
        t.Add(kButton, L"Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 10, 212, 44, 15);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 154, 212, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 212, 212, 54, 15);
        return Run(t, owner);
    }
    void Init() override {
        Offer(kIdVersion, {L"2c", L"3"}, settings.version == 3 ? 1 : 0);
        Offer(kIdAuth, {L"None", L"MD5", L"SHA-1", L"SHA-256", L"SHA-512"}, static_cast<int>(settings.auth));
        Offer(kIdPrivacy, {L"None", L"DES", L"AES-128"}, static_cast<int>(settings.privacy));
        SendMessageW(Item(kIdPort), EM_LIMITTEXT, 5, 0);
        SetText(hwnd, kIdPort, std::to_string(settings.port));
        SetText(hwnd, kIdUser, settings.user);
        OfferSaved(kIdCommunity, settings.communityFrom);
        OfferSaved(kIdAuthFrom, settings.authFrom);
        OfferSaved(kIdPrivacyFrom, settings.privacyFrom);
        Update();
    }
    void Update() const {
        const bool three = Chosen(kIdVersion) == 1, auth = three && Chosen(kIdAuth) > 0, privacy = auth && Chosen(kIdPrivacy) > 0;
        Enable({kIdCommunity, kIdChooseCommunity}, !three);
        Enable({kIdUser, kIdAuth}, three);
        Enable({kIdAuthFrom, kIdChooseAuth, kIdPrivacy}, auth);
        Enable({kIdPrivacyFrom, kIdChoosePrivacy}, privacy);
    }
    bool Command(WORD id, WORD code) override {
        switch (id) {
            case kIdVersion:
            case kIdAuth:
            case kIdPrivacy:
                if (code == CBN_SELCHANGE) Update();
                return true;
            case kIdChooseCommunity: ChooseSaved(kIdCommunity); return true;
            case kIdChooseAuth: ChooseSaved(kIdAuthFrom); return true;
            case kIdChoosePrivacy: ChooseSaved(kIdPrivacyFrom); return true;
            case IDHELP: OpenHelp(HelpAt{"SNMP"}); return true;
            case IDOK: {
                SnmpSettings s;
                s.version = Chosen(kIdVersion) == 1 ? 3 : 2;
                s.port = std::atoi(GetText(hwnd, kIdPort).c_str());
                if (s.version == 2) {
                    s.communityFrom = GetText(hwnd, kIdCommunity);
                } else {
                    s.user = GetText(hwnd, kIdUser);
                    s.auth = static_cast<Auth>(Chosen(kIdAuth));
                    if (s.auth != Auth::None) {
                        s.authFrom = GetText(hwnd, kIdAuthFrom);
                        s.privacy = static_cast<Privacy>(Chosen(kIdPrivacy));
                        if (s.privacy != Privacy::None) s.privacyFrom = GetText(hwnd, kIdPrivacyFrom);
                    }
                }
                if (const std::string why = SnmpSettingsError(s); !why.empty()) {
                    ErrorBox(hwnd, Utf8ToWide(why), HelpAt{"SNMP"});
                    return true;
                }
                settings = std::move(s);
                EndDialog(hwnd, IDOK);
                return true;
            }
        }
        return false;
    }
};

struct DeviceBox : Dialog {
    Device device;

    bool Show(HWND owner, bool isNew) {
        TemplateBuilder t(isNew ? L"Add Device" : L"Edit Device", kDialogStyle, 0, 0, 250, 132);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 60, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 74, 10, 166, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Kind:", kNoId, SS_LEFT, 10, 30, 60, 9);
        t.Add(kComboBox, L"", kIdKind, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 74, 28, 166, 140);
        t.Add(kStatic, L"&Address:", kNoId, SS_LEFT, 10, 48, 60, 9);
        t.Add(kEditBox, L"", kIdAddress, WS_TABSTOP | ES_AUTOHSCROLL, 74, 46, 166, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&MAC address:", kNoId, SS_LEFT, 10, 66, 60, 9);
        t.Add(kEditBox, L"", kIdMac, WS_TABSTOP | ES_AUTOHSCROLL, 74, 64, 166, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic,
              device.lookup.empty() ? L"The address and MAC address can be left empty, such as for a switch that has none."
                                    : L"The name and address are changed in All Hosts, in the command palette.",
              kNoId, SS_LEFT, 74, 81, 166, 20);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 128, 110, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 186, 110, 54, 15);
        return Run(t, owner);
    }
    void Init() override {
        int chosen = 0;
        for (size_t i = 0; i < Kinds().size(); ++i) {
            SendMessageW(Item(kIdKind), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(Kinds()[i].label).c_str()));
            if (Kinds()[i].kind == device.kind) chosen = static_cast<int>(i);
        }
        SendMessageW(Item(kIdKind), CB_SETCURSEL, static_cast<WPARAM>(chosen), 0);
        SetText(hwnd, kIdName, device.lookup.empty() ? device.name : device.lookup);
        SetText(hwnd, kIdAddress, device.host);
        SetText(hwnd, kIdMac, device.mac);
        Enable({kIdName, kIdAddress}, device.lookup.empty());
    }
    bool Command(WORD id, WORD) override {
        if (id != IDOK) return false;
        Device d = device;
        if (d.lookup.empty()) {
            d.name = CleanText(GetText(hwnd, kIdName));
            d.host = GetText(hwnd, kIdAddress);
            scan::Target target;
            std::string why;
            if (!d.host.empty() && !scan::ParseHost(d.host, target, why)) {
                ErrorBox(hwnd, Utf8ToWide(why), HelpAt{"Devices"});
                return true;
            }
            if (d.name.empty() && d.host.empty()) {
                ErrorBox(hwnd, L"Give the device a name, or an address.", HelpAt{"Devices"});
                return true;
            }
            if (d.name != device.name) d.nameByHand = !d.name.empty();
        }
        const std::string mac = GetText(hwnd, kIdMac);
        d.mac = CleanMac(mac);
        if (!mac.empty() && d.mac.empty()) {
            ErrorBox(hwnd, L"A MAC address has six pairs of the digits 0-9 and a-f, such as 00:11:22:33:44:55.", HelpAt{"Devices"});
            return true;
        }
        if (d.mac != device.mac) d.macByHand = !d.mac.empty();
        d.kind = Kinds()[static_cast<size_t>(Chosen(kIdKind))].kind;
        // "Not known" gives it back to what the sources say.
        if (d.kind != device.kind) d.kindByHand = d.kind != Kind::Unknown;
        device = std::move(d);
        EndDialog(hwnd, IDOK);
        return true;
    }
};

struct PortNamesBox : Dialog {
    std::string device;
    std::vector<std::pair<int, std::string>> ports;  // and what each is found to be
    std::map<int, std::string> names;

    bool Show(HWND owner) {
        const std::wstring title = L"&Ports of " + Utf8ToWide(device) + L":";
        TemplateBuilder t(L"Name Ports", kDialogStyle, 0, 0, 290, 190);
        t.Add(kStatic, title.c_str(), kNoId, SS_LEFT | SS_ENDELLIPSIS, 10, 8, 270, 9);
        t.Add(WC_LISTVIEWW, L"", kIdList, WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 10, 19, 270, 108);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 136, 40, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 52, 134, 228, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"For the port chosen above. Leave it empty for what was found.", kNoId, SS_LEFT, 52, 151, 228, 9);
        t.Add(kButton, L"Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 10, 168, 50, 15);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 168, 168, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 226, 168, 54, 15);
        return Run(t, owner);
    }
    int Selected() const { return static_cast<int>(SendMessageW(Item(kIdList), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED)); }
    std::string NameAt(int row) const {
        const auto it = names.find(ports[static_cast<size_t>(row)].first);
        return it == names.end() ? "" : it->second;
    }
    void Init() override {
        SendMessageW(Item(kIdName), EM_LIMITTEXT, 100, 0);
        SetColumns(Item(kIdList), {{L"Port", 15}, {L"Name", 45}, {L"Found", 40}});
        for (size_t i = 0; i < ports.size(); ++i)
            SetRow(Item(kIdList), static_cast<int>(i), {std::to_wstring(ports[i].first), Utf8ToWide(NameAt(static_cast<int>(i))), Utf8ToWide(ports[i].second)});
        SelectRow(Item(kIdList), 0, static_cast<int>(ports.size()));
    }
    bool Notify(const NMHDR* n) override {
        if (n->idFrom != kIdList) return false;
        const int row = Selected();
        if (n->code == LVN_ITEMCHANGED) {
            Enable({kIdName}, row >= 0);
            if (row >= 0 && CleanText(GetText(hwnd, kIdName)) != NameAt(row)) SetText(hwnd, kIdName, NameAt(row));
        } else if (n->code == NM_DBLCLK && row >= 0) {
            SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(Item(kIdName)), TRUE);
        }
        return true;
    }
    bool Command(WORD id, WORD code) override {
        if (id == kIdName && code == EN_CHANGE) {
            const int row = Selected();
            if (row < 0) return true;
            const std::string name = CleanText(GetText(hwnd, kIdName));
            if (name == NameAt(row)) return true;
            const int port = ports[static_cast<size_t>(row)].first;
            if (name.empty()) names.erase(port);
            else names[port] = name;
            std::wstring text = Utf8ToWide(name);
            LVITEMW item{};
            item.iSubItem = 1;
            item.pszText = text.data();
            SendMessageW(Item(kIdList), LVM_SETITEMTEXTW, static_cast<WPARAM>(row), reinterpret_cast<LPARAM>(&item));
            return true;
        }
        if (id == IDHELP) {
            OpenHelp(HelpAt{"Names of ports"});
            return true;
        }
        if (id != IDOK) return false;
        EndDialog(hwnd, IDOK);
        return true;
    }
};

struct ConnectionBox : Dialog {
    std::string a, b;
    Link reported, mine;
    std::vector<int> speeds = {0, 10, 100, 1000, 2500, 5000, 10000, 25000, 40000, 100000};

    bool Show(HWND owner) {
        const std::wstring here = L"Port of " + Utf8ToWide(a) + L":", there = L"Port of " + Utf8ToWide(b) + L":";
        TemplateBuilder t(L"Edit Connection", kDialogStyle, 0, 0, 270, 152);
        const auto label = [&](const wchar_t* text, short y, DWORD more = 0) { t.Add(kStatic, text, kNoId, SS_LEFT | SS_ENDELLIPSIS | more, 10, y, 106, 9); };
        label(L"&Type:", 12);
        t.Add(kComboBox, L"", kIdType, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 120, 10, 140, 100);
        label(L"&Speed:", 30);
        t.Add(kComboBox, L"", kIdSpeed, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 120, 28, 140, 140);
        label(L"&VLAN (1-4094, or trunk):", 48);
        t.Add(kEditBox, L"", kIdVlan, WS_TABSTOP | ES_AUTOHSCROLL, 120, 46, 140, 13, WS_EX_CLIENTEDGE);
        label(here.c_str(), 66, SS_NOPREFIX);
        t.Add(kEditBox, L"", kIdPortHere, WS_TABSTOP | ES_AUTOHSCROLL, 120, 64, 140, 13, WS_EX_CLIENTEDGE);
        label(there.c_str(), 84, SS_NOPREFIX);
        t.Add(kEditBox, L"", kIdPortThere, WS_TABSTOP | ES_AUTOHSCROLL, 120, 82, 140, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"What you set here goes before what Refresh finds. Leave the rest as it is.", kNoId, SS_LEFT, 120, 100, 140, 20);
        t.Add(kButton, L"Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 10, 130, 50, 15);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 148, 130, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 206, 130, 54, 15);
        return Run(t, owner);
    }
    void Init() override {
        const auto unset = [](const std::string& found) { return Utf8ToWide(found.empty() ? "Not known" : "As found: " + found); };
        const std::wstring type = unset(reported.medium == Medium::Unknown ? "" : MediumLabel(reported.medium)), speed = unset(SpeedText(reported.speed));
        Offer(kIdType, {type.c_str(), L"Copper", L"Fibre", L"Wireless"}, static_cast<int>(mine.medium));
        if (std::find(speeds.begin(), speeds.end(), mine.speed) == speeds.end()) speeds.push_back(mine.speed);  // typed in the settings file
        for (const int s : speeds) SendMessageW(Item(kIdSpeed), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>((s ? Utf8ToWide(SpeedText(s)) : speed).c_str()));
        SendMessageW(Item(kIdSpeed), CB_SETCURSEL, static_cast<WPARAM>(std::find(speeds.begin(), speeds.end(), mine.speed) - speeds.begin()), 0);
        const auto typed = [](int vlan) { return !vlan ? std::string() : vlan == kTrunk ? "trunk" : std::to_string(vlan); };
        const auto port = [&](int id, const std::string& set, const std::string& found) {
            SetText(hwnd, id, set);
            SendMessageW(Item(id), EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>((found.empty() ? std::wstring(L"Not known") : unset(found)).c_str()));
        };
        port(kIdVlan, typed(mine.vlan), typed(reported.vlan));
        port(kIdPortHere, mine.port, reported.port);
        port(kIdPortThere, mine.farPort, reported.farPort);
    }
    bool Command(WORD id, WORD) override {
        if (id == IDHELP) {
            OpenHelp(HelpAt{"Connections"});
            return true;
        }
        if (id != IDOK) return false;
        int vlan = 0;
        if (!ParseVlan(GetText(hwnd, kIdVlan), vlan)) {
            ErrorBox(hwnd, L"A VLAN is a number from 1 to 4094. Type trunk for a connection that carries several, or leave it empty.", HelpAt{"Connections"});
            SetFocus(Item(kIdVlan));
            return true;
        }
        mine.vlan = vlan;
        mine.medium = static_cast<Medium>(Chosen(kIdType));
        mine.speed = speeds[static_cast<size_t>(Chosen(kIdSpeed))];
        mine.port = CleanPort(GetText(hwnd, kIdPortHere));
        mine.farPort = CleanPort(GetText(hwnd, kIdPortThere));
        EndDialog(hwnd, IDOK);
        return true;
    }
};

void InitControls() {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
}

}  // namespace

bool ShowControllersDialog(HWND owner, std::vector<Controller>& controllers) {
    const InBox open;
    InitControls();
    ControllersBox box;
    box.controllers = controllers;
    if (!box.Show(owner)) return false;
    controllers = std::move(box.controllers);
    return true;
}

bool ShowSnmpDialog(HWND owner, SnmpSettings& settings) {
    const InBox open;
    InitControls();
    SnmpBox box;
    box.settings = settings;
    if (!box.Show(owner)) return false;
    settings = std::move(box.settings);
    return true;
}

bool ShowDeviceDialog(HWND owner, Device& device, bool isNew) {
    const InBox open;
    InitControls();
    DeviceBox box;
    box.device = device;
    if (!box.Show(owner, isNew)) return false;
    device = std::move(box.device);
    return true;
}

bool ShowPortNamesDialog(HWND owner, const std::string& device, const std::map<int, std::string>& found, std::map<int, std::string>& names) {
    const InBox open;
    InitControls();
    PortNamesBox box;
    box.device = device;
    box.ports.assign(found.begin(), found.end());
    box.names = names;
    if (!box.Show(owner)) return false;
    names = std::move(box.names);
    return true;
}

bool ShowConnectionDialog(HWND owner, const std::string& a, const std::string& b, const Link& reported, Link& mine) {
    const InBox open;
    InitControls();
    ConnectionBox box;
    box.a = a;
    box.b = b;
    box.reported = reported;
    box.mine = mine;
    if (!box.Show(owner)) return false;
    mine = std::move(box.mine);
    return true;
}

}  // namespace tn::netmap
