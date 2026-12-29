#include "CredentialsDialog.h"

#include <commctrl.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <utility>
#include <vector>

#include "Config.h"
#include "DialogKit.h"
#include "GuardedProc.h"
#include "Plugins.h"
#include "SecretVault.h"
#include "Utf.h"

#pragma comment(lib, "comctl32.lib")

namespace tn {

namespace {

constexpr HelpAt kHelp{"Secret Vault and saved passwords", "termi-nous"};
constexpr DWORD kDialogStyle = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;

enum : WORD {
    kIdList = 500,
    kIdAdd,
    kIdCopy,
    kIdDelete,
    kIdManagers,
    kIdStatus,
    kIdEdit,
    kIdFind,

    kIdTarget = 520,
    kIdName,
    kIdUser,
    kIdSecret,
    kIdShow,
};

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Joined(const std::vector<std::string>& parts) {
    std::string all;
    for (const std::string& p : parts) all += (all.empty() ? "" : ", ") + p;
    return all;
}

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

// Adds a credential, or edits one that Windows keeps.
struct EditCredential {
    const PluginManager* plugins = nullptr;
    const SavedCredential* old = nullptr;  // null for a new one
    bool canRename = true;
    std::vector<std::pair<std::string, std::string>> targets;  // where a new one can go
    std::string savedRef;
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        targets = plugins ? plugins->ListSaveTargets() : BuiltInSaveTargets();
        TemplateBuilder t(old ? L"Edit Credential" : L"Add Credential", kDialogStyle, 0, 0, 290, 138);
        t.Add(kStatic, old ? L"Kept in:" : L"&Keep it in:", kNoId, SS_LEFT, 10, 12, 54, 9);
        t.Add(kComboBox, L"", kIdTarget, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 68, 10, 212, 110);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 31, 54, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 68, 29, 212, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&User name:", kNoId, SS_LEFT, 10, 50, 54, 9);
        t.Add(kEditBox, L"", kIdUser, WS_TABSTOP | ES_AUTOHSCROLL, 68, 48, 212, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Password:", kNoId, SS_LEFT, 10, 69, 54, 9);
        t.Add(kEditBox, L"", kIdSecret, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 68, 67, 172, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"Sho&w", kIdShow, WS_TABSTOP | BS_AUTOCHECKBOX, 246, 68, 36, 11);
        t.Add(kStatic, Note(), kNoId, SS_LEFT | SS_NOPREFIX, 10, 86, 270, 26);
        t.Add(kButton, L"Save", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 168, 116, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 226, 116, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>, reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    const wchar_t* Note() const {
        if (!old) return L"The password goes straight to where it is kept, encrypted there. settings.json has only its name.";
        if (canRename) return L"Leave the password empty to keep the one it has. After a new name, your hosts and settings use that one.";
        if (old->renamable) return L"Leave the password empty to keep the one it has. To rename it, use Credentials in the command palette.";
        return L"Leave the password empty to keep the one it has. The name can't be changed: the program that saved it looks for that one.";
    }

    std::string Target() const {
        const LRESULT at = SendDlgItemMessageW(hwnd, kIdTarget, CB_GETCURSEL, 0, 0);
        return !old && at >= 0 && at < static_cast<LRESULT>(targets.size()) ? targets[static_cast<size_t>(at)].first : "";
    }

    void Start() {
        const auto add = [&](const std::string& label) {
            SendDlgItemMessageW(hwnd, kIdTarget, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(label).c_str()));
        };
        if (old) {
            add(old->keptIn);
            SetText(hwnd, kIdName, old->name);
            SetText(hwnd, kIdUser, old->user);
            EnableWindow(GetDlgItem(hwnd, kIdTarget), FALSE);
            EnableWindow(GetDlgItem(hwnd, kIdName), canRename);
            EnableWindow(GetDlgItem(hwnd, kIdUser), old->hasUser);
        } else {
            for (const auto& target : targets) add(target.second);
        }
        SendDlgItemMessageW(hwnd, kIdTarget, CB_SETCURSEL, 0, 0);
        if (!old) EnableWindow(GetDlgItem(hwnd, kIdUser), Target() != "vault");
        CenterOnOwner(hwnd);
        SetFocus(GetDlgItem(hwnd, old && !canRename ? kIdSecret : kIdName));
    }

    bool Save(std::string& secret, std::string& error) {
        const std::string name = GetText(hwnd, kIdName), user = GetText(hwnd, kIdUser);
        if (old) return ChangeCredential(old->ref, canRename ? name : "", user, secret, savedRef, error);
        const std::string target = Target();
        if (target == "vault" || target == "cred")
            for (const SavedCredential& c : ListCredentials())
                if (Lower(c.ref) == Lower(target + ":" + name)) {
                    error = "There is already a credential named \"" + c.name + "\". Use another name, or edit that one.";
                    return false;
                }
        return plugins ? plugins->SaveSecretToTarget(target, name, user, secret, hwnd, savedRef, error)
                       : SaveBuiltInSecret(target, name, user, secret, savedRef, error);
    }

    void OnOk() {
        std::string secret = GetSecretText(hwnd, kIdSecret), error;
        const bool ok = Save(secret, error);
        WipeString(secret);
        if (!ok) {
            ErrorBox(hwnd, Utf8ToWide(error.empty() ? "The credential couldn't be saved." : error), kHelp);
            return;
        }
        Close(IDOK);
    }

    void Close(int answer) {
        SetText(hwnd, kIdSecret, "");
        EndDialog(hwnd, answer);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<EditCredential*>(lParam);
            self->hwnd = hwnd;
            self->Start();
            return FALSE;
        }
        auto* self = reinterpret_cast<EditCredential*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdTarget:
                if (HIWORD(wParam) == CBN_SELCHANGE) EnableWindow(GetDlgItem(hwnd, kIdUser), self->Target() != "vault");
                return TRUE;
            case kIdShow: {
                HWND edit = GetDlgItem(hwnd, kIdSecret);
                SendMessageW(edit, EM_SETPASSWORDCHAR, IsDlgButtonChecked(hwnd, kIdShow) == BST_CHECKED ? 0 : static_cast<WPARAM>(L'\u25CF'), 0);
                InvalidateRect(edit, nullptr, TRUE);
                return TRUE;
            }
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL: self->Close(IDCANCEL); return TRUE;
        }
        return FALSE;
    }
};

struct CredentialsBox {
    const PluginManager* plugins = nullptr;
    const std::function<void()>* settingsChanged = nullptr;
    bool choosing = false;
    std::string chosen;  // the reference selected
    Json settings;       // for what uses each one
    std::vector<SavedCredential> all;
    std::vector<SavedCredential> managers;  // what the password managers have, once looked for
    std::vector<size_t> shown;              // in `all`
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&icc);
        TemplateBuilder t(choosing ? L"Choose a Saved Password" : L"Credentials", kDialogStyle, 0, 0, 424, 236);
        t.Add(kStatic, L"&Find:", kNoId, SS_LEFT, 10, 12, 24, 9);
        t.Add(kEditBox, L"", kIdFind, WS_TABSTOP | ES_AUTOHSCROLL, 36, 10, 378, 13, WS_EX_CLIENTEDGE);
        t.Add(WC_LISTVIEWW, L"", kIdList, WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
              10, 28, 404, 146);
        t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 10, 180, 50, 15);
        t.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 64, 180, 50, 15);
        t.Add(kButton, L"&Delete...", kIdDelete, WS_TABSTOP | BS_PUSHBUTTON, 118, 180, 50, 15);
        t.Add(kButton, L"&Copy Reference", kIdCopy, WS_TABSTOP | BS_PUSHBUTTON, 172, 180, 72, 15);
        t.Add(kButton, L"&Look in password managers", kIdManagers, WS_TABSTOP | BS_PUSHBUTTON, 304, 180, 110, 15);
        t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 10, 201, 404, 10);
        t.Add(kButton, L"Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 10, 215, 50, 15);
        if (choosing) t.Add(kButton, L"Use", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 302, 215, 54, 15);
        t.Add(kButton, choosing ? L"Cancel" : L"Close", IDCANCEL, WS_TABSTOP | (choosing ? BS_PUSHBUTTON : BS_DEFPUSHBUTTON), 360, 215, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>, reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    void Say(const std::string& text) { SetText(hwnd, kIdStatus, text); }

    const SavedCredential* Selected() const {
        const LRESULT row = SendDlgItemMessageW(hwnd, kIdList, LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED);
        return row >= 0 && row < static_cast<LRESULT>(shown.size()) ? &all[shown[static_cast<size_t>(row)]] : nullptr;
    }

    // Those that the text in Find is in, with the one `chosen` selected.
    void Show() {
        const std::string find = Lower(GetText(hwnd, kIdFind));
        const std::string select = chosen;  // which selecting a row changes
        HWND list = GetDlgItem(hwnd, kIdList);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        shown.clear();
        int row = 0;
        for (size_t i = 0; i < all.size(); ++i) {
            const SavedCredential& c = all[i];
            const std::string uses = Joined(CredentialUses(settings, c.ref));
            if (!find.empty() && Lower(c.name + "\n" + c.user + "\n" + c.keptIn + "\n" + uses + "\n" + c.ref).find(find) == std::string::npos) continue;
            if (c.ref == select) row = static_cast<int>(shown.size());
            SetRow(list, static_cast<int>(shown.size()), {Utf8ToWide(c.name), Utf8ToWide(c.user), Utf8ToWide(c.keptIn), Utf8ToWide(uses)});
            shown.push_back(i);
        }
        SelectRow(list, row, static_cast<int>(shown.size()));
        UpdateButtons();
    }

    void Reload() {
        settings = ReadSettingsRoot();
        all = ListCredentials();
        // Termi-nous's own, such as a VNC view's, are used where they were saved and can't be named elsewhere.
        if (choosing) all.erase(std::remove_if(all.begin(), all.end(), [](const SavedCredential& c) { return c.own; }), all.end());
        all.insert(all.end(), managers.begin(), managers.end());
        Show();
    }

    void UpdateButtons() {
        const SavedCredential* c = Selected();
        const bool ours = c && !c->manager;
        EnableWindow(GetDlgItem(hwnd, kIdEdit), ours);
        EnableWindow(GetDlgItem(hwnd, kIdDelete), ours);
        EnableWindow(GetDlgItem(hwnd, kIdCopy), c && !c->own);
        if (choosing) EnableWindow(GetDlgItem(hwnd, IDOK), c != nullptr);
    }

    void Edit(bool add) {
        const SavedCredential* c = add ? nullptr : Selected();
        if (!add && (!c || c->manager)) return;
        const SavedCredential old = c ? *c : SavedCredential{};
        EditCredential box;
        box.plugins = plugins;
        box.old = add ? nullptr : &old;
        // The window that a password is chosen for has the old name, and would save that one again.
        box.canRename = add || (old.renamable && !choosing);
        if (!box.Run(hwnd)) return;
        std::string said = "Saved " + box.savedRef + ".";
        if (!add && box.savedRef != old.ref) {
            const auto changes = CredentialRenamed(settings = ReadSettingsRoot(), old.ref, box.savedRef);
            std::string error;
            if (!changes.empty() && !UpdateSettingsFile(changes, &error)) {
                ErrorBox(hwnd, Utf8ToWide("It has its new name, but settings.json still has the old one, " + old.ref + ": " + error), kHelp);
            } else if (!changes.empty()) {
                if (settingsChanged && *settingsChanged) (*settingsChanged)();
                said = "Saved " + box.savedRef + ", also where it is used.";
            }
        }
        if (add) SetText(hwnd, kIdFind, "");  // which selects a row, so before `chosen`
        chosen = box.savedRef;
        if (add) {
            CredentialRef parsed;
            if (ParseCredentialRef(chosen, parsed) && parsed.kind == CredentialRef::Manager)
                managers.push_back({chosen, chosen, "", "Password manager", false, false, false, true});
        }
        Reload();
        Say(said);
    }

    void Delete() {
        const SavedCredential* c = Selected();
        if (!c || c->manager) return;
        const SavedCredential old = *c;
        const std::vector<std::string> uses = CredentialUses(settings, old.ref);
        std::string ask = "Delete the credential \"" + old.name + "\" (" + old.keptIn + ")? This can't be undone.";
        if (!uses.empty()) ask += "\n\nIt is used by " + Joined(uses) + ", which won't find it any more.";
        else if (!old.renamable && !old.own) ask += "\n\nAnother program saved it, and may ask you to sign in again.";
        if (MessageBoxW(hwnd, Utf8ToWide(ask).c_str(), L"Termi-nous", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        std::string error;
        if (!DeleteCredential(old.ref, &error)) {
            ErrorBox(hwnd, Utf8ToWide(error), kHelp);
            return;
        }
        chosen.clear();
        Reload();
        Say("Deleted \"" + old.name + "\".");
    }

    void LookInManagers() {
        if (!plugins) return;
        Say("Looking in the password managers...");
        HCURSOR before = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        const auto found = plugins->ListSecrets();
        SetCursor(before);
        managers.clear();
        for (const auto& [ref, label] : found) {
            const size_t from = label.rfind("   - ");  // "<title> (<user>)   - <manager>"
            managers.push_back({ref, label.substr(0, from), "", from == std::string::npos ? "Password manager" : label.substr(from + 5),
                                false, false, false, true});
        }
        Reload();
        Say(found.empty() ? "No password manager answered: is one unlocked (Ctrl+Shift+U)?"
                          : std::to_string(found.size()) + " entries from the password managers. Edit and delete them there.");
        SetFocus(GetDlgItem(hwnd, kIdList));
    }

    void Copy() {
        const SavedCredential* c = Selected();
        if (!c || c->own) return;
        CopyWideToClipboard(hwnd, Utf8ToWide(c->ref));
        Say("Copied " + c->ref + ".");
    }

    void Use() {
        const SavedCredential* c = Selected();
        if (!choosing || !c) return;
        chosen = c->ref;
        EndDialog(hwnd, IDOK);
    }

    void Start() {
        HWND list = GetDlgItem(hwnd, kIdList);
        SetColumns(list, {{L"Name", 34}, {L"User name", 20}, {L"Kept in", 20}, {L"Used by", 26}});
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
        EnableWindow(GetDlgItem(hwnd, kIdManagers), plugins && plugins->CanListSecrets());
        CenterOnOwner(hwnd);
        Reload();
        Say(std::to_string(all.size()) + (all.size() == 1 ? " credential" : " credentials") + ". Passwords are never shown, and settings.json has only their names.");
        SetFocus(list);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<CredentialsBox*>(lParam);
            self->hwnd = hwnd;
            self->Start();
            return FALSE;
        }
        auto* self = reinterpret_cast<CredentialsBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom != kIdList) return FALSE;
            if (n->code == LVN_ITEMCHANGED) {
                if (const SavedCredential* c = self->Selected()) self->chosen = c->ref;
                self->UpdateButtons();
            } else if (n->code == NM_DBLCLK) {
                if (self->choosing) self->Use();
                else self->Edit(false);
            } else if (n->code == LVN_KEYDOWN) {
                const WORD key = reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey;
                if (key == VK_DELETE) self->Delete();
                else if (key == VK_F2) self->Edit(false);
            }
            return TRUE;
        }
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdFind:
                if (HIWORD(wParam) == EN_CHANGE) self->Show();
                return TRUE;
            case kIdAdd: self->Edit(true); return TRUE;
            case kIdEdit: self->Edit(false); return TRUE;
            case kIdDelete: self->Delete(); return TRUE;
            case kIdCopy: self->Copy(); return TRUE;
            case kIdManagers: self->LookInManagers(); return TRUE;
            case IDHELP: OpenHelp(kHelp); return TRUE;
            case IDOK: self->Use(); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }
};

}  // namespace

void ShowCredentialsDialog(HWND owner, const PluginManager& plugins, const std::function<void()>& settingsChanged) {
    CredentialsBox box;
    box.plugins = &plugins;
    box.settingsChanged = &settingsChanged;
    box.Run(owner);
}

bool ChooseCredential(HWND owner, const PluginManager* plugins, std::string& ref) {
    CredentialsBox box;
    box.plugins = plugins;
    box.choosing = true;
    box.chosen = ref;
    if (!box.Run(owner) || box.chosen.empty()) return false;
    ref = box.chosen;
    return true;
}

}  // namespace tn
