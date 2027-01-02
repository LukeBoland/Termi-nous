#include "CloudDialog.h"

#include <algorithm>
#include <commctrl.h>

#include "DialogKit.h"
#include "Timezone.h"
#include "Utf.h"
#include "GuardedProc.h"

#pragma comment(lib, "comctl32.lib")

namespace tn::cloud {

namespace {

enum : WORD {
    // Host editor
    kIdProvider = 140, kIdName, kIdTarget, kIdProfile, kIdRegion, kIdResourceGroup, kIdUser,
    kIdTimezone, kIdSuggestTz, kIdProduction,
    kIdProfileLabel, kIdRegionLabel, kIdRgLabel, kIdUserLabel, kIdBastion, kIdResourceId,
    // Main settings window
    kIdHosts = 300, kIdHostAdd, kIdHostEdit, kIdHostRemove, kIdMarkDiscovered,
    kIdScopes = 320, kIdScopeAdd, kIdScopeEdit, kIdScopeRemove,
    // Discovered picker
    kIdDiscoveredList = 340,
};

constexpr Provider kAllProviders[] = {Provider::AwsSsm, Provider::Azure, Provider::GcpIap, Provider::HyperV};
constexpr Provider kScopeProviders[] = {Provider::AwsSsm, Provider::Azure, Provider::GcpIap};

struct HostEditor {
    CloudHost host;
    const std::vector<CloudHost>* all = nullptr;
    int index = -1;
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Cloud / VM Host" : L"Edit Cloud / VM Host",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 260, 248);
        const DWORD combo = WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST;
        const DWORD editCombo = WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL;
        t.Add(kStatic, L"Pro&vider:", kNoId, SS_LEFT, 10, 12, 62, 9);
        t.Add(kComboBox, L"", kIdProvider, combo, 76, 10, 174, 90);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 30, 62, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 76, 28, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Target / ID:", kNoId, SS_LEFT, 10, 48, 62, 9);
        t.Add(kEditBox, L"", kIdTarget, WS_TABSTOP | ES_AUTOHSCROLL, 76, 46, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Profile:", kIdProfileLabel, SS_LEFT, 10, 66, 62, 9);
        t.Add(kEditBox, L"", kIdProfile, WS_TABSTOP | ES_AUTOHSCROLL, 76, 64, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Region / Zone:", kIdRegionLabel, SS_LEFT, 10, 84, 62, 9);
        t.Add(kEditBox, L"", kIdRegion, WS_TABSTOP | ES_AUTOHSCROLL, 76, 82, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Resource &group:", kIdRgLabel, SS_LEFT, 10, 102, 62, 9);
        t.Add(kEditBox, L"", kIdResourceGroup, WS_TABSTOP | ES_AUTOHSCROLL, 76, 100, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&User:", kIdUserLabel, SS_LEFT, 10, 120, 62, 9);
        t.Add(kEditBox, L"", kIdUser, WS_TABSTOP | ES_AUTOHSCROLL, 76, 118, 174, 13, WS_EX_CLIENTEDGE);
        // Azure only: the Bastion to go through (else the global one, or the one found in the VM's network), and the
        // VM's full resource ID, which Bastion sessions use.
        t.Add(kStatic, L"&Bastion:", kNoId, SS_LEFT, 10, 138, 62, 9);
        t.Add(kEditBox, L"", kIdBastion, WS_TABSTOP | ES_AUTOHSCROLL, 76, 136, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Resource &ID:", kNoId, SS_LEFT, 10, 156, 62, 9);
        t.Add(kEditBox, L"", kIdResourceId, WS_TABSTOP | ES_AUTOHSCROLL, 76, 154, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Time&zone:", kNoId, SS_LEFT, 10, 174, 62, 9);
        t.Add(kComboBox, L"", kIdTimezone, editCombo, 76, 172, 124, 120);
        t.Add(kButton, L"&Auto", kIdSuggestTz, WS_TABSTOP | BS_PUSHBUTTON, 204, 171, 46, 14);
        t.Add(kButton, L"Production s&ystem (show warning banner)", kIdProduction, WS_TABSTOP | BS_AUTOCHECKBOX,
              10, 194, 240, 11);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 138, 224, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 196, 224, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<HostEditor*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<HostEditor*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        const WORD id = LOWORD(wParam);
        if (id == kIdProvider && HIWORD(wParam) == CBN_SELCHANGE) {
            self->UpdateProviderLabels();
            return TRUE;
        }
        if (id == kIdSuggestTz) {
            const std::string tz = TimezoneForCloudRegion(GetText(hwnd, kIdRegion));
            if (!tz.empty()) SetText(hwnd, kIdTimezone, tz);
            else ErrorBox(hwnd, L"No automatic timezone mapping found for that region. Pick or type one.", HelpAt{"Each saved host"}, L"Cloud & VMs", MB_ICONINFORMATION);
            return TRUE;
        }
        if (id == IDOK) { self->OnOk(); return TRUE; }
        if (id == IDCANCEL) { EndDialog(hwnd, IDCANCEL); return TRUE; }
        return FALSE;
    }

    Provider SelectedProvider() const {
        const LRESULT i = SendDlgItemMessageW(hwnd, kIdProvider, CB_GETCURSEL, 0, 0);
        return i >= 0 && i < static_cast<LRESULT>(std::size(kAllProviders)) ? kAllProviders[i] : Provider::AwsSsm;
    }

    void UpdateProviderLabels() {
        const Provider p = SelectedProvider();
        const wchar_t* profLbl = p == Provider::AwsSsm ? L"AWS &profile:"
                               : p == Provider::Azure  ? L"&Subscription:"
                               : p == Provider::GcpIap ? L"GCP &project:"
                                                       : L"&Profile (n/a):";
        const wchar_t* regLbl = p == Provider::AwsSsm ? L"AWS &region:"
                              : p == Provider::Azure  ? L"&Location:"
                              : p == Provider::GcpIap ? L"GCP &zone:"
                                                      : L"&Region (n/a):";
        SetDlgItemTextW(hwnd, kIdProfileLabel, profLbl);
        SetDlgItemTextW(hwnd, kIdRegionLabel, regLbl);
        const bool isCloud = p != Provider::HyperV;
        const bool isAzure = p == Provider::Azure;
        EnableWindow(GetDlgItem(hwnd, kIdProfile), isCloud);
        EnableWindow(GetDlgItem(hwnd, kIdRegion), isCloud);
        EnableWindow(GetDlgItem(hwnd, kIdSuggestTz), isCloud);
        EnableWindow(GetDlgItem(hwnd, kIdResourceGroup), isAzure);
        EnableWindow(GetDlgItem(hwnd, kIdUser), isAzure);
        EnableWindow(GetDlgItem(hwnd, kIdBastion), isAzure);
        EnableWindow(GetDlgItem(hwnd, kIdResourceId), isAzure);
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        int sel = 0;
        for (size_t i = 0; i < std::size(kAllProviders); ++i) {
            SendDlgItemMessageW(hwnd, kIdProvider, CB_ADDSTRING, 0,
                                reinterpret_cast<LPARAM>(Utf8ToWide(ProviderLabel(kAllProviders[i])).c_str()));
            if (kAllProviders[i] == host.provider) sel = static_cast<int>(i);
        }
        SendDlgItemMessageW(hwnd, kIdProvider, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
        SetText(hwnd, kIdName, host.name);
        SetText(hwnd, kIdTarget, host.target);
        SetText(hwnd, kIdProfile, host.profile);
        SetText(hwnd, kIdRegion, host.region);
        SetText(hwnd, kIdResourceGroup, host.resourceGroup);
        SetText(hwnd, kIdUser, host.user);
        SetText(hwnd, kIdBastion, host.bastion);
        SetText(hwnd, kIdResourceId, host.resourceId);
        for (const std::string& tz : CommonTimezones())
            SendDlgItemMessageW(hwnd, kIdTimezone, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(tz).c_str()));
        SetText(hwnd, kIdTimezone, host.timezone);
        EnableComboFilter(GetDlgItem(hwnd, kIdTimezone));
        CheckDlgButton(hwnd, kIdProduction, host.production ? BST_CHECKED : BST_UNCHECKED);
        UpdateProviderLabels();
    }

    void OnOk() {
        CloudHost h = host;
        h.provider = SelectedProvider();
        h.name = GetText(hwnd, kIdName);
        h.target = GetText(hwnd, kIdTarget);
        h.profile = h.provider == Provider::HyperV ? std::string() : GetText(hwnd, kIdProfile);
        h.region = h.provider == Provider::HyperV ? std::string() : GetText(hwnd, kIdRegion);
        h.resourceGroup = h.provider == Provider::Azure ? GetText(hwnd, kIdResourceGroup) : std::string();
        h.user = h.provider == Provider::Azure ? GetText(hwnd, kIdUser) : std::string();
        h.bastion = h.provider == Provider::Azure ? GetText(hwnd, kIdBastion) : std::string();
        h.resourceId = h.provider == Provider::Azure ? GetText(hwnd, kIdResourceId) : std::string();
        h.timezone = GetText(hwnd, kIdTimezone);
        h.production = IsDlgButtonChecked(hwnd, kIdProduction) == BST_CHECKED;
        if (h.name.empty()) h.name = h.target;
        std::string error = ValidateCloudHost(h);
        if (error.empty()) error = TypedTimezoneError(h.timezone);
        for (size_t i = 0; error.empty() && all && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].provider == h.provider && (*all)[i].name == h.name)
                error = "There is already a saved host called \"" + h.name + "\" for " + ProviderLabel(h.provider) + ".";
        }
        if (!error.empty()) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Each saved host"}, L"Cloud & VMs");
            return;
        }
        host = h;
        EndDialog(hwnd, IDOK);
    }
};

struct ScopeEditor {
    CloudScope scope;
    int index = -1;
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Cloud Profile / Region Scope" : L"Edit Cloud Profile / Region Scope",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 260, 152);
        const DWORD combo = WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST;
        const DWORD editCombo = WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL;
        t.Add(kStatic, L"Pro&vider:", kNoId, SS_LEFT, 10, 12, 62, 9);
        t.Add(kComboBox, L"", kIdProvider, combo, 76, 10, 174, 80);
        t.Add(kStatic, L"&Profile:", kIdProfileLabel, SS_LEFT, 10, 30, 62, 9);
        t.Add(kEditBox, L"", kIdProfile, WS_TABSTOP | ES_AUTOHSCROLL, 76, 28, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Region / Zone:", kIdRegionLabel, SS_LEFT, 10, 48, 62, 9);
        t.Add(kEditBox, L"", kIdRegion, WS_TABSTOP | ES_AUTOHSCROLL, 76, 46, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Time&zone:", kNoId, SS_LEFT, 10, 66, 62, 9);
        t.Add(kComboBox, L"", kIdTimezone, editCombo, 76, 64, 124, 120);
        t.Add(kButton, L"&Auto", kIdSuggestTz, WS_TABSTOP | BS_PUSHBUTTON, 204, 63, 46, 14);
        t.Add(kButton, L"P&roduction scope (mark all discovered hosts as Production)", kIdProduction,
              WS_TABSTOP | BS_AUTOCHECKBOX, 10, 88, 240, 11);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 138, 128, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 196, 128, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<ScopeEditor*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<ScopeEditor*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        const WORD id = LOWORD(wParam);
        if (id == kIdProvider && HIWORD(wParam) == CBN_SELCHANGE) {
            self->UpdateLabels();
            return TRUE;
        }
        if (id == kIdSuggestTz) {
            const std::string tz = TimezoneForCloudRegion(GetText(hwnd, kIdRegion));
            if (!tz.empty()) SetText(hwnd, kIdTimezone, tz);
            else ErrorBox(hwnd, L"No automatic timezone mapping found for that region. Pick or type one.", HelpAt{"Each scope"}, L"Cloud & VMs", MB_ICONINFORMATION);
            return TRUE;
        }
        if (id == IDOK) { self->OnOk(); return TRUE; }
        if (id == IDCANCEL) { EndDialog(hwnd, IDCANCEL); return TRUE; }
        return FALSE;
    }

    Provider SelectedProvider() const {
        const LRESULT i = SendDlgItemMessageW(hwnd, kIdProvider, CB_GETCURSEL, 0, 0);
        return i >= 0 && i < static_cast<LRESULT>(std::size(kScopeProviders)) ? kScopeProviders[i] : Provider::AwsSsm;
    }

    void UpdateLabels() {
        const Provider p = SelectedProvider();
        SetDlgItemTextW(hwnd, kIdProfileLabel, p == Provider::AwsSsm ? L"AWS &profile:"
                                             : p == Provider::Azure  ? L"&Subscription:"
                                                                     : L"GCP &project:");
        SetDlgItemTextW(hwnd, kIdRegionLabel, p == Provider::AwsSsm ? L"AWS &region:"
                                            : p == Provider::Azure  ? L"&Location filter:"
                                                                    : L"GCP &zone/region:");
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        int sel = 0;
        for (size_t i = 0; i < std::size(kScopeProviders); ++i) {
            SendDlgItemMessageW(hwnd, kIdProvider, CB_ADDSTRING, 0,
                                reinterpret_cast<LPARAM>(Utf8ToWide(ProviderLabel(kScopeProviders[i])).c_str()));
            if (kScopeProviders[i] == scope.provider) sel = static_cast<int>(i);
        }
        SendDlgItemMessageW(hwnd, kIdProvider, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
        SetText(hwnd, kIdProfile, scope.profile);
        SetText(hwnd, kIdRegion, scope.region);
        for (const std::string& tz : CommonTimezones())
            SendDlgItemMessageW(hwnd, kIdTimezone, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(tz).c_str()));
        SetText(hwnd, kIdTimezone, scope.timezone);
        EnableComboFilter(GetDlgItem(hwnd, kIdTimezone));
        CheckDlgButton(hwnd, kIdProduction, scope.production ? BST_CHECKED : BST_UNCHECKED);
        UpdateLabels();
    }

    void OnOk() {
        CloudScope s;
        s.provider = SelectedProvider();
        s.profile = GetText(hwnd, kIdProfile);
        s.region = GetText(hwnd, kIdRegion);
        s.timezone = GetText(hwnd, kIdTimezone);
        s.production = IsDlgButtonChecked(hwnd, kIdProduction) == BST_CHECKED;
        std::string err = ValidateCloudScope(s);
        if (err.empty()) err = TypedTimezoneError(s.timezone);
        if (!err.empty()) {
            ErrorBox(hwnd, Utf8ToWide(err), HelpAt{"Each scope"}, L"Cloud & VMs");
            return;
        }
        scope = s;
        EndDialog(hwnd, IDOK);
    }
};

struct DiscoveredPicker {
    const std::vector<CloudTarget>* discovered = nullptr;
    int chosen = -1;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<DiscoveredPicker*>(lParam);
            CenterOnOwner(hwnd);
            for (const CloudTarget& t : *self->discovered) {
                const std::string label = t.displayName + (t.production ? " [PROD]" : "");
                SendDlgItemMessageW(hwnd, kIdDiscoveredList, LB_ADDSTRING, 0,
                                    reinterpret_cast<LPARAM>(Utf8ToWide(label).c_str()));
            }
            if (!self->discovered->empty()) SendDlgItemMessageW(hwnd, kIdDiscoveredList, LB_SETCURSEL, 0, 0);
            SetFocus(GetDlgItem(hwnd, kIdDiscoveredList));
            return FALSE;
        }
        auto* self = reinterpret_cast<DiscoveredPicker*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK || (LOWORD(wParam) == kIdDiscoveredList && HIWORD(wParam) == LBN_DBLCLK)) {
            self->chosen = static_cast<int>(SendDlgItemMessageW(hwnd, kIdDiscoveredList, LB_GETCURSEL, 0, 0));
            if (self->chosen >= 0) EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
};

struct SettingsDialog {
    CloudSettings settings;
    const std::vector<CloudTarget>* discovered = nullptr;
    HWND hwnd = nullptr;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<SettingsDialog*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom == kIdHosts) {
                if (n->code == LVN_ITEMCHANGED) self->UpdateButtons();
                else if (n->code == NM_DBLCLK && self->Selected(kIdHosts) >= 0) self->EditHost(self->Selected(kIdHosts));
                else if (n->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE)
                    self->RemoveHost();
                return TRUE;
            }
            if (n->idFrom == kIdScopes) {
                if (n->code == LVN_ITEMCHANGED) self->UpdateButtons();
                else if (n->code == NM_DBLCLK && self->Selected(kIdScopes) >= 0) self->EditScope(self->Selected(kIdScopes));
                else if (n->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE)
                    self->RemoveScope();
                return TRUE;
            }
        }
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdHostAdd: self->EditHost(-1); return TRUE;
            case kIdHostEdit:
                if (self->Selected(kIdHosts) >= 0) self->EditHost(self->Selected(kIdHosts));
                return TRUE;
            case kIdHostRemove: self->RemoveHost(); return TRUE;
            case kIdMarkDiscovered: self->MarkDiscovered(); return TRUE;
            case kIdScopeAdd: self->EditScope(-1); return TRUE;
            case kIdScopeEdit:
                if (self->Selected(kIdScopes) >= 0) self->EditScope(self->Selected(kIdScopes));
                return TRUE;
            case kIdScopeRemove: self->RemoveScope(); return TRUE;
            case IDOK: EndDialog(hwnd, IDOK); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    int Selected(int id) const {
        return static_cast<int>(SendDlgItemMessageW(hwnd, id, LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        HWND hosts = GetDlgItem(hwnd, kIdHosts);
        SetColumns(hosts, {{L"Name", 20}, {L"Provider", 13}, {L"Profile/Project", 18}, {L"Region/Zone", 18},
                           {L"Prod", 9}, {L"Timezone", 22}});
        SendMessageW(hosts, LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);

        HWND scopes = GetDlgItem(hwnd, kIdScopes);
        SetColumns(scopes, {{L"Provider", 16}, {L"Profile / Project / Sub", 27}, {L"Region / Zone", 22},
                            {L"Prod", 10}, {L"Timezone", 25}});
        SendMessageW(scopes, LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);

        FillHosts(0);
        FillScopes(0);
        UpdateButtons();
    }

    void FillHosts(int sel) {
        HWND list = GetDlgItem(hwnd, kIdHosts);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < settings.hosts.size(); ++i) {
            const CloudHost& h = settings.hosts[i];
            SetRow(list, static_cast<int>(i),
                   {Utf8ToWide(h.name), Utf8ToWide(ProviderLabel(h.provider)), Utf8ToWide(h.profile),
                    Utf8ToWide(h.region), h.production ? L"PROD" : L"", Utf8ToWide(h.timezone)});
        }
        SelectRow(list, sel, static_cast<int>(settings.hosts.size()));
        UpdateButtons();
    }

    void FillScopes(int sel) {
        HWND list = GetDlgItem(hwnd, kIdScopes);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < settings.scopes.size(); ++i) {
            const CloudScope& sc = settings.scopes[i];
            SetRow(list, static_cast<int>(i),
                   {Utf8ToWide(ProviderLabel(sc.provider)), Utf8ToWide(sc.profile), Utf8ToWide(sc.region),
                    sc.production ? L"PROD" : L"", Utf8ToWide(sc.timezone)});
        }
        SelectRow(list, sel, static_cast<int>(settings.scopes.size()));
        UpdateButtons();
    }

    void UpdateButtons() {
        const bool hSel = Selected(kIdHosts) >= 0;
        EnableWindow(GetDlgItem(hwnd, kIdHostEdit), hSel);
        EnableWindow(GetDlgItem(hwnd, kIdHostRemove), hSel);
        EnableWindow(GetDlgItem(hwnd, kIdMarkDiscovered), discovered && !discovered->empty());

        const bool sSel = Selected(kIdScopes) >= 0;
        EnableWindow(GetDlgItem(hwnd, kIdScopeEdit), sSel);
        EnableWindow(GetDlgItem(hwnd, kIdScopeRemove), sSel);
    }

    void EditHost(int idx) {
        HostEditor ed;
        ed.all = &settings.hosts;
        ed.index = idx;
        if (idx >= 0 && idx < static_cast<int>(settings.hosts.size())) ed.host = settings.hosts[static_cast<size_t>(idx)];
        if (!ed.Run(hwnd)) return;
        if (idx >= 0) {
            settings.hosts[static_cast<size_t>(idx)] = ed.host;
            FillHosts(idx);
        } else {
            settings.hosts.push_back(ed.host);
            FillHosts(static_cast<int>(settings.hosts.size()) - 1);
        }
    }

    void RemoveHost() {
        const int idx = Selected(kIdHosts);
        if (idx < 0 || idx >= static_cast<int>(settings.hosts.size())) return;
        settings.hosts.erase(settings.hosts.begin() + idx);
        FillHosts(idx);
    }

    void MarkDiscovered() {
        if (!discovered || discovered->empty()) return;
        DiscoveredPicker picker{discovered, -1};
        TemplateBuilder t(L"Mark Discovered Cloud / VM Host", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME,
                          0, 0, 260, 150);
        t.Add(kStatic, L"Choose a discovered host to mark with profile, region, production, or timezone:", kNoId,
              SS_LEFT, 8, 6, 244, 16);
        t.Add(L"ListBox", L"", kIdDiscoveredList, WS_TABSTOP | WS_VSCROLL | WS_BORDER | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
              8, 24, 244, 96);
        t.Add(kButton, L"Mark...", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 140, 128, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 198, 128, 54, 15);
        if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), hwnd, GuardedDialogProc<DiscoveredPicker::Proc>,
                                    reinterpret_cast<LPARAM>(&picker)) != IDOK)
            return;
        if (picker.chosen < 0 || picker.chosen >= static_cast<int>(discovered->size())) return;
        const CloudTarget& src = (*discovered)[static_cast<size_t>(picker.chosen)];
        HostEditor ed;
        ed.all = &settings.hosts;
        ed.index = -1;
        ed.host.name = src.sessionName.empty() ? src.targetId : src.sessionName;
        ed.host.provider = src.provider;
        ed.host.target = src.targetId;
        ed.host.profile = src.profile;
        ed.host.region = src.region;
        ed.host.resourceGroup = src.resourceGroup;
        ed.host.resourceId = src.resourceId;
        ed.host.production = src.production;
        ed.host.timezone = src.timezone.empty() ? TimezoneForCloudRegion(src.region) : src.timezone;
        // If already saved, edit that existing entry instead of duplicating.
        for (size_t i = 0; i < settings.hosts.size(); ++i) {
            if (settings.hosts[i].provider == src.provider && settings.hosts[i].target == src.targetId) {
                ed.index = static_cast<int>(i);
                ed.host = settings.hosts[i];
                break;
            }
        }
        if (!ed.Run(hwnd)) return;
        if (ed.index >= 0) {
            settings.hosts[static_cast<size_t>(ed.index)] = ed.host;
            FillHosts(ed.index);
        } else {
            settings.hosts.push_back(ed.host);
            FillHosts(static_cast<int>(settings.hosts.size()) - 1);
        }
    }

    void EditScope(int idx) {
        ScopeEditor ed;
        ed.index = idx;
        if (idx >= 0 && idx < static_cast<int>(settings.scopes.size()))
            ed.scope = settings.scopes[static_cast<size_t>(idx)];
        if (!ed.Run(hwnd)) return;
        if (idx >= 0) {
            settings.scopes[static_cast<size_t>(idx)] = ed.scope;
            FillScopes(idx);
        } else {
            settings.scopes.push_back(ed.scope);
            FillScopes(static_cast<int>(settings.scopes.size()) - 1);
        }
    }

    void RemoveScope() {
        const int idx = Selected(kIdScopes);
        if (idx < 0 || idx >= static_cast<int>(settings.scopes.size())) return;
        settings.scopes.erase(settings.scopes.begin() + idx);
        FillScopes(idx);
    }
};

}  // namespace

bool ShowCloudSettingsDialog(HWND owner, CloudSettings& settings, const std::vector<CloudTarget>& discovered) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    SettingsDialog dlg{settings, &discovered, nullptr};
    TemplateBuilder t(L"Cloud & VMs", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 380, 260);
    t.Add(kStatic, L"Saved and marked Cloud / VM &hosts (profile, region, production warning, timezone):", kNoId,
          SS_LEFT, 10, 8, 300, 9);
    t.Add(WC_LISTVIEWW, L"", kIdHosts, WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
          10, 20, 294, 96);
    t.Add(kButton, L"&Add...", kIdHostAdd, WS_TABSTOP | BS_PUSHBUTTON, 310, 20, 60, 15);
    t.Add(kButton, L"&Edit...", kIdHostEdit, WS_TABSTOP | BS_PUSHBUTTON, 310, 39, 60, 15);
    t.Add(kButton, L"&Remove", kIdHostRemove, WS_TABSTOP | BS_PUSHBUTTON, 310, 58, 60, 15);
    t.Add(kButton, L"&Mark Found...", kIdMarkDiscovered, WS_TABSTOP | BS_PUSHBUTTON, 310, 82, 60, 15);

    t.Add(kStatic, L"Discovery &profiles and regions (scopes queried automatically; can mark whole regions as Prod):",
          kNoId, SS_LEFT, 10, 124, 300, 9);
    t.Add(WC_LISTVIEWW, L"", kIdScopes, WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
          10, 136, 294, 88);
    t.Add(kButton, L"Add &Scope...", kIdScopeAdd, WS_TABSTOP | BS_PUSHBUTTON, 310, 136, 60, 15);
    t.Add(kButton, L"Edit S&cope...", kIdScopeEdit, WS_TABSTOP | BS_PUSHBUTTON, 310, 155, 60, 15);
    t.Add(kButton, L"Remove Sc&ope", kIdScopeRemove, WS_TABSTOP | BS_PUSHBUTTON, 310, 174, 60, 15);

    t.Add(kButton, L"Save", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 256, 236, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 316, 236, 54, 15);

    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<SettingsDialog::Proc>,
                                reinterpret_cast<LPARAM>(&dlg)) != IDOK)
        return false;
    settings = dlg.settings;
    return true;
}

}  // namespace tn::cloud
