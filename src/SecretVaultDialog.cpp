#include "SecretVaultDialog.h"

#include <commctrl.h>

#include <string>
#include <vector>

#include "DialogKit.h"
#include "SecretVault.h"
#include "Utf.h"
#include "GuardedProc.h"

#pragma comment(lib, "comctl32.lib")

namespace tn {

namespace {

enum : WORD {
    kIdVaultList = 500,
    kIdVaultAdd,
    kIdVaultCopy,
    kIdVaultDelete,
    kIdVaultRefresh,
    kIdVaultStatus,
    kIdVaultEdit,

    kIdEditName = 520,
    kIdEditValue,
};

void CopyWideToClipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* p = GlobalLock(mem)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

struct SaveSecretDialog {
    std::string oldName;  // the secret being edited; empty for a new one
    std::string savedName;
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        const bool edit = !oldName.empty();
        TemplateBuilder t(edit ? L"Edit Secret" : L"Save Secret", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
                          0, 0, 240, 108);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 42, 9);
        t.Add(kEditBox, L"", kIdEditName, WS_TABSTOP | ES_AUTOHSCROLL, 56, 10, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Value:", kNoId, SS_LEFT, 10, 32, 42, 9);
        t.Add(kEditBox, L"", kIdEditValue, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 56, 30, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, edit ? L"Leave the value empty to keep the one it has. After a new name, change \"vault:<name>\" wherever the "
                              L"old one is used."
                            : L"Stored encrypted in Windows Credential Manager, never in settings.json.",
              kNoId, SS_LEFT, 10, 50, 220, 28);
        t.Add(kButton, L"&Save", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 118, 84, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 176, 84, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    // A renamed secret is saved under its new name before the old one is deleted, so it can't get lost.
    bool Save(const std::string& name, std::string& value, std::string& error) const {
        error = ValidateVaultSecretName(name);
        if (!error.empty()) return false;
        const auto same = [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) == 0; };  // as Windows does
        const bool renamed = !same(name, oldName);
        if (renamed)
            for (const std::string& taken : ListVaultSecrets())
                if (same(name, taken)) {
                    error = "There is already a secret named \"" + taken + "\". Use another name, or edit that one.";
                    return false;
                }
        if (oldName.empty()) return SetVaultSecret(name, value, &error);
        if (name == oldName) return value.empty() || SetVaultSecret(name, value, &error);
        std::string old;
        if (!GetVaultSecret(oldName, old)) {
            error = "The secret \"" + oldName + "\" couldn't be read from Windows Credential Manager.";
            return false;
        }
        if (value.empty()) value = old;
        bool ok;
        if (renamed) {
            ok = SetVaultSecret(name, value, &error) && DeleteVaultSecret(oldName, &error);
        } else {
            // Other capitals alone: Windows would keep both, and read or delete either for both names. So the old one goes
            // first, and comes back if the new one can't be saved.
            ok = DeleteVaultSecret(oldName, &error);
            if (ok && !SetVaultSecret(name, value, &error)) {
                ok = false;
                SetVaultSecret(oldName, old);
            }
        }
        WipeString(old);
        return ok;
    }

    void OnOk() {
        const std::string name = GetText(hwnd, kIdEditName);
        std::string value = GetText(hwnd, kIdEditValue);
        std::string error;
        const bool ok = Save(name, value, error);
        WipeString(value);
        if (!ok) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Secret Vault and saved passwords"});
            SetFocus(GetDlgItem(hwnd, ValidateVaultSecretName(name).empty() ? kIdEditValue : kIdEditName));
            return;
        }
        SetText(hwnd, kIdEditValue, "");
        savedName = name;
        EndDialog(hwnd, IDOK);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<SaveSecretDialog*>(lParam);
            self->hwnd = hwnd;
            CenterOnOwner(hwnd);
            if (!self->oldName.empty()) SetText(hwnd, kIdEditName, self->oldName);
            return TRUE;
        }
        auto* self = reinterpret_cast<SaveSecretDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL:
                SetText(hwnd, kIdEditValue, "");
                EndDialog(hwnd, IDCANCEL);
                return TRUE;
        }
        return FALSE;
    }
};

struct VaultDialog {
    HWND hwnd = nullptr;
    std::vector<std::string> names;

    void Run(HWND owner) {
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&icc);
        TemplateBuilder t(L"Secret Vault", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
                          0, 0, 344, 220);
        t.Add(kStatic,
              L"Use \"vault:<name>\" in a profile's environment in settings.json to inject a secret when a session starts:",
              kNoId, SS_LEFT, 10, 8, 324, 18);
        t.Add(WC_LISTVIEWW, L"", kIdVaultList,
              WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
              10, 28, 324, 126);
        t.Add(kButton, L"&Add...", kIdVaultAdd, WS_TABSTOP | BS_PUSHBUTTON, 10, 160, 50, 15);
        t.Add(kButton, L"&Edit...", kIdVaultEdit, WS_TABSTOP | BS_PUSHBUTTON, 64, 160, 50, 15);
        t.Add(kButton, L"&Delete", kIdVaultDelete, WS_TABSTOP | BS_PUSHBUTTON, 118, 160, 50, 15);
        t.Add(kButton, L"&Copy Reference", kIdVaultCopy, WS_TABSTOP | BS_PUSHBUTTON, 172, 160, 72, 15);
        t.Add(kButton, L"Re&fresh", kIdVaultRefresh, WS_TABSTOP | BS_PUSHBUTTON, 248, 160, 50, 15);
        t.Add(kStatic, L"", kIdVaultStatus, SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 10, 198, 264, 10);
        t.Add(kButton, L"Close", IDCANCEL, WS_TABSTOP | BS_DEFPUSHBUTTON, 280, 195, 54, 15);
        DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>, reinterpret_cast<LPARAM>(this));
    }

    int Selected() const {
        const int r = static_cast<int>(SendDlgItemMessageW(hwnd, kIdVaultList, LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
        return r >= 0 && r < static_cast<int>(names.size()) ? r : -1;
    }

    void SetStatus(const std::string& msg) { SetDlgItemTextW(hwnd, kIdVaultStatus, Utf8ToWide(msg).c_str()); }

    void UpdateButtons() {
        const bool has = Selected() >= 0;
        EnableWindow(GetDlgItem(hwnd, kIdVaultEdit), has);
        EnableWindow(GetDlgItem(hwnd, kIdVaultCopy), has);
        EnableWindow(GetDlgItem(hwnd, kIdVaultDelete), has);
    }

    void Refresh(const std::string& selectName = {}) {
        names = ListVaultSecrets();
        HWND list = GetDlgItem(hwnd, kIdVaultList);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        int pick = 0;
        for (size_t i = 0; i < names.size(); ++i) {
            if (!selectName.empty() && names[i] == selectName) pick = static_cast<int>(i);
            SetRow(list, static_cast<int>(i), {Utf8ToWide(names[i]), Utf8ToWide("vault:" + names[i])});
        }
        SelectRow(list, pick, static_cast<int>(names.size()));
        SetStatus(std::to_string(names.size()) + (names.size() == 1 ? " secret in Windows Credential Manager."
                                                                    : " secrets in Windows Credential Manager."));
        UpdateButtons();
    }

    void OnSave(const std::string& oldName) {
        SaveSecretDialog d;
        d.oldName = oldName;
        if (d.Run(hwnd)) {
            Refresh(d.savedName);
            SetStatus("Saved secret \"" + d.savedName + "\".");
        }
    }

    void OnEdit() {
        if (const int idx = Selected(); idx >= 0) OnSave(std::string(names[static_cast<size_t>(idx)]));
    }

    void OnCopyRef() {
        const int idx = Selected();
        if (idx < 0) return;
        const std::string ref = "vault:" + names[static_cast<size_t>(idx)];
        CopyWideToClipboard(hwnd, Utf8ToWide(ref));
        SetStatus("Copied " + ref + ".");
    }

    void OnDelete() {
        const int idx = Selected();
        if (idx < 0) return;
        const std::string name = names[static_cast<size_t>(idx)];
        const std::wstring prompt = L"Delete secret \"" + Utf8ToWide(name) + L"\" from Windows Credential Manager?\n\nWhat uses vault:" +
                                    Utf8ToWide(name) + L" won't find it any more.";
        if (MessageBoxW(hwnd, prompt.c_str(), L"Termi-nous", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        std::string error;
        if (!DeleteVaultSecret(name, &error)) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Secret Vault and saved passwords"});
            return;
        }
        Refresh();
        SetStatus("Deleted secret \"" + name + "\".");
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<VaultDialog*>(lParam);
            self->hwnd = hwnd;
            CenterOnOwner(hwnd);
            HWND list = GetDlgItem(hwnd, kIdVaultList);
            SetColumns(list, {{L"Secret Name", 45}, {L"Environment Reference", 55}});
            SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
            self->Refresh();
            return TRUE;
        }
        auto* self = reinterpret_cast<VaultDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom == kIdVaultList && n->code == LVN_ITEMCHANGED) {
                self->UpdateButtons();
                return TRUE;
            }
            if (n->idFrom == kIdVaultList && n->code == NM_DBLCLK) {
                self->OnEdit();
                return TRUE;
            }
            if (n->idFrom == kIdVaultList && n->code == LVN_KEYDOWN) {
                const WORD key = reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey;
                if (key == VK_DELETE) self->OnDelete();
                else if (key == VK_F2) self->OnEdit();
                return TRUE;
            }
            return FALSE;
        }
        if (msg == WM_COMMAND) {
            switch (LOWORD(wParam)) {
                case kIdVaultAdd: self->OnSave({}); return TRUE;
                case kIdVaultEdit: self->OnEdit(); return TRUE;
                case kIdVaultCopy: self->OnCopyRef(); return TRUE;
                case kIdVaultDelete: self->OnDelete(); return TRUE;
                case kIdVaultRefresh: self->Refresh(); return TRUE;
                case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
            }
        }
        if (msg == WM_CLOSE) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
};

}  // namespace

void ShowSecretVaultDialog(HWND owner) {
    VaultDialog d;
    d.Run(owner);
}

}  // namespace tn
