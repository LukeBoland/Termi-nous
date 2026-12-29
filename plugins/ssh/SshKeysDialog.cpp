#include "SshKeysDialog.h"

#include "AskPassBroker.h"
#include "../PluginKit.h"

#include <commctrl.h>
#include <commdlg.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "DialogKit.h"
#include "SshKeys.h"
#include "Utf.h"
#include "GuardedProc.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")

namespace tn {

namespace {

enum : WORD {
    kIdKeyList = 400,
    kIdKeyGen,
    kIdKeyImport,
    kIdKeyCopy,
    kIdKeyDelete,
    kIdHostList = 420,
    kIdHostRemove,
    kIdRefresh,
    kIdStatus,

    // Generate SSH Key sub-dialog
    kIdGenType = 450,
    kIdGenName,
    kIdGenComment,
    kIdGenPass,
    kIdGenConfirm,
};

constexpr SshKeyType kAllTypes[] = {
    SshKeyType::Ed25519,
    SshKeyType::Rsa4096,
    SshKeyType::Ecdsa256,
    SshKeyType::Ed25519Sk,
    SshKeyType::EcdsaSk,
};

std::string UniqueDefaultName(const std::wstring& sshDir, SshKeyType type) {
    const std::string base = DefaultKeyNameForType(type);
    std::error_code ec;
    const std::filesystem::path dir(sshDir);
    if (!std::filesystem::exists(dir / Utf8ToWide(base), ec)) return base;
    for (int i = 2; i < 100; ++i) {
        const std::string candidate = base + "_" + std::to_string(i);
        if (!std::filesystem::exists(dir / Utf8ToWide(candidate), ec)) return candidate;
    }
    return base;
}

void CopyToClipboard(HWND owner, const std::wstring& text) {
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

struct GenerateKeyDialog {
    std::wstring sshDir;
    HWND hwnd = nullptr;
    std::string lastDefault;
    std::string generatedName;

    bool Run(HWND owner) {
        TemplateBuilder t(L"Generate SSH Key", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
                          0, 0, 250, 156);
        t.Add(kStatic, L"&Type:", kNoId, SS_LEFT, 10, 12, 52, 9);
        t.Add(kComboBox, L"", kIdGenType, WS_TABSTOP | CBS_DROPDOWNLIST, 66, 10, 174, 80);
        t.Add(kStatic, L"&File name:", kNoId, SS_LEFT, 10, 32, 52, 9);
        t.Add(kEditBox, L"", kIdGenName, WS_TABSTOP | ES_AUTOHSCROLL, 66, 30, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Co&mment:", kNoId, SS_LEFT, 10, 52, 52, 9);
        t.Add(kEditBox, L"", kIdGenComment, WS_TABSTOP | ES_AUTOHSCROLL, 66, 50, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Passphrase:", kNoId, SS_LEFT, 10, 72, 52, 9);
        t.Add(kEditBox, L"", kIdGenPass, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 66, 70, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"C&onfirm:", kNoId, SS_LEFT, 10, 92, 52, 9);
        t.Add(kEditBox, L"", kIdGenConfirm, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 66, 90, 174, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Leave passphrase blank for a key without one. Keys are saved in your .ssh folder with owner-only permissions.",
              kNoId, SS_LEFT, 10, 108, 230, 20);
        t.Add(kButton, L"&Generate", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 128, 134, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 186, 134, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    SshKeyType SelectedType() const {
        const LRESULT sel = SendDlgItemMessageW(hwnd, kIdGenType, CB_GETCURSEL, 0, 0);
        if (sel >= 0 && static_cast<size_t>(sel) < std::size(kAllTypes)) return kAllTypes[sel];
        return SshKeyType::Ed25519;
    }

    void ClearPassFields() {
        SetText(hwnd, kIdGenPass, "");
        SetText(hwnd, kIdGenConfirm, "");
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        for (SshKeyType t : kAllTypes) {
            const std::wstring label = Utf8ToWide(SshKeyTypeLabel(t));
            SendDlgItemMessageW(hwnd, kIdGenType, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        }
        SendDlgItemMessageW(hwnd, kIdGenType, CB_SETCURSEL, 0, 0);
        lastDefault = UniqueDefaultName(sshDir, SshKeyType::Ed25519);
        SetText(hwnd, kIdGenName, lastDefault);
    }

    void OnTypeChanged() {
        const std::string cur = GetText(hwnd, kIdGenName);
        if (cur.empty() || cur == lastDefault) {
            lastDefault = UniqueDefaultName(sshDir, SelectedType());
            SetText(hwnd, kIdGenName, lastDefault);
        }
    }

    void OnOk() {
        SshKeySpec spec;
        spec.type = SelectedType();
        spec.name = GetText(hwnd, kIdGenName);
        spec.comment = GetText(hwnd, kIdGenComment);
        std::string pass = GetSecretText(hwnd, kIdGenPass);
        std::string confirm = GetSecretText(hwnd, kIdGenConfirm);
        auto wipe = [&] {
            if (!pass.empty()) SecureZeroMemory(pass.data(), pass.size());
            if (!confirm.empty()) SecureZeroMemory(confirm.data(), confirm.size());
        };
        if (pass != confirm) {
            wipe();
            ErrorBox(hwnd, L"The passphrases don't match.", HelpAt{"Keys and known hosts"});
            SetFocus(GetDlgItem(hwnd, kIdGenConfirm));
            return;
        }
        std::string error = ValidateKeyName(spec.name);
        if (error.empty()) error = ValidateKeyComment(spec.comment);
        if (!error.empty()) {
            wipe();
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Keys and known hosts"});
            SetFocus(GetDlgItem(hwnd, kIdGenName));
            return;
        }
        HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        // A passphrase reaches ssh-keygen through its askpass (Termi-nous run again, asking this plugin's broker for
        // it), never on its command line or in its environment, where other programs could read it.
        std::vector<std::wstring> askPassEnv;
        std::string secretRef;
        std::wstring broker;
        if (!pass.empty() && plugin::Host() && askpass::GrantSecret(pass, secretRef, broker)) {
            askPassEnv = {std::wstring(L"SSH_ASKPASS=") + plugin::Host()->ProgramPath(plugin::Host()->host),
                          L"SSH_ASKPASS_REQUIRE=force", L"TERMINOUS_ASKPASS=1", L"TERMINOUS_ASKPASS_BROKER=" + broker,
                          L"TERMINOUS_ASKPASS_SECRET=" + Utf8ToWide(secretRef)};
        }
        const bool ok = GenerateSshKey(sshDir, spec, pass, error, askPassEnv);
        if (!secretRef.empty()) askpass::Revoke(secretRef);
        wipe();
        SetCursor(old);
        if (!ok) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Keys and known hosts"});
            return;
        }
        generatedName = spec.name;
        ClearPassFields();
        EndDialog(hwnd, IDOK);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<GenerateKeyDialog*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<GenerateKeyDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdGenType:
                if (HIWORD(wParam) == CBN_SELCHANGE) self->OnTypeChanged();
                return TRUE;
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL:
                self->ClearPassFields();
                EndDialog(hwnd, IDCANCEL);
                return TRUE;
        }
        return FALSE;
    }
};

struct KeysDialog {
    std::wstring sshDir;
    HWND hwnd = nullptr;
    std::vector<SshKeyInfo> keys;
    std::vector<KnownHostEntry> knownHosts;

    void Run(HWND owner) {
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&icc);
        TemplateBuilder t(L"SSH Keys & Known Hosts", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
                          0, 0, 396, 294);
        t.Add(kStatic, L"SSH &Keys:", kNoId, SS_LEFT, 10, 8, 200, 9);
        t.Add(WC_LISTVIEWW, L"", kIdKeyList,
              WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
              10, 20, 376, 102);
        t.Add(kButton, L"&Generate...", kIdKeyGen, WS_TABSTOP | BS_PUSHBUTTON, 10, 126, 62, 15);
        t.Add(kButton, L"&Import...", kIdKeyImport, WS_TABSTOP | BS_PUSHBUTTON, 76, 126, 56, 15);
        t.Add(kButton, L"&Copy Public Key", kIdKeyCopy, WS_TABSTOP | BS_PUSHBUTTON, 136, 126, 76, 15);
        t.Add(kButton, L"&Delete", kIdKeyDelete, WS_TABSTOP | BS_PUSHBUTTON, 216, 126, 50, 15);

        t.Add(kStatic, L"Known &Hosts (~/.ssh/known_hosts):", kNoId, SS_LEFT, 10, 149, 260, 9);
        t.Add(WC_LISTVIEWW, L"", kIdHostList,
              WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
              10, 161, 376, 86);
        t.Add(kButton, L"&Remove Entry", kIdHostRemove, WS_TABSTOP | BS_PUSHBUTTON, 10, 251, 68, 15);
        t.Add(kButton, L"Re&fresh", kIdRefresh, WS_TABSTOP | BS_PUSHBUTTON, 82, 251, 52, 15);

        t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 10, 274, 258, 10);
        t.Add(kButton, L"Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 274, 271, 54, 15);
        t.Add(kButton, L"Close", IDCANCEL, WS_TABSTOP | BS_DEFPUSHBUTTON, 332, 271, 54, 15);

        DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>, reinterpret_cast<LPARAM>(this));
    }

    int SelectedKey() const {
        const int r = static_cast<int>(SendDlgItemMessageW(hwnd, kIdKeyList, LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
        return r >= 0 && r < static_cast<int>(keys.size()) ? r : -1;
    }

    int SelectedHost() const {
        const int r = static_cast<int>(SendDlgItemMessageW(hwnd, kIdHostList, LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
        return r >= 0 && r < static_cast<int>(knownHosts.size()) ? r : -1;
    }

    void SetStatus(const std::string& msg) { SetDlgItemTextW(hwnd, kIdStatus, Utf8ToWide(msg).c_str()); }

    void UpdateButtons() {
        const int k = SelectedKey();
        const bool haveKey = k >= 0;
        const bool havePub = haveKey && keys[static_cast<size_t>(k)].hasPublic;
        EnableWindow(GetDlgItem(hwnd, kIdKeyCopy), havePub);
        EnableWindow(GetDlgItem(hwnd, kIdKeyDelete), haveKey);
        EnableWindow(GetDlgItem(hwnd, kIdHostRemove), SelectedHost() >= 0);
    }

    void Refresh(const std::string& selectKeyName = {}) {
        keys = ListSshKeys(sshDir);
        std::string khError;
        ReadKnownHostsFile(sshDir, knownHosts, khError);

        HWND kl = GetDlgItem(hwnd, kIdKeyList);
        SendMessageW(kl, LVM_DELETEALLITEMS, 0, 0);
        int pickKey = 0;
        for (size_t i = 0; i < keys.size(); ++i) {
            const SshKeyInfo& k = keys[i];
            if (!selectKeyName.empty() && k.name == selectKeyName) pickKey = static_cast<int>(i);
            SetRow(kl, static_cast<int>(i),
                   {Utf8ToWide(k.name), Utf8ToWide(k.algorithm), k.encrypted ? L"Yes" : L"No",
                    Utf8ToWide(k.hasPublic ? k.fingerprint : "(no .pub)"), Utf8ToWide(k.comment)});
        }
        SelectRow(kl, pickKey, static_cast<int>(keys.size()));

        HWND hl = GetDlgItem(hwnd, kIdHostList);
        SendMessageW(hl, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < knownHosts.size(); ++i) {
            const KnownHostEntry& e = knownHosts[i];
            std::string hostDisplay = e.hashed ? "(hashed) " + e.hosts : e.hosts;
            if (!e.marker.empty()) hostDisplay = e.marker + " " + hostDisplay;
            SetRow(hl, static_cast<int>(i), {Utf8ToWide(hostDisplay), Utf8ToWide(e.algorithm), Utf8ToWide(e.fingerprint)});
        }
        SelectRow(hl, 0, static_cast<int>(knownHosts.size()));

        if (!khError.empty()) {
            SetStatus(khError);
        } else {
            SetStatus(std::to_string(keys.size()) + (keys.size() == 1 ? " key, " : " keys, ") +
                      std::to_string(knownHosts.size()) +
                      (knownHosts.size() == 1 ? " known host." : " known hosts."));
        }
        UpdateButtons();
    }

    void OnGenerate() {
        GenerateKeyDialog g{sshDir};
        if (g.Run(hwnd)) {
            Refresh(g.generatedName);
            SetStatus("Generated " + g.generatedName + ".");
        }
    }

    void OnImport() {
        std::wstring path(32768, L'\0');
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = L"All files\0*.*\0";
        ofn.lpstrFile = path.data();
        ofn.nMaxFile = static_cast<DWORD>(path.size());
        ofn.lpstrTitle = L"Import SSH private key";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&ofn)) return;
        const std::filesystem::path src(path.c_str());
        const std::string name = WideToUtf8(src.filename().wstring());
        std::string error;
        if (!ImportSshKey(sshDir, src.wstring(), name, error)) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Keys and known hosts"});
            return;
        }
        Refresh(name);
        SetStatus("Imported " + name + ".");
    }

    void OnCopyPublic() {
        const int idx = SelectedKey();
        if (idx < 0) return;
        const SshKeyInfo& k = keys[static_cast<size_t>(idx)];
        if (!k.hasPublic || k.publicKey.empty()) return;
        CopyToClipboard(hwnd, Utf8ToWide(k.publicKey));
        SetStatus("Copied public key for " + k.name + ".");
    }

    void OnDeleteKey() {
        const int idx = SelectedKey();
        if (idx < 0) return;
        const SshKeyInfo key = keys[static_cast<size_t>(idx)];
        const std::wstring prompt = L"Delete SSH key \"" + Utf8ToWide(key.name) +
                                    (key.hasPublic ? L"\" and its .pub file?" : L"\"?") +
                                    L"\n\nThis removes the files from disk and cannot be undone.";
        if (MessageBoxW(hwnd, prompt.c_str(), L"Termi-nous", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        std::string error;
        if (!DeleteSshKey(key, error)) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Keys and known hosts"});
            return;
        }
        Refresh();
        SetStatus("Deleted " + key.name + ".");
    }

    void OnRemoveHost() {
        const int idx = SelectedHost();
        if (idx < 0) return;
        const KnownHostEntry entry = knownHosts[static_cast<size_t>(idx)];
        const std::wstring prompt = L"Remove \"" + Utf8ToWide(entry.hosts) + L"\" (" + Utf8ToWide(entry.algorithm) +
                                    L") from known_hosts?";
        if (MessageBoxW(hwnd, prompt.c_str(), L"Termi-nous", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
        std::string error;
        if (!RemoveKnownHostEntry(sshDir, entry.lineIndex, error)) {
            ErrorBox(hwnd, Utf8ToWide(error), HelpAt{"Keys and known hosts"});
            return;
        }
        Refresh();
        SetStatus("Removed known_hosts entry for " + entry.hosts + ".");
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        HWND kl = GetDlgItem(hwnd, kIdKeyList);
        SetColumns(kl, {{L"Name", 20}, {L"Type", 16}, {L"Passphrase", 12}, {L"Fingerprint", 34}, {L"Comment", 18}});
        SendMessageW(kl, LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
        HWND hl = GetDlgItem(hwnd, kIdHostList);
        SetColumns(hl, {{L"Host", 36}, {L"Type", 18}, {L"Fingerprint", 46}});
        SendMessageW(hl, LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
        Refresh();
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<KeysDialog*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<KeysDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if ((n->idFrom == kIdKeyList || n->idFrom == kIdHostList) && n->code == LVN_ITEMCHANGED) {
                self->UpdateButtons();
                return TRUE;
            }
            if (n->idFrom == kIdKeyList && n->code == NM_DBLCLK) {
                self->OnCopyPublic();
                return TRUE;
            }
            return FALSE;
        }
        if (msg == WM_COMMAND) {
            switch (LOWORD(wParam)) {
                case kIdKeyGen: self->OnGenerate(); return TRUE;
                case kIdKeyImport: self->OnImport(); return TRUE;
                case kIdKeyCopy: self->OnCopyPublic(); return TRUE;
                case kIdKeyDelete: self->OnDeleteKey(); return TRUE;
                case kIdHostRemove: self->OnRemoveHost(); return TRUE;
                case kIdRefresh: self->Refresh(); return TRUE;
                case IDHELP: OpenHelp(HelpAt{"Keys and known hosts"}); return TRUE;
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

void ShowSshKeysDialog(HWND owner, const std::wstring& sshDir) {
    KeysDialog d;
    d.sshDir = sshDir.empty() ? DefaultSshDirectory() : sshDir;
    d.Run(owner);
}

}  // namespace tn
