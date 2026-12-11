// Home Assistant Dashboards editor, quick URL prompt, and WinHTTP REST API Quick Control dialog.
#include "HaDialog.h"

#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "DialogKit.h"
#include "SecretVault.h"
#include "Timezone.h"
#include "Utf.h"

namespace tn::ha {

namespace {

enum : WORD {
    kIdName = 140,
    kIdUrl,
    kIdPath,
    kIdToken,
    kIdShowToken,
    kIdTokenFrom,
    kIdChooseToken,
    kIdKiosk,
    kIdTimezone,
    kIdProduction,
    kIdQuickUrl,
    kIdList = 300,
    kIdAdd,
    kIdEdit,
    kIdRemove,
    kIdFilter = 400,
    kIdEntities,
    kIdToggle,
    kIdOn,
    kIdOff,
    kIdRefresh,
    kIdStatus,
};

std::string ToLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool HaHttpRequest(const HaUrlParts& parts, const std::string& method, const std::string& apiPath,
                   const std::string& token, const std::string& body, std::string& responseOut,
                   std::string& errorOut) {
    responseOut.clear();
    errorOut.clear();

    HINTERNET session = WinHttpOpen(L"Termi-nous-HomeAssistant/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        errorOut = "Could not open WinHTTP session.";
        return false;
    }
    WinHttpSetTimeouts(session, 5000, 6000, 10000, 10000);

    HINTERNET conn = WinHttpConnect(session, Utf8ToWide(parts.host).c_str(), parts.port, 0);
    if (!conn) {
        WinHttpCloseHandle(session);
        errorOut = "Could not connect to " + parts.host + ".";
        return false;
    }

    const std::wstring wMethod = Utf8ToWide(method);
    const std::wstring wPath = Utf8ToWide(parts.basePath + apiPath);
    const DWORD flags = parts.https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET req = WinHttpOpenRequest(conn, wMethod.c_str(), wPath.c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req) {
        WinHttpCloseHandle(conn);
        WinHttpCloseHandle(session);
        errorOut = "Could not create HTTP request.";
        return false;
    }

    std::wstring headers = L"Content-Type: application/json\r\nAccept: application/json\r\n";
    if (!token.empty()) headers += L"Authorization: Bearer " + Utf8ToWide(token) + L"\r\n";

    BOOL ok = WinHttpSendRequest(req, headers.c_str(), static_cast<DWORD>(headers.size()),
                                 body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
                                 static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
    SecureZeroMemory(headers.data(), headers.size() * sizeof(wchar_t));

    if (!ok || !WinHttpReceiveResponse(req, nullptr)) {
        const DWORD err = GetLastError();
        WinHttpCloseHandle(req);
        WinHttpCloseHandle(conn);
        WinHttpCloseHandle(session);
        errorOut = "Home Assistant request failed (WinHTTP error " + std::to_string(err) + ").";
        return false;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);

    constexpr size_t kMaxResponse = 8 * 1024 * 1024;
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
        if (responseOut.size() + avail > kMaxResponse) {
            errorOut = "Home Assistant response exceeded 8 MiB limit.";
            WinHttpCloseHandle(req);
            WinHttpCloseHandle(conn);
            WinHttpCloseHandle(session);
            return false;
        }
        std::string chunk(avail, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(req, chunk.data(), avail, &read) || read == 0) break;
        chunk.resize(read);
        responseOut += chunk;
    }

    WinHttpCloseHandle(req);
    WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);

    if (statusCode < 200 || statusCode >= 300) {
        if (statusCode == 401)
            errorOut = "Unauthorized (HTTP 401): check your Long-Lived Access Token.";
        else
            errorOut = "Home Assistant returned HTTP " + std::to_string(statusCode) + ".";
        return false;
    }
    return true;
}

struct DashboardEditor {
    HaDashboard dashboard;
    const std::vector<HaDashboard>* all = nullptr;
    int index = -1;
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Home Assistant Dashboard" : L"Edit Home Assistant Dashboard",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 266, 232);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 58, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 72, 10, 184, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Base &URL:", kNoId, SS_LEFT, 10, 30, 58, 9);
        t.Add(kEditBox, L"", kIdUrl, WS_TABSTOP | ES_AUTOHSCROLL, 72, 28, 184, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Example: http://homeassistant.local:8123 or https://ha.example.com", kNoId, SS_LEFT,
              72, 43, 184, 9);
        t.Add(kStatic, L"Dashboard &path:", kNoId, SS_LEFT, 10, 58, 58, 9);
        t.Add(kEditBox, L"", kIdPath, WS_TABSTOP | ES_AUTOHSCROLL, 72, 56, 184, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Kiosk mode (append ?kiosk)", kIdKiosk, WS_TABSTOP | BS_AUTOCHECKBOX, 72, 74, 184, 11);
        t.Add(kStatic, L"Access &token:", kNoId, SS_LEFT, 10, 92, 58, 9);
        t.Add(kEditBox, L"", kIdToken, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 72, 90, 148, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Show", kIdShowToken, WS_TABSTOP | BS_AUTOCHECKBOX, 224, 91, 34, 11);
        t.Add(kStatic, L"Paste a Long-Lived Access Token directly (saved in settings.json), or pick a saved vault entry below:",
              kNoId, SS_LEFT, 72, 106, 184, 18);
        t.Add(kStatic, L"Or &from vault:", kNoId, SS_LEFT, 10, 129, 58, 9);
        t.Add(kComboBox, L"", kIdTokenFrom, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 72, 127, 164, 120);
        t.Add(kButton, L"...", kIdChooseToken, WS_TABSTOP | BS_PUSHBUTTON, 238, 127, 18, 13);
        t.Add(kStatic, L"Time&zone:", kNoId, SS_LEFT, 10, 150, 58, 9);
        t.Add(kComboBox, L"", kIdTimezone, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 72, 148, 184, 120);
        t.Add(kButton, L"P&roduction system (show warning banner)", kIdProduction, WS_TABSTOP | BS_AUTOCHECKBOX,
              72, 170, 184, 11);
        t.Add(kStatic, L"Dashboards render in an embedded Edge WebView2 pane with persistent login cookies.",
              kNoId, SS_LEFT, 10, 188, 246, 16);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 144, 208, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 202, 208, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, Proc,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<DashboardEditor*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<DashboardEditor*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
            case kIdShowToken: {
                const bool show = IsDlgButtonChecked(hwnd, kIdShowToken) == BST_CHECKED;
                HWND edit = GetDlgItem(hwnd, kIdToken);
                SendMessageW(edit, EM_SETPASSWORDCHAR, show ? 0 : static_cast<WPARAM>(L'\u25CF'), 0);
                InvalidateRect(edit, nullptr, TRUE);
                return TRUE;
            }
            case kIdChooseToken: {
                std::string ref = GetText(hwnd, kIdTokenFrom);
                if (plugin::ChooseSavedPassword(hwnd, ref)) SetText(hwnd, kIdTokenFrom, ref);
                return TRUE;
            }
        }
        return FALSE;
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SetText(hwnd, kIdName, dashboard.name);
        SetText(hwnd, kIdUrl, dashboard.url.empty() ? "http://homeassistant.local:8123" : dashboard.url);
        SetText(hwnd, kIdPath, dashboard.dashboardPath.empty() ? "/lovelace/0" : dashboard.dashboardPath);
        CheckDlgButton(hwnd, kIdKiosk, dashboard.kioskMode ? BST_CHECKED : BST_UNCHECKED);
        SetText(hwnd, kIdToken, dashboard.token);
        for (const std::string& ref : ListCredentialRefs())
            SendDlgItemMessageW(hwnd, kIdTokenFrom, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(ref).c_str()));
        SetText(hwnd, kIdTokenFrom, dashboard.tokenFrom);
        for (const std::string& tz : CommonTimezones())
            SendDlgItemMessageW(hwnd, kIdTimezone, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(tz).c_str()));
        SetText(hwnd, kIdTimezone, dashboard.timezone);
        CheckDlgButton(hwnd, kIdProduction, dashboard.production ? BST_CHECKED : BST_UNCHECKED);
    }

    void OnOk() {
        HaDashboard d;
        d.name = GetText(hwnd, kIdName);
        d.url = NormalizeBaseUrl(GetText(hwnd, kIdUrl));
        d.dashboardPath = GetText(hwnd, kIdPath);
        if (d.dashboardPath.empty()) d.dashboardPath = "/lovelace/0";
        d.kioskMode = IsDlgButtonChecked(hwnd, kIdKiosk) == BST_CHECKED;
        d.token = GetText(hwnd, kIdToken);
        while (!d.token.empty() && (d.token.front() == ' ' || d.token.front() == '\t' || d.token.front() == '\r' ||
                                    d.token.front() == '\n'))
            d.token.erase(d.token.begin());
        while (!d.token.empty() && (d.token.back() == ' ' || d.token.back() == '\t' || d.token.back() == '\r' ||
                                    d.token.back() == '\n'))
            d.token.pop_back();
        d.tokenFrom = GetText(hwnd, kIdTokenFrom);
        d.timezone = GetText(hwnd, kIdTimezone);
        d.production = IsDlgButtonChecked(hwnd, kIdProduction) == BST_CHECKED;
        if (d.name.empty()) d.name = d.url;
        std::string error = ValidateHaDashboard(d);
        for (size_t i = 0; error.empty() && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].name == d.name)
                error = "There is already a Home Assistant dashboard called \"" + d.name + "\".";
        }
        if (!error.empty()) {
            MessageBoxW(hwnd, Utf8ToWide(error).c_str(), L"Termi-nous", MB_ICONWARNING);
            return;
        }
        dashboard = std::move(d);
        EndDialog(hwnd, IDOK);
    }
};

struct ListDialog {
    std::vector<HaDashboard> dashboards;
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
        SetColumns(List(), {{L"Name", 28}, {L"URL", 40}, {L"Path", 20}, {L"Env", 12}});
        Fill(0);
        if (startEditing != -2) PostMessageW(hwnd, kMsgStart, 0, 0);
    }

    void Fill(int selected) {
        HWND list = List();
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < dashboards.size(); ++i) {
            const HaDashboard& d = dashboards[i];
            SetRow(list, static_cast<int>(i),
                   {Utf8ToWide(d.name), Utf8ToWide(d.url), Utf8ToWide(d.dashboardPath), d.production ? L"PROD" : L""});
        }
        SelectRow(list, selected, static_cast<int>(dashboards.size()));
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
        if (index >= static_cast<int>(dashboards.size())) return;
        DashboardEditor editor;
        editor.all = &dashboards;
        editor.index = index;
        if (index >= 0) editor.dashboard = dashboards[static_cast<size_t>(index)];
        if (!editor.Run(hwnd)) return;
        if (index >= 0) {
            dashboards[static_cast<size_t>(index)] = std::move(editor.dashboard);
        } else {
            dashboards.push_back(std::move(editor.dashboard));
            index = static_cast<int>(dashboards.size()) - 1;
        }
        Fill(index);
    }

    void Remove() {
        const int index = Selected();
        if (index < 0 || index >= static_cast<int>(dashboards.size())) return;
        dashboards.erase(dashboards.begin() + index);
        Fill(index);
    }
};

struct UrlBox {
    std::string url;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            SetText(hwnd, kIdQuickUrl, "http://homeassistant.local:8123");
            CenterOnOwner(hwnd);
            return TRUE;
        }
        auto* self = reinterpret_cast<UrlBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK) {
            const std::string raw = NormalizeBaseUrl(GetText(hwnd, kIdQuickUrl));
            HaUrlParts parts;
            std::string err;
            if (!ParseUrlComponents(raw, parts, &err)) {
                MessageBoxW(hwnd, Utf8ToWide(err).c_str(), L"Termi-nous", MB_ICONWARNING);
                return TRUE;
            }
            self->url = raw;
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

struct QuickControlDialog {
    HaDashboard dashboard;
    HaUrlParts urlParts;
    std::string token;
    HWND hwnd = nullptr;
    std::vector<HaEntity> allEntities;
    std::vector<size_t> visibleIndices;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<QuickControlDialog*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<QuickControlDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom == kIdEntities) {
                if (n->code == LVN_ITEMCHANGED) self->UpdateButtons();
                else if (n->code == NM_DBLCLK) self->RunAction("toggle");
                return TRUE;
            }
            return FALSE;
        }
        if (msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == kIdFilter && HIWORD(wParam) == EN_CHANGE) {
            self->ApplyFilter();
            return TRUE;
        }
        switch (LOWORD(wParam)) {
            case kIdToggle: self->RunAction("toggle"); return TRUE;
            case kIdOn: self->RunAction("on"); return TRUE;
            case kIdOff: self->RunAction("off"); return TRUE;
            case kIdRefresh: self->Refresh(); return TRUE;
            case IDCANCEL:
            case IDOK:
                EndDialog(hwnd, IDOK);
                return TRUE;
        }
        return FALSE;
    }

    HWND List() const { return GetDlgItem(hwnd, kIdEntities); }

    int SelectedVisible() const {
        return static_cast<int>(SendMessageW(List(), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    }

    const HaEntity* SelectedEntity() const {
        const int row = SelectedVisible();
        if (row < 0 || static_cast<size_t>(row) >= visibleIndices.size()) return nullptr;
        return &allEntities[visibleIndices[static_cast<size_t>(row)]];
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SetColumns(List(), {{L"Entity", 34}, {L"Name", 34}, {L"State", 18}, {L"Domain", 14}});
        Refresh();
    }

    void Refresh() {
        SetText(hwnd, kIdStatus, "Loading entities from " + dashboard.url + "...");
        std::string resp, err;
        if (!HaHttpRequest(urlParts, "GET", "/api/states", token, "", resp, err)) {
            SetText(hwnd, kIdStatus, err);
            allEntities.clear();
            ApplyFilter();
            return;
        }
        std::string parseErr;
        allEntities = ParseHaStates(resp, &parseErr);
        if (!parseErr.empty()) {
            SetText(hwnd, kIdStatus, parseErr);
            ApplyFilter();
            return;
        }
        ApplyFilter();
        SetText(hwnd, kIdStatus,
                "Loaded " + std::to_string(allEntities.size()) + " entities from " + dashboard.name + ".");
    }

    void ApplyFilter() {
        const std::string q = ToLowerAscii(GetText(hwnd, kIdFilter));
        visibleIndices.clear();
        for (size_t i = 0; i < allEntities.size(); ++i) {
            const HaEntity& e = allEntities[i];
            if (q.empty() || ToLowerAscii(e.entityId).find(q) != std::string::npos ||
                ToLowerAscii(e.friendlyName).find(q) != std::string::npos ||
                ToLowerAscii(e.domain).find(q) != std::string::npos ||
                ToLowerAscii(e.state).find(q) != std::string::npos) {
                visibleIndices.push_back(i);
            }
        }
        HWND list = List();
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < visibleIndices.size(); ++i) {
            const HaEntity& e = allEntities[visibleIndices[i]];
            std::string stateDisplay = e.state;
            if (!e.unit.empty()) stateDisplay += " " + e.unit;
            SetRow(list, static_cast<int>(i),
                   {Utf8ToWide(e.entityId), Utf8ToWide(e.friendlyName), Utf8ToWide(stateDisplay),
                    Utf8ToWide(e.domain)});
        }
        SelectRow(list, 0, static_cast<int>(visibleIndices.size()));
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        UpdateButtons();
    }

    void UpdateButtons() {
        const HaEntity* e = SelectedEntity();
        EnableWindow(GetDlgItem(hwnd, kIdToggle), e && !ServiceForAction(e->domain, "toggle").empty());
        EnableWindow(GetDlgItem(hwnd, kIdOn), e && !ServiceForAction(e->domain, "on").empty());
        EnableWindow(GetDlgItem(hwnd, kIdOff), e && !ServiceForAction(e->domain, "off").empty());
    }

    void RunAction(const std::string& action) {
        const HaEntity* e = SelectedEntity();
        if (!e || !ValidateHaEntityId(e->entityId)) return;
        const std::string service = ServiceForAction(e->domain, action);
        if (service.empty()) return;
        const std::string apiPath = "/api/services/" + e->domain + "/" + service;
        const std::string payload = BuildHaServicePayload(e->entityId);
        std::string resp, err;
        if (!HaHttpRequest(urlParts, "POST", apiPath, token, payload, resp, err)) {
            SetText(hwnd, kIdStatus, err);
            return;
        }
        SetText(hwnd, kIdStatus, "Called " + e->domain + "." + service + " on " + e->entityId + ".");
        Refresh();
    }
};

}  // namespace

bool EditHaDashboards(HWND owner, std::vector<HaDashboard>& dashboards, bool addOne) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    ListDialog d;
    d.dashboards = dashboards;
    d.startEditing = addOne ? -1 : -2;
    TemplateBuilder t(L"Home Assistant Dashboards", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0,
                      0, 330, 196);
    t.Add(kStatic, L"Saved Home Assistant &dashboards:", kNoId, SS_LEFT, 8, 8, 220, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 19, 250, 150);
    t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 266, 19, 56, 15);
    t.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 266, 38, 56, 15);
    t.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 266, 57, 56, 15);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 210, 176, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 268, 176, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, ListDialog::Proc,
                                reinterpret_cast<LPARAM>(&d)) != IDOK)
        return false;
    dashboards = std::move(d.dashboards);
    return true;
}

bool AskHaUrl(HWND owner, std::string& url) {
    UrlBox box;
    TemplateBuilder t(L"Open Home Assistant Dashboard", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
                      0, 0, 250, 68);
    t.Add(kStatic, L"Home Assistant &URL (http:// or https://):", kNoId, SS_LEFT, 10, 8, 230, 9);
    t.Add(kEditBox, L"", kIdQuickUrl, WS_TABSTOP | ES_AUTOHSCROLL, 10, 20, 230, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"Open", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 128, 46, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 186, 46, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, UrlBox::Proc,
                                reinterpret_cast<LPARAM>(&box)) != IDOK)
        return false;
    url = std::move(box.url);
    return true;
}

void ShowHaQuickControl(HWND owner, const HaDashboard& dashboard, const std::string& bearerToken) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    QuickControlDialog d;
    d.dashboard = dashboard;
    std::string err;
    if (!ParseUrlComponents(dashboard.url, d.urlParts, &err)) {
        MessageBoxW(owner, Utf8ToWide(err).c_str(), L"Termi-nous", MB_ICONWARNING);
        return;
    }
    d.token = bearerToken;
    const std::wstring title = Utf8ToWide("Home Assistant Quick Control - " + dashboard.name);
    TemplateBuilder t(title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 380, 254);
    t.Add(kStatic, L"&Filter:", kNoId, SS_LEFT, 8, 10, 26, 9);
    t.Add(kEditBox, L"", kIdFilter, WS_TABSTOP | ES_AUTOHSCROLL, 36, 8, 274, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"&Refresh", kIdRefresh, WS_TABSTOP | BS_PUSHBUTTON, 316, 7, 56, 15);
    t.Add(WC_LISTVIEWW, L"", kIdEntities,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 26, 364, 184);
    t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_ENDELLIPSIS, 8, 216, 364, 10);
    t.Add(kButton, L"&Toggle", kIdToggle, WS_TABSTOP | BS_PUSHBUTTON, 8, 232, 56, 15);
    t.Add(kButton, L"Turn &On", kIdOn, WS_TABSTOP | BS_PUSHBUTTON, 68, 232, 56, 15);
    t.Add(kButton, L"Turn O&ff", kIdOff, WS_TABSTOP | BS_PUSHBUTTON, 128, 232, 56, 15);
    t.Add(kButton, L"Close", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 318, 232, 54, 15);
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, QuickControlDialog::Proc,
                            reinterpret_cast<LPARAM>(&d));
    SecureZeroMemory(d.token.data(), d.token.size());
}

}  // namespace tn::ha
