// Web Consoles dialogs: the list of saved pages, the editor for one page, and the box that asks for an address to
// open once.
#include "WcDialog.h"

#include <commctrl.h>

#include <string>
#include <vector>

#include "../PluginKit.h"
#include "DialogKit.h"
#include "Timezone.h"
#include "Utf.h"
#include "GuardedProc.h"

namespace tn::wc {

namespace {

enum : WORD {
    kIdName = 140,
    kIdUrl,
    kIdAcceptCertificate,
    kIdTimezone,
    kIdProduction,
    kIdQuickUrl,
    kIdList = 300,
    kIdAdd,
    kIdEdit,
    kIdRemove,
    kIdAcceptLocalNetwork,
};

struct PageEditor {
    WebConsole page;
    const std::vector<WebConsole>* all = nullptr;
    int index = -1;
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Web Console" : L"Edit Web Console",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 266, 158);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 58, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 72, 10, 184, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Address:", kNoId, SS_LEFT, 10, 30, 58, 9);
        t.Add(kEditBox, L"", kIdUrl, WS_TABSTOP | ES_AUTOHSCROLL, 72, 28, 184, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Such as https://192.168.1.1, https://nas.local:5001 or http://pve.lan:8006/", kNoId,
              SS_LEFT, 72, 43, 184, 9);
        t.Add(kButton, L"Accept this server's &certificate even if Windows doesn't trust it (self-signed)",
              kIdAcceptCertificate, WS_TABSTOP | BS_AUTOCHECKBOX | BS_MULTILINE, 72, 56, 184, 18);
        t.Add(kStatic, L"Time&zone:", kNoId, SS_LEFT, 10, 82, 58, 9);
        t.Add(kComboBox, L"", kIdTimezone, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, 72, 80, 184, 120);
        t.Add(kButton, L"P&roduction system (show warning banner)", kIdProduction, WS_TABSTOP | BS_AUTOCHECKBOX,
              72, 100, 184, 11);
        t.Add(kStatic, L"Pages open in an embedded Edge WebView2 pane that remembers sign-ins.", kNoId, SS_LEFT,
              10, 118, 246, 9);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 144, 136, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 202, 136, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<PageEditor*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<PageEditor*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SetText(hwnd, kIdName, page.name);
        SetText(hwnd, kIdUrl, page.url.empty() ? "https://" : page.url);
        CheckDlgButton(hwnd, kIdAcceptCertificate, page.acceptUntrustedCertificate ? BST_CHECKED : BST_UNCHECKED);
        for (const std::string& tz : CommonTimezones())
            SendDlgItemMessageW(hwnd, kIdTimezone, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(tz).c_str()));
        SetText(hwnd, kIdTimezone, page.timezone);
        EnableComboFilter(GetDlgItem(hwnd, kIdTimezone));
        CheckDlgButton(hwnd, kIdProduction, page.production ? BST_CHECKED : BST_UNCHECKED);
    }

    void OnOk() {
        WebConsole p;
        p.name = GetText(hwnd, kIdName);
        p.url = NormalizeUrl(GetText(hwnd, kIdUrl));
        p.acceptUntrustedCertificate = IsDlgButtonChecked(hwnd, kIdAcceptCertificate) == BST_CHECKED;
        p.timezone = GetText(hwnd, kIdTimezone);
        p.production = IsDlgButtonChecked(hwnd, kIdProduction) == BST_CHECKED;
        if (p.name.empty()) p.name = p.url;
        std::string error = ValidateWebConsole(p);
        if (error.empty()) error = TypedTimezoneError(p.timezone);
        for (size_t i = 0; error.empty() && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].name == p.name)
                error = "There is already a web console called \"" + p.name + "\".";
        }
        if (!error.empty()) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Each page"});
            return;
        }
        page = std::move(p);
        EndDialog(hwnd, IDOK);
    }
};

struct ListDialog {
    std::vector<WebConsole> pages;
    bool acceptLocalNetwork = true;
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
            case IDOK:
                self->acceptLocalNetwork = IsDlgButtonChecked(hwnd, kIdAcceptLocalNetwork) == BST_CHECKED;
                EndDialog(hwnd, IDOK);
                return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    HWND List() const { return GetDlgItem(hwnd, kIdList); }
    int Selected() const {
        return static_cast<int>(SendMessageW(List(), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    }

    void OnInit() {
        CheckDlgButton(hwnd, kIdAcceptLocalNetwork, acceptLocalNetwork ? BST_CHECKED : BST_UNCHECKED);
        CenterOnOwner(hwnd);
        SetColumns(List(), {{L"Name", 30}, {L"Address", 58}, {L"Env", 12}});
        Fill(0);
        if (startEditing != -2) PostMessageW(hwnd, kMsgStart, 0, 0);
    }

    void Fill(int selected) {
        HWND list = List();
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < pages.size(); ++i) {
            const WebConsole& d = pages[i];
            SetRow(list, static_cast<int>(i),
                   {Utf8ToWide(d.name), Utf8ToWide(d.url), d.production ? L"PROD" : L""});
        }
        SelectRow(list, selected, static_cast<int>(pages.size()));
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
        if (index >= static_cast<int>(pages.size())) return;
        PageEditor editor;
        editor.all = &pages;
        editor.index = index;
        if (index >= 0) editor.page = pages[static_cast<size_t>(index)];
        if (!editor.Run(hwnd)) return;
        if (index >= 0) {
            pages[static_cast<size_t>(index)] = std::move(editor.page);
        } else {
            pages.push_back(std::move(editor.page));
            index = static_cast<int>(pages.size()) - 1;
        }
        Fill(index);
    }

    void Remove() {
        const int index = Selected();
        if (index < 0 || index >= static_cast<int>(pages.size())) return;
        pages.erase(pages.begin() + index);
        Fill(index);
    }
};

struct UrlBox {
    std::string url;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            SetText(hwnd, kIdQuickUrl, "https://");
            CenterOnOwner(hwnd);
            return TRUE;
        }
        auto* self = reinterpret_cast<UrlBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK) {
            const std::string raw = NormalizeUrl(GetText(hwnd, kIdQuickUrl));
            UrlParts parts;
            std::string err;
            if (!ParseUrl(raw, parts, &err)) {
                ErrorBox(hwnd, Utf8ToWide(err), HelpAt{"Each page"});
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

}  // namespace

bool EditWebConsoles(HWND owner, std::vector<WebConsole>& pages, bool& acceptLocalNetwork, bool addOne) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    ListDialog d;
    d.pages = pages;
    d.acceptLocalNetwork = acceptLocalNetwork;
    d.startEditing = addOne ? -1 : -2;
    TemplateBuilder t(L"Web Consoles", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0,
                      0, 330, 214);
    t.Add(kStatic, L"Saved web &consoles:", kNoId, SS_LEFT, 8, 8, 220, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 19, 250, 150);
    t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 266, 19, 56, 15);
    t.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 266, 38, 56, 15);
    t.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 266, 57, 56, 15);
    t.Add(kButton, L"Accept untrusted certificates from servers on the &local network without a warning",
          kIdAcceptLocalNetwork, WS_TABSTOP | BS_AUTOCHECKBOX | BS_MULTILINE, 8, 173, 314, 11);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 210, 194, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 268, 194, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<ListDialog::Proc>,
                                reinterpret_cast<LPARAM>(&d)) != IDOK)
        return false;
    pages = std::move(d.pages);
    acceptLocalNetwork = d.acceptLocalNetwork;
    return true;
}

bool AskWebConsoleUrl(HWND owner, std::string& url) {
    UrlBox box;
    TemplateBuilder t(L"Open a Web Page", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
                      0, 0, 250, 68);
    t.Add(kStatic, L"&Address (http:// or https://):", kNoId, SS_LEFT, 10, 8, 230, 9);
    t.Add(kEditBox, L"", kIdQuickUrl, WS_TABSTOP | ES_AUTOHSCROLL, 10, 20, 230, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"Open", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 128, 46, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 186, 46, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<UrlBox::Proc>,
                                reinterpret_cast<LPARAM>(&box)) != IDOK)
        return false;
    url = std::move(box.url);
    return true;
}

}  // namespace tn::wc
