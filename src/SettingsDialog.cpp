#include "SettingsDialog.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <utility>

#include "CredentialsDialog.h"
#include "DialogKit.h"
#include "PluginIcons.h"
#include "SecretVault.h"
#include "Utf.h"
#include "GuardedProc.h"

// Themed controls.
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace tn {

namespace {

enum : WORD {
    kIdTabs = 90,
    kIdList = 100, kIdUp, kIdDown, kIdAutoHide, kIdFocused, kIdPointer, kIdTerminal, kIdStartAtLogin, kIdExplorerMenu,
    kIdCheckUpdates = 120, kIdLastCheck,
    kIdShortcuts = 200, kIdShortcutFilter, kIdShortcutFilterClear, kIdCapture, kIdClear, kIdDefault, kIdResetAll,
    kIdPlugins = 210, kIdPluginSettings, kIdPluginFolder, kIdPluginAbout,
    kIdPlugIcon = 219, kIdPlugTitle = 220, kIdPlugSubtitle, kIdPlugList, kIdPlugDetails,
    kIdPlugAction0 = 230, kIdPlugAction1, kIdPlugAction2, kIdPlugAction3, kIdPlugAction4,
    kIdAboutIcon = 240, kIdAboutTitle, kIdAboutSubtitle, kIdAboutCopyright, kIdAboutLinks,
    kIdAboutGplBtn, kIdAboutLicenseBtn, kIdAboutLicenses, kIdAboutUpdateBtn,
    kIdMoreFilter = 260, kIdMoreList, kIdMoreAbout, kIdMoreChoice, kIdMoreText, kIdMoreJson, kIdMoreDefault,
    kIdName = 140, kIdNote,  // in the small boxes that ask for text
    kIdFillSaved, kIdChooseSaved,  // in the askpass box: a saved password
};

constexpr UINT kMsgPressed = WM_APP + 1;  // a shortcut was pressed in the capture box
constexpr UINT kMsgTogglePlugin = WM_APP + 2;  // wParam: the row; lParam: whether to load it

// Rows of the Shortcuts page that aren't actions in the terminal window.
constexpr const char* kRowPanel = "@panel";
constexpr const char* kRowSettings = "@settings";
constexpr const char* kRowTabs = "@tabs";
std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool IsTabKey(const KeyChord& c) { return c.vk >= VK_F1 && c.vk <= VK_F12; }


// A small modal box that asks for one line of text.
struct TextPrompt {
    std::wstring title, prompt;
    std::string value;
    HWND hwnd = nullptr;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<TextPrompt*>(lParam);
            self->hwnd = hwnd;
            CenterOnOwner(hwnd);
            SetDlgItemTextW(hwnd, kIdNote, self->prompt.c_str());
            SetText(hwnd, kIdName, self->value);
            SendDlgItemMessageW(hwnd, kIdName, EM_SETSEL, 0, -1);
            SetFocus(GetDlgItem(hwnd, kIdName));
            return FALSE;  // the focus has been set
        }
        auto* self = reinterpret_cast<TextPrompt*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK) {
            self->value = GetText(hwnd, kIdName);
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

namespace {

// What ssh asked: a secret to type, a question to answer yes or no, or something just to show.
struct AskPassBox {
    enum Kind { Secret, YesNoAnswer, Confirm, Notice } kind = Secret;
    std::wstring prompt;
    std::wstring answer;
    std::string saved;   // the saved password the host names ("vault:...", "cred:..." or a password manager's), if any
    std::wstring broker; // TERMINOUS_ASKPASS_BROKER: "<window>:<token>", for a password manager's entry
    HWND brokerWindow = nullptr;
    std::string brokerAnswer;  // its reply: "1" and the password, or "0" and why not
    bool brokerAnswered = false;

    // A password manager's entry, from the Termi-nous that started ssh (see kAskPassRequest).
    bool AskBroker(HWND hwnd, const std::string& ref, std::string& secret, std::string& why) {
        const size_t colon = broker.find(L':');
        if (colon == std::wstring::npos) {
            why = "The password " + ref + " is a password manager's, and the Termi-nous that started ssh can't be asked for it.";
            return false;
        }
        brokerWindow = reinterpret_cast<HWND>(static_cast<uintptr_t>(_wcstoui64(broker.substr(0, colon).c_str(), nullptr, 10)));
        DWORD pid = 0;
        if (!IsWindow(brokerWindow) || !GetWindowThreadProcessId(brokerWindow, &pid)) {
            why = "The Termi-nous that started ssh isn't running any more.";
            return false;
        }
        AllowSetForegroundWindow(pid);  // so that a master password box there comes to the front
        std::string request = WideToUtf8(broker.substr(colon + 1)) + "\n" + ref;
        COPYDATASTRUCT data{kAskPassRequest, static_cast<DWORD>(request.size()), request.data()};
        brokerAnswered = false;
        DWORD_PTR result = 0;
        // Long enough for a master password to be typed there; this box's own messages go on meanwhile.
        SendMessageTimeoutW(brokerWindow, WM_COPYDATA, reinterpret_cast<WPARAM>(hwnd), reinterpret_cast<LPARAM>(&data),
                            SMTO_NORMAL, 300000, &result);
        SecureZeroMemory(request.data(), request.size());
        if (!brokerAnswered || brokerAnswer.empty()) {
            why = "The password " + ref + " couldn't be got from Termi-nous.";
            return false;
        }
        const bool ok = brokerAnswer[0] == '1';
        if (ok) secret = brokerAnswer.substr(1);
        else why = brokerAnswer.substr(1);
        SecureZeroMemory(brokerAnswer.data(), brokerAnswer.size());
        brokerAnswer.clear();
        return ok;
    }

    // The password `ref` names, as the answer: true if it could be read.
    bool UseSaved(HWND hwnd, const std::string& ref) {
        std::string secret, why;
        if (IsManagerRef(ref)) {
            if (!AskBroker(hwnd, ref, secret, why)) {
                ErrorBox(hwnd, Utf8ToWide(why), HelpAt{"Secret Vault and saved passwords"});
                return false;
            }
            answer = Utf8ToWide(secret);
            WipeString(secret);
            return true;
        }
        if (!ReadCredentialRef(ref, secret)) {
            ErrorBox(hwnd, Utf8ToWide("The saved password " + ref + " couldn't be read from Windows Credential Manager."), HelpAt{"Secret Vault and saved passwords"});
            return false;
        }
        answer = Utf8ToWide(secret);
        WipeString(secret);
        return true;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<AskPassBox*>(lParam);
            SetDlgItemTextW(hwnd, kIdNote, self->prompt.c_str());
            if (self->kind != Secret) ShowWindow(GetDlgItem(hwnd, kIdName), SW_HIDE);
            // A saved password: filled only when chosen, which is the approval for this use.
            if (self->kind != Secret || self->saved.empty()) ShowWindow(GetDlgItem(hwnd, kIdFillSaved), SW_HIDE);
            else SetDlgItemTextW(hwnd, kIdFillSaved, Utf8ToWide("&Fill from " + self->saved).c_str());
            if (self->kind != Secret) ShowWindow(GetDlgItem(hwnd, kIdChooseSaved), SW_HIDE);
            if (self->kind == YesNoAnswer || self->kind == Confirm) {
                SetDlgItemTextW(hwnd, IDOK, L"&Yes");
                SetDlgItemTextW(hwnd, IDCANCEL, L"&No");
            } else if (self->kind == Notice) {
                ShowWindow(GetDlgItem(hwnd, IDCANCEL), SW_HIDE);
            }
            // In the middle of the monitor the mouse is on, above the terminal, which is always on top.
            POINT cursor{};
            GetCursorPos(&cursor);
            MONITORINFO mi{sizeof(mi)};
            RECT r{};
            if (GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi) && GetWindowRect(hwnd, &r))
                SetWindowPos(hwnd, HWND_TOPMOST, (mi.rcWork.left + mi.rcWork.right - (r.right - r.left)) / 2,
                             (mi.rcWork.top + mi.rcWork.bottom - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE);
            SetForegroundWindow(hwnd);
            SetFocus(GetDlgItem(hwnd, self->kind == Secret ? kIdName : IDOK));
            return FALSE;
        }
        auto* self = reinterpret_cast<AskPassBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (self && msg == WM_COPYDATA) {
            // The broker's reply, from the window asked and no other.
            const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
            if (!data || data->dwData != kAskPassReply || reinterpret_cast<HWND>(wParam) != self->brokerWindow ||
                !self->brokerWindow || !data->lpData || data->cbData == 0 || data->cbData > 8192)
                return FALSE;
            self->brokerAnswer.assign(static_cast<const char*>(data->lpData), data->cbData);
            self->brokerAnswered = true;
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, TRUE);
            return TRUE;
        }
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == kIdFillSaved) {
            if (self->UseSaved(hwnd, self->saved)) EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == kIdChooseSaved) {
            std::string ref;
            if (ChooseCredential(hwnd, nullptr, ref) && self->UseSaved(hwnd, ref))
                EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDOK) {
            if (self->kind == Secret) {
                HWND edit = GetDlgItem(hwnd, kIdName);
                self->answer.assign(static_cast<size_t>(GetWindowTextLengthW(edit)) + 1, L'\0');
                self->answer.resize(static_cast<size_t>(GetWindowTextW(edit, self->answer.data(),
                                                                       static_cast<int>(self->answer.size()))));
                SetWindowTextW(edit, L"");
            } else if (self->kind == YesNoAnswer) {
                self->answer = L"yes";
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

std::wstring EnvironmentValue(const wchar_t* name) {
    std::wstring value(32767, L'\0');
    value.resize(GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size())));
    return value;
}

}  // namespace

namespace {

// The window a broker's reply comes to when no box is shown (see RunAskPass).
LRESULT CALLBACK DirectAskPassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* box = reinterpret_cast<AskPassBox*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (box && msg == WM_COPYDATA) {
        const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
        if (!data || data->dwData != kAskPassReply || reinterpret_cast<HWND>(wParam) != box->brokerWindow ||
            !box->brokerWindow || !data->lpData || data->cbData == 0 || data->cbData > 8192)
            return FALSE;
        box->brokerAnswer.assign(static_cast<const char*>(data->lpData), data->cbData);
        box->brokerAnswered = true;
        return TRUE;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// A secret of the Termi-nous that started this (such as a new key's passphrase for ssh-keygen), read from its broker
// and written out with no box: only a "once:" reference, which that Termi-nous made for this alone.
int AnswerFromBroker(const std::string& ref) {
    if (ref.rfind("once:", 0) != 0) return 1;
    AskPassBox box;
    box.broker = EnvironmentValue(L"TERMINOUS_ASKPASS_BROKER");
    WNDCLASSW wc{};
    wc.lpfnWndProc = GuardedWindowProc<DirectAskPassProc>;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"TermiNousAskPassDirect";
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) return 1;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&box));
    std::string secret, why;
    const bool ok = box.AskBroker(hwnd, ref, secret, why);
    DestroyWindow(hwnd);
    if (!ok) return 1;
    std::string out = secret + "\n";
    WipeString(secret);
    HANDLE stdOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD written = 0;
    const bool wrote = stdOut && stdOut != INVALID_HANDLE_VALUE &&
                       WriteFile(stdOut, out.data(), static_cast<DWORD>(out.size()), &written, nullptr);
    SecureZeroMemory(out.data(), out.size());
    return wrote ? 0 : 1;
}

}  // namespace

int RunAskPass(const std::wstring& prompt) {
    if (const std::wstring direct = EnvironmentValue(L"TERMINOUS_ASKPASS_SECRET"); !direct.empty())
        return AnswerFromBroker(WideToUtf8(direct));
    AskPassBox box;
    box.prompt = prompt;
    // ssh's prompts end in a space, and its questions about host keys run over several lines.
    while (!box.prompt.empty() && (box.prompt.back() == L' ' || box.prompt.back() == L'\n')) box.prompt.pop_back();
    const std::wstring kind = EnvironmentValue(L"SSH_ASKPASS_PROMPT");
    if (kind == L"confirm") box.kind = AskPassBox::Confirm;
    else if (kind == L"none") box.kind = AskPassBox::Notice;
    else if (box.prompt.find(L"(yes/no") != std::wstring::npos) box.kind = AskPassBox::YesNoAnswer;
    const std::wstring purpose = EnvironmentValue(L"TERMINOUS_ASKPASS_TITLE");
    // The saved password the host names, offered for prompts that ask for one (not a key's passphrase).
    const std::string saved = WideToUtf8(EnvironmentValue(L"TERMINOUS_ASKPASS_CREDENTIAL"));
    std::wstring lower = box.prompt;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
    box.broker = EnvironmentValue(L"TERMINOUS_ASKPASS_BROKER");
    // A password manager's entry only with a broker to ask.
    if (ValidateCredentialRef(saved).empty() && (!IsManagerRef(saved) || !box.broker.empty()) &&
        lower.find(L"password") != std::wstring::npos)
        box.saved = saved;
    const std::wstring title = purpose.empty() ? L"Termi-nous: SSH" : L"Termi-nous: " + purpose;

    TemplateBuilder t(title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFOREGROUND, 0, 0, 280,
                      112);
    t.Add(kStatic, L"", kIdNote, SS_LEFT | SS_NOPREFIX | SS_EDITCONTROL, 10, 8, 260, 56);
    t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 10, 68, 260, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"&Fill from saved", kIdFillSaved, WS_TABSTOP | BS_PUSHBUTTON, 10, 90, 86, 15);
    t.Add(kButton, L"C&hoose saved...", kIdChooseSaved, WS_TABSTOP | BS_PUSHBUTTON, 100, 90, 54, 15);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 158, 90, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 216, 90, 54, 15);
    const INT_PTR result =
        DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), nullptr, GuardedDialogProc<AskPassBox::Proc>, reinterpret_cast<LPARAM>(&box));
    if (result != IDOK) {
        // ssh takes no answer as a refusal; for a yes or no question, say so.
        if (box.kind == AskPassBox::YesNoAnswer) box.answer = L"no";
        else return 1;
    }
    if (box.kind == AskPassBox::Confirm || box.kind == AskPassBox::Notice) return 0;

    std::string out = WideToUtf8(box.answer) + "\n";
    HANDLE stdOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD written = 0;
    const bool ok = stdOut && stdOut != INVALID_HANDLE_VALUE &&
                    WriteFile(stdOut, out.data(), static_cast<DWORD>(out.size()), &written, nullptr);
    SecureZeroMemory(out.data(), out.size());
    SecureZeroMemory(box.answer.data(), box.answer.size() * sizeof(wchar_t));
    return ok ? 0 : 1;
}

bool AskForText(HWND owner, const std::wstring& title, const std::wstring& prompt, std::string& value) {
    TextPrompt p{title, prompt, value};
    TemplateBuilder t(title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 232, 74);
    t.Add(kStatic, L"", kIdNote, SS_LEFT, 10, 8, 212, 9);
    t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 10, 22, 212, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 51, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 51, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<TextPrompt::Proc>,
                                reinterpret_cast<LPARAM>(&p)) != IDOK)
        return false;
    value = p.value;
    return true;
}


void SettingsDialog::Show(HMONITOR monitor, Page page, const DialogSettings& initial,
                          std::function<void(bool)> onCapture,
                          std::function<bool(HWND, const DialogSettings&)> onSave) {
    if (!hwnd_) {
        values_ = initial;
        moreEdited_.clear();
        monitor_ = monitor;
        firstPage_ = page;
        onCapture_ = std::move(onCapture);
        onSave_ = std::move(onSave);

        INITCOMMONCONTROLSEX icc{sizeof(icc),
                                 ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_LINK_CLASS};
        InitCommonControlsEx(&icc);

        TemplateBuilder t(L"Termi-nous Settings", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 476, 324);
        t.Add(L"ListBox", L"", kIdTabs,
              WS_TABSTOP | WS_VSCROLL | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
              7, 7, 134, 288, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"Save", IDOK, WS_TABSTOP | WS_GROUP | BS_DEFPUSHBUTTON, 357, 302, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 415, 302, 54, 15);
        CreateDialogIndirectParamW(GetModuleHandleW(nullptr), t.get(), nullptr, GuardedDialogProc<DialogProc>,
                                   reinterpret_cast<LPARAM>(this));
        if (!hwnd_) return;
    } else {
        SyncSections();
        RebuildPluginTabs();
        ShowPage(page);
    }
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
}

void SettingsDialog::Close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

// Serves the dialog and its pages, which pass their notifications to it.
INT_PTR CALLBACK SettingsDialog::DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_MEASUREITEM) {
        auto* mis = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
        if (mis && mis->CtlID == kIdTabs) {
            const UINT dpi = GetDpiForWindow(hwnd);
            mis->itemHeight = static_cast<UINT>(MulDiv(30, static_cast<int>(dpi ? dpi : 96), 96));
            return TRUE;
        }
    }
    if (msg == WM_INITDIALOG) SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
    auto* self = reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    return self ? self->OnMessage(hwnd, msg, wParam, lParam) : FALSE;
}

INT_PTR SettingsDialog::OnMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const bool main = (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD) == 0;
    switch (msg) {
        case WM_INITDIALOG:
            if (main) {
                hwnd_ = hwnd;
                OnInit();
            } else {
                EnableThemeDialogTexture(hwnd, ETDT_ENABLETAB);
            }
            return main;
        case WM_COMMAND:
            OnCommand(LOWORD(wParam), HIWORD(wParam));
            return TRUE;
        case kMsgTogglePlugin:
            TogglePlugin(static_cast<int>(wParam), lParam != 0);
            return TRUE;
        case kMsgPressed:
            AssignShortcut(SelectedShortcutIndex(), pressed_);
            return TRUE;
        case WM_DESTROY:
            if (main) SetCapturing(false);
            return FALSE;
        case WM_MEASUREITEM: {
            auto* mis = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
            if (main && mis && mis->CtlID == kIdTabs) {
                const UINT dpi = GetDpiForWindow(hwnd);
                mis->itemHeight = static_cast<UINT>(MulDiv(30, static_cast<int>(dpi ? dpi : 96), 96));
                return TRUE;
            }
            return FALSE;
        }
        case WM_DRAWITEM: {
            const auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            if (main && dis && dis->CtlID == kIdTabs) {
                OnDrawTabItem(dis);
                return TRUE;
            }
            return FALSE;
        }
        case WM_NOTIFY: {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom == kIdList && n->code == LVN_ITEMCHANGED && !filling_) {
                const auto* v = reinterpret_cast<const NMLISTVIEW*>(lParam);
                const UINT before = v->uOldState & LVIS_STATEIMAGEMASK, now = v->uNewState & LVIS_STATEIMAGEMASK;
                if (now && before && now != before) SetHidden(v->iItem, now == INDEXTOSTATEIMAGEMASK(1));
                UpdateButtons();
            } else if (n->idFrom == kIdMoreList) {
                const auto* v = reinterpret_cast<const NMLISTVIEW*>(lParam);
                if (n->code == LVN_ITEMCHANGED && !filling_ && (v->uNewState & LVIS_SELECTED)) ShowMore();
            } else if (n->idFrom == kIdShortcuts) {
                if (n->code == LVN_ITEMCHANGED && !filling_) UpdateButtons();
                else if (n->code == NM_DBLCLK && SelectedRow(kIdShortcuts) >= 0) SetFocus(Item(kIdCapture));
            } else if (n->idFrom == kIdPlugins) {
                if (n->code == LVN_ITEMCHANGED && !filling_) {
                    // A tick loads it; taking it away unloads it.
                    const auto* v = reinterpret_cast<const NMLISTVIEW*>(lParam);
                    const UINT before = v->uOldState & LVIS_STATEIMAGEMASK, now = v->uNewState & LVIS_STATEIMAGEMASK;
                    if (now && before && now != before)
                        PostMessageW(hwnd_, kMsgTogglePlugin, static_cast<WPARAM>(v->iItem),
                                     now == INDEXTOSTATEIMAGEMASK(2));
                    UpdateButtons();
                } else if (n->code == NM_DBLCLK) {
                    const int row = SelectedRow(kIdPlugins);
                    if (row >= 0 && row < static_cast<int>(pluginRows_.size()) &&
                        pluginRows_[static_cast<size_t>(row)].loaded) {
                        SelectPluginTabById(pluginRows_[static_cast<size_t>(row)].id);
                    }
                }
            } else if (n->idFrom == kIdAboutLinks && (n->code == NM_CLICK || n->code == NM_RETURN)) {
                const auto* link = reinterpret_cast<const NMLINK*>(lParam);
                if (link && wcsncmp(link->item.szUrl, L"https://", 8) == 0) {
                    ShellExecuteW(hwnd_, L"open", link->item.szUrl, nullptr, nullptr, SW_SHOWNORMAL);
                }
            }
            return FALSE;
        }
        case WM_CLOSE:
            if (main) Close();
            return TRUE;
        case WM_NCDESTROY:
            if (main) {
                if (boldFont_) {
                    DeleteObject(boldFont_);
                    boldFont_ = nullptr;
                }
                if (titleFont_) {
                    DeleteObject(titleFont_);
                    titleFont_ = nullptr;
                }
                pluginImageList_ = nullptr;  // went with its list view, which owns it
                if (appIconLarge_) {
                    DestroyIcon(appIconLarge_);
                    appIconLarge_ = nullptr;
                }
                for (auto& [id, hIcon] : iconsSmall_) {
                    if (hIcon) DestroyIcon(hIcon);
                }
                iconsSmall_.clear();
                for (auto& [id, hIcon] : iconsLarge_) {
                    if (hIcon) DestroyIcon(hIcon);
                }
                iconsLarge_.clear();
                hwnd_ = nullptr;
                for (HWND& page : pages_) page = nullptr;
            }
            return FALSE;
    }
    return FALSE;
}

void SettingsDialog::OnInit() {
    if (HFONT dlgFont = reinterpret_cast<HFONT>(SendMessageW(hwnd_, WM_GETFONT, 0, 0))) {
        LOGFONTW lf{};
        if (GetObjectW(dlgFont, sizeof(lf), &lf) > 0) {
            lf.lfWeight = FW_SEMIBOLD;
            boldFont_ = CreateFontIndirectW(&lf);
            lf.lfWeight = FW_BOLD;
            lf.lfHeight = MulDiv(lf.lfHeight, 125, 100);
            titleFont_ = CreateFontIndirectW(&lf);
        }
    }

    HWND tabs = GetDlgItem(hwnd_, kIdTabs);
    const UINT dpi = GetDpiForWindow(hwnd_);
    const int tabHeight = MulDiv(30, static_cast<int>(dpi), 96);
    SendMessageW(tabs, LB_SETITEMHEIGHT, 0, static_cast<LPARAM>(tabHeight));

    const DWORD pageStyle = WS_CHILD | DS_CONTROL;
    TemplateBuilder general(L"", pageStyle, 144, 7, 326, 288, WS_EX_CONTROLPARENT);
    general.Add(kStatic, L"Ta&bs to show, in order:", kNoId, SS_LEFT, 8, 6, 220, 9);
    general.Add(WC_LISTVIEWW, L"", kIdList,
                WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOCOLUMNHEADER, 8, 17, 240, 114);
    general.Add(kButton, L"Move &Up", kIdUp, WS_TABSTOP | BS_PUSHBUTTON, 256, 17, 62, 15);
    general.Add(kButton, L"Move &Down", kIdDown, WS_TABSTOP | BS_PUSHBUTTON, 256, 36, 62, 15);
    general.Add(kButton, L"&Auto-hide (slide the tabs and terminal up when not in use)", kIdAutoHide,
                WS_TABSTOP | BS_AUTOCHECKBOX, 8, 140, 308, 11);
    general.Add(kButton, L"&Start Termi-nous when I sign in to Windows", kIdStartAtLogin,
                WS_TABSTOP | BS_AUTOCHECKBOX, 8, 154, 308, 11);
    general.Add(kButton, L"Add \"Open in Termi-nous\" to &Explorer's menu for folders", kIdExplorerMenu,
                WS_TABSTOP | BS_AUTOCHECKBOX, 8, 168, 308, 11);
    general.Add(kButton, L"&Check for updates once a day", kIdCheckUpdates,
                WS_TABSTOP | BS_AUTOCHECKBOX, 8, 182, 308, 11);
    general.Add(kButton, L"Show on", kNoId, BS_GROUPBOX, 8, 200, 310, 58);
    general.Add(kButton, L"The monitor with the &focused window", kIdFocused,
                WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 16, 212, 288, 11);
    general.Add(kButton, L"The monitor with the mouse &pointer", kIdPointer, BS_AUTORADIOBUTTON, 16, 226, 288, 11);
    general.Add(kButton, L"&The monitor Termi-nous is on now", kIdTerminal, BS_AUTORADIOBUTTON, 16, 240, 288, 11);
    general.Add(kStatic, L"", kIdLastCheck, SS_LEFT | SS_NOPREFIX, 8, 264, 310, 9);

    TemplateBuilder more(L"", pageStyle, 144, 7, 326, 288, WS_EX_CONTROLPARENT);
    more.Add(kStatic, L"&Search:", kNoId, SS_LEFT, 8, 8, 30, 9);
    more.Add(kEditBox, L"", kIdMoreFilter, WS_TABSTOP | ES_AUTOHSCROLL, 40, 6, 278, 13, WS_EX_CLIENTEDGE);
    more.Add(WC_LISTVIEWW, L"", kIdMoreList,
             WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 24, 310, 128);
    more.Add(kStatic, L"", kIdMoreAbout, SS_LEFT | SS_NOPREFIX, 8, 157, 310, 27);
    more.Add(kStatic, L"&Value:", kNoId, SS_LEFT, 8, 190, 30, 9);
    more.Add(kComboBox, L"", kIdMoreChoice, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 40, 188, 212, 120);
    more.Add(kEditBox, L"", kIdMoreText, WS_TABSTOP | ES_AUTOHSCROLL, 40, 188, 212, 13, WS_EX_CLIENTEDGE);
    more.Add(kEditBox, L"", kIdMoreJson,
             WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL, 8, 206, 310, 76, WS_EX_CLIENTEDGE);
    more.Add(kButton, L"&Default", kIdMoreDefault, WS_TABSTOP | BS_PUSHBUTTON, 258, 187, 60, 15);

    TemplateBuilder plugins(L"", pageStyle, 144, 7, 326, 288, WS_EX_CONTROLPARENT);
    plugins.Add(kStatic, L"P&lugins (ticked ones are loaded; each loaded plugin appears as a tab on the left):",
                kNoId, SS_LEFT, 8, 6, 310, 18);
    plugins.Add(WC_LISTVIEWW, L"", kIdPlugins,
                WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 26, 240, 190);
    plugins.Add(kButton, L"&Settings...", kIdPluginSettings, WS_TABSTOP | BS_PUSHBUTTON, 256, 26, 62, 15);
    plugins.Add(kButton, L"Open &folder", kIdPluginFolder, WS_TABSTOP | BS_PUSHBUTTON, 256, 45, 62, 15);
    plugins.Add(kStatic, L"", kIdPluginAbout, SS_LEFT | SS_NOPREFIX, 8, 222, 310, 58);

    TemplateBuilder keys(L"", pageStyle, 144, 7, 326, 288, WS_EX_CONTROLPARENT);
    keys.Add(kStatic, L"&Search:", kNoId, SS_LEFT, 8, 8, 30, 9);
    keys.Add(kEditBox, L"", kIdShortcutFilter, WS_TABSTOP | ES_AUTOHSCROLL, 40, 6, 214, 13, WS_EX_CLIENTEDGE);
    keys.Add(kButton, L"Clear &filter", kIdShortcutFilterClear, WS_TABSTOP | BS_PUSHBUTTON, 258, 5, 60, 15);
    keys.Add(WC_LISTVIEWW, L"", kIdShortcuts,
             WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 24, 310, 198);
    keys.Add(kStatic, L"&Press new keys here:", kNoId, SS_LEFT, 8, 232, 74, 9);
    keys.Add(kEditBox, L"", kIdCapture, WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL, 86, 230, 134, 13, WS_EX_CLIENTEDGE);
    keys.Add(kButton, L"&Clear", kIdClear, WS_TABSTOP | BS_PUSHBUTTON, 224, 229, 44, 15);
    keys.Add(kButton, L"&Default", kIdDefault, WS_TABSTOP | BS_PUSHBUTTON, 272, 229, 46, 15);
    keys.Add(kButton, L"&Reset all to defaults", kIdResetAll, WS_TABSTOP | BS_PUSHBUTTON, 224, 252, 94, 15);

    TemplateBuilder about(L"", pageStyle, 144, 7, 326, 288, WS_EX_CONTROLPARENT);
    about.Add(kStatic, L"", kIdAboutIcon, SS_ICON | SS_CENTERIMAGE, 8, 6, 24, 24);
    about.Add(kStatic, L"", kIdAboutTitle, SS_LEFT | SS_NOPREFIX, 38, 6, 280, 14);
    about.Add(kStatic, L"Built by Luke Boland \u2014 2026", kIdAboutSubtitle, SS_LEFT | SS_NOPREFIX, 38, 21, 280, 11);
    about.Add(kStatic,
              L"Copyright \u00A9 2026 Luke Boland. All rights reserved.\r\n"
              L"Licensed under the GNU General Public License v3.0 or later (GPL-3.0-or-later).",
              kIdAboutCopyright, SS_LEFT | SS_NOPREFIX, 8, 36, 310, 20);
    about.Add(WC_LINK,
              L"License: <a href=\"https://www.gnu.org/licenses/gpl-3.0.html\">GNU GPLv3</a>"
              L"    |    Source: <a href=\"https://github.com/LukeBoland/Termi-nous\">github.com/LukeBoland/Termi-nous</a>",
              kIdAboutLinks, WS_TABSTOP, 8, 59, 310, 13);
    about.Add(kButton, L"Open &GPLv3...", kIdAboutGplBtn, WS_TABSTOP | BS_PUSHBUTTON, 8, 75, 76, 15);
    about.Add(kButton, L"View Local &LICENSE...", kIdAboutLicenseBtn, WS_TABSTOP | BS_PUSHBUTTON, 88, 75, 96, 15);
    about.Add(kButton, L"Check for &Updates...", kIdAboutUpdateBtn, WS_TABSTOP | BS_PUSHBUTTON, 188, 75, 92, 15);
    about.Add(kStatic, L"Copyright Notices && Third-Party Licenses:", kNoId, SS_LEFT, 8, 96, 310, 9);
    about.Add(kEditBox, L"", kIdAboutLicenses,
              WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
              8, 107, 310, 174, WS_EX_CLIENTEDGE);

    TemplateBuilder plugPage(L"", pageStyle, 144, 7, 326, 288, WS_EX_CONTROLPARENT);
    plugPage.Add(kStatic, L"", kIdPlugIcon, SS_ICON | SS_CENTERIMAGE, 8, 6, 20, 20);
    plugPage.Add(kStatic, L"", kIdPlugTitle, SS_LEFT | SS_NOPREFIX, 34, 4, 284, 14);
    plugPage.Add(kStatic, L"", kIdPlugSubtitle, SS_LEFT | SS_NOPREFIX, 34, 20, 284, 20);
    plugPage.Add(WC_LISTVIEWW, L"", kIdPlugList,
                 WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                 8, 44, 310, 174);
    plugPage.Add(kStatic, L"", kIdPlugDetails, SS_LEFT | SS_NOPREFIX, 8, 222, 310, 32);
    for (int i = 0; i < kMaxPluginActions; ++i) {
        plugPage.Add(kButton, L"", static_cast<WORD>(kIdPlugAction0 + i), WS_TABSTOP | BS_PUSHBUTTON,
                     static_cast<short>(8 + i * 62), 262, 60, 16);
    }

    const DLGTEMPLATE* templates[] = {general.get(), more.get(), keys.get(), plugins.get(), about.get(), plugPage.get()};
    for (int i = 0; i < kChildPageCount; ++i) {
        pages_[i] = CreateDialogIndirectParamW(GetModuleHandleW(nullptr), templates[i], hwnd_, GuardedDialogProc<DialogProc>,
                                               reinterpret_cast<LPARAM>(this));
        SetWindowPos(pages_[i], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    if (titleFont_) {
        SendDlgItemMessageW(pages_[kPluginPageIndex], kIdPlugTitle, WM_SETFONT,
                            reinterpret_cast<WPARAM>(titleFont_), FALSE);
        SendDlgItemMessageW(pages_[kAbout], kIdAboutTitle, WM_SETFONT,
                            reinterpret_cast<WPARAM>(titleFont_), FALSE);
    }
    if (boldFont_) {
        SendDlgItemMessageW(pages_[kAbout], kIdAboutSubtitle, WM_SETFONT,
                            reinterpret_cast<WPARAM>(boldFont_), FALSE);
    }
    {
        const int appIconSz = MulDiv(32, static_cast<int>(dpi), 96);
        appIconLarge_ = reinterpret_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(kIconIdApp),
                                                           IMAGE_ICON, appIconSz, appIconSz, LR_DEFAULTCOLOR));
        if (appIconLarge_) {
            SendDlgItemMessageW(pages_[kAbout], kIdAboutIcon, STM_SETICON,
                                reinterpret_cast<WPARAM>(appIconLarge_), 0);
        }
#ifdef TERMINOUS_VERSION
        SetText(pages_[kAbout], kIdAboutTitle, std::string("Termi-nous v") + TERMINOUS_VERSION);
#else
        SetText(pages_[kAbout], kIdAboutTitle, "Termi-nous");
#endif
        const std::wstring licenseText =
            L"Termi-nous\r\n"
            L"Copyright (c) 2026 Luke Boland. All rights reserved.\r\n"
            L"Built by Luke Boland — 2026.\r\n\r\n"
            L"This program is free software: you can redistribute it and/or modify it under the terms of the "
            L"GNU General Public License as published by the Free Software Foundation, either version 3 of the "
            L"License, or (at your option) any later version.\r\n\r\n"
            L"This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without "
            L"even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU "
            L"General Public License for more details: https://www.gnu.org/licenses/gpl-3.0.html\r\n\r\n"
            L"============================================================\r\n"
            L"THIRD-PARTY INCLUSIONS & LICENSES\r\n"
            L"============================================================\r\n\r\n"
            L"1. Microsoft Windows Console ConPTY (conpty.dll, OpenConsole.exe)\r\n"
            L"   Package: Microsoft.Windows.Console.ConPTY 1.25.261109001\r\n"
            L"   Source:  https://github.com/microsoft/terminal\r\n"
            L"   License: MIT License\r\n\r\n"
            L"   Copyright (c) Microsoft Corporation. All rights reserved.\r\n\r\n"
            L"   Permission is hereby granted, free of charge, to any person obtaining a copy of this software "
            L"and associated documentation files (the \"Software\"), to deal in the Software without restriction, "
            L"including without limitation the rights to use, copy, modify, merge, publish, distribute, "
            L"sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is "
            L"furnished to do so, subject to the following conditions:\r\n\r\n"
            L"   The above copyright notice and this permission notice shall be included in all copies or "
            L"substantial portions of the Software.\r\n\r\n"
            L"   THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING "
            L"BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND "
            L"NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, "
            L"DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, "
            L"OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.\r\n\r\n"
            L"------------------------------------------------------------\r\n\r\n"
            L"2. Microsoft Visual C++ Redistributable Runtime\r\n"
            L"   Bundled in the Windows MSI installer for C/C++ runtime support.\r\n"
            L"   Copyright (c) Microsoft Corporation. All rights reserved.\r\n"
            L"   Redistributed under the Microsoft Visual Studio Software License Terms.\r\n\r\n"
            L"------------------------------------------------------------\r\n\r\n"
            L"3. Dynamically Loaded Windows System Components (not redistributed)\r\n"
            L"   - Microsoft Edge WebView2 Runtime (optional, for Web Consoles)\r\n"
            L"   - Microsoft Remote Desktop ActiveX Control (mstscax.dll, for RDP plugin)\r\n"
            L"   - Windows OpenSSH Client (ssh.exe / sftp.exe, for SSH and PR diff sync)\r\n\r\n"
            L"------------------------------------------------------------\r\n\r\n"
            L"4. Plugin Icons & Brand Marks\r\n"
            L"   - Git and Docker icons are adapted from Simple Icons\r\n"
            L"     (https://simpleicons.org), dedicated to the public domain under CC0 1.0 Universal\r\n"
            L"     (https://creativecommons.org/publicdomain/zero/1.0/).\r\n"
            L"   - Git Logo by Jason Long is licensed under CC BY 3.0\r\n"
            L"     (https://creativecommons.org/licenses/by/3.0/).\r\n"
            L"   - Docker and the Docker logo are trademarks of Docker, Inc.\r\n"
            L"   - All other generic protocol and utility icons are original works:\r\n"
            L"     Copyright (c) 2026 Luke Boland, licensed under GPL-3.0-or-later.\r\n"
            L"   - All third-party product names, logos, and brands are the property of their\r\n"
            L"     respective owners and are used for identification purposes only.";
        SetDlgItemTextW(pages_[kAbout], kIdAboutLicenses, licenseText.c_str());
    }
    SetColumns(Item(kIdPlugList), {{L"Setting", 34}, {L"Value", 66}});
    ListView_SetExtendedListViewStyle(Item(kIdPlugList), LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);

    CheckDlgButton(pages_[kGeneral], kIdAutoHide, values_.autoHide ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(pages_[kGeneral], kIdStartAtLogin, values_.startAtLogin ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(pages_[kGeneral], kIdExplorerMenu, values_.explorerMenu ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(pages_[kGeneral], kIdCheckUpdates, values_.updateAtStart ? BST_CHECKED : BST_UNCHECKED);
    SetText(pages_[kGeneral], kIdLastCheck, values_.lastUpdateCheck);
    WORD radio = values_.monitor == BarMonitor::Pointer    ? kIdPointer
                 : values_.monitor == BarMonitor::Terminal ? kIdTerminal
                                                           : kIdFocused;
    CheckRadioButton(pages_[kGeneral], kIdFocused, kIdTerminal, radio);
    SetColumns(Item(kIdList), {{L"", 100}});
    SendMessageW(Item(kIdList), LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_CHECKBOXES, LVS_EX_CHECKBOXES);
    FillOrder(0);
    const int smallIconSz = MulDiv(16, static_cast<int>(dpi), 96);
    pluginImageList_ = ImageList_Create(smallIconSz, smallIconSz, ILC_COLOR32 | ILC_MASK, 20, 8);
    if (pluginImageList_) ListView_SetImageList(Item(kIdPlugins), pluginImageList_, LVSIL_SMALL);
    SetColumns(Item(kIdPlugins), {{L"Plugin", 46}, {L"Version", 18}, {L"State", 36}});
    SendMessageW(Item(kIdPlugins), LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_CHECKBOXES, LVS_EX_CHECKBOXES);
    FillPlugins(0);

    SetColumns(Item(kIdShortcuts), {{L"Action", 62}, {L"Shortcut", 38}});
    SendMessageW(Item(kIdShortcutFilter), EM_SETCUEBANNER, TRUE,
                 reinterpret_cast<LPARAM>(L"Filter shortcuts by action or key..."));
    SetWindowSubclass(Item(kIdShortcutFilter), GuardedSubclassProc<FilterProc>, 2, reinterpret_cast<DWORD_PTR>(this));
    shortcuts_ = {{kRowPanel, "Show or hide the terminal (in any program)"},
                  {kRowSettings, "Settings (in any program)"},
                  {kRowTabs, "Tabs (in any program)"}};
    for (const auto& info : ShortcutList()) shortcuts_.push_back({info.action, info.label});
    for (const auto& c : values_.pluginCommands) shortcuts_.push_back({c.action, c.label});
    shortcutFilter_.clear();
    SetWindowSubclass(Item(kIdCapture), GuardedSubclassProc<CaptureProc>, 1, reinterpret_cast<DWORD_PTR>(this));
    FillShortcuts();

    SetColumns(Item(kIdMoreList), {{L"Setting", 58}, {L"Value", 42}});
    SendMessageW(Item(kIdMoreFilter), EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search the settings..."));
    SendMessageW(Item(kIdMoreJson), EM_SETLIMITTEXT, 0, 0);  // as much as it can hold, not 30,000 characters
    FillMore();

    RebuildPluginTabs();
    ShowPage(firstPage_);

    MONITORINFO mi{sizeof(mi)};
    RECT w{};
    if (GetMonitorInfoW(monitor_, &mi) && GetWindowRect(hwnd_, &w)) {
        // The terminal panel is topmost, so the dialog has to be as well.
        SetWindowPos(hwnd_, HWND_TOPMOST, (mi.rcWork.left + mi.rcWork.right - (w.right - w.left)) / 2,
                     (mi.rcWork.top + mi.rcWork.bottom - (w.bottom - w.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void SettingsDialog::OnCommand(WORD id, WORD code) {
    switch (id) {
        case kIdTabs:
            if (code == LBN_SELCHANGE) {
                const LRESULT sel = SendDlgItemMessageW(hwnd_, kIdTabs, LB_GETCURSEL, 0, 0);
                if (sel != LB_ERR) ShowPage(static_cast<int>(sel));
            }
            break;
        case kIdShortcutFilter:
            if (code == EN_CHANGE && !filling_) {
                const int sel = SelectedShortcutIndex();
                const std::string keep = sel >= 0 ? shortcuts_[static_cast<size_t>(sel)].first : std::string();
                shortcutFilter_ = GetText(pages_[kShortcuts], kIdShortcutFilter);
                FillShortcuts(keep);
            }
            break;
        case kIdShortcutFilterClear:
            SetText(pages_[kShortcuts], kIdShortcutFilter, "");
            SetFocus(Item(kIdShortcutFilter));
            break;
        case kIdCapture:
            if (code == EN_SETFOCUS) SetCapturing(true);
            else if (code == EN_KILLFOCUS) SetCapturing(false);
            break;
        case kIdClear:
            if (const int idx = SelectedShortcutIndex(); idx >= 0) AssignShortcut(idx, KeyChord());
            break;
        case kIdDefault:
            if (const int idx = SelectedShortcutIndex(); idx >= 0)
                AssignShortcut(idx, DefaultOf(shortcuts_[static_cast<size_t>(idx)].first));
            break;
        case kIdResetAll: ResetShortcuts(); break;
        case kIdMoreFilter:
            if (code == EN_CHANGE && !filling_) {
                const MoreSetting* s = SelectedMore();
                FillMore(s ? s->key : std::string());
            }
            break;
        case kIdMoreChoice:
            if (const MoreSetting* s = SelectedMore(); s && code == CBN_SELCHANGE && !filling_) {
                const LRESULT at = SendMessageW(Item(id), CB_GETCURSEL, 0, 0);
                if (at >= 0 && static_cast<size_t>(at) < s->choices.size()) EditMore(s->choices[static_cast<size_t>(at)]);
            }
            break;
        case kIdMoreText:
        case kIdMoreJson:
            if (code == EN_CHANGE && !filling_) {
                std::string text = GetText(pages_[kMore], id);
                text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
                EditMore(text);
            }
            break;
        case kIdMoreDefault:
            if (const MoreSetting* s = SelectedMore(); s && !s->usual.isNull()) {
                MoreSetting usual = *s;
                usual.value = usual.usual;
                EditMore(MoreSettingText(usual));
                ShowMore();
            }
            break;
        case kIdUp: MoveSection(-1); break;
        case kIdDown: MoveSection(1); break;
        case kIdPluginSettings: {
            const int row = SelectedRow(kIdPlugins);
            if (row >= 0 && row < static_cast<int>(pluginRows_.size()) &&
                pluginRows_[static_cast<size_t>(row)].loaded) {
                SelectPluginTabById(pluginRows_[static_cast<size_t>(row)].id);
            }
            break;
        }
        case kIdPlugAction0:
        case kIdPlugAction1:
        case kIdPlugAction2:
        case kIdPlugAction3:
        case kIdPlugAction4:
            RunPluginAction(static_cast<int>(id - kIdPlugAction0));
            break;
        case kIdPluginFolder:
            if (values_.openPluginsFolder) values_.openPluginsFolder();
            break;
        case kIdAboutGplBtn:
            ShellExecuteW(hwnd_, L"open", L"https://www.gnu.org/licenses/gpl-3.0.html", nullptr, nullptr,
                          SW_SHOWNORMAL);
            break;
        case kIdAboutLicenseBtn:
            OpenLocalLicense();
            break;
        case kIdAboutUpdateBtn:
            if (values_.checkForUpdates) values_.checkForUpdates();
            break;
        case IDOK:
            if (!CheckMore()) break;
            values_.autoHide = IsDlgButtonChecked(pages_[kGeneral], kIdAutoHide) == BST_CHECKED;
            values_.startAtLogin = IsDlgButtonChecked(pages_[kGeneral], kIdStartAtLogin) == BST_CHECKED;
            values_.explorerMenu = IsDlgButtonChecked(pages_[kGeneral], kIdExplorerMenu) == BST_CHECKED;
            values_.updateAtStart = IsDlgButtonChecked(pages_[kGeneral], kIdCheckUpdates) == BST_CHECKED;
            values_.monitor = IsDlgButtonChecked(pages_[kGeneral], kIdPointer)    ? BarMonitor::Pointer
                              : IsDlgButtonChecked(pages_[kGeneral], kIdTerminal) ? BarMonitor::Terminal
                                                                                  : BarMonitor::Focused;
            if (!onSave_ || onSave_(hwnd_, values_)) Close();
            break;
        case IDCANCEL: Close(); break;
    }
}

HWND SettingsDialog::Item(int id) const {
    for (HWND page : pages_)
        if (HWND control = GetDlgItem(page, id)) return control;
    return nullptr;
}

bool SettingsDialog::TranslateKey(const MSG& msg) {
    if (!hwnd_ || msg.message != WM_KEYDOWN || (GetKeyState(VK_CONTROL) & 0x8000) == 0) return false;
    if (msg.hwnd != hwnd_ && !IsChild(hwnd_, msg.hwnd)) return false;
    if (GetFocus() == Item(kIdCapture)) return false;  // Ctrl+Tab may be the shortcut being set
    int step = 0;
    if (msg.wParam == VK_TAB) step = (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1;
    else if (msg.wParam == VK_NEXT) step = 1;
    else if (msg.wParam == VK_PRIOR) step = -1;
    if (step == 0) return false;
    const int count = TotalTabCount();
    if (count <= 0) return false;
    const int current = static_cast<int>(SendDlgItemMessageW(hwnd_, kIdTabs, LB_GETCURSEL, 0, 0));
    const int next = ((current < 0 ? 0 : current) + step + count) % count;
    const HWND focus = GetFocus();
    const int curChild = current >= kPageCount ? kPluginPageIndex : current;
    const int nextChild = next >= kPageCount ? kPluginPageIndex : next;
    const bool inPage = curChild >= 0 && curChild < kChildPageCount && focus && IsChild(pages_[curChild], focus);
    ShowPage(next);
    // Focus on the page that went away would be on a hidden control: to the new page's first one instead.
    if (inPage && nextChild >= 0 && nextChild < kChildPageCount)
        if (HWND first = GetNextDlgTabItem(pages_[nextChild], nullptr, FALSE)) SetFocus(first);
    return true;
}

HICON SettingsDialog::LoadIconCached(unsigned resId, bool large) {
    auto& cache = large ? iconsLarge_ : iconsSmall_;
    if (auto it = cache.find(resId); it != cache.end()) return it->second;
    const UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : 96;
    const int sz = MulDiv(large ? 24 : 16, static_cast<int>(dpi), 96);
    HICON hIcon = reinterpret_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(resId),
                                                     IMAGE_ICON, sz, sz, LR_DEFAULTCOLOR));
    if (!hIcon && resId != kIconIdTabPlugins) {
        hIcon = reinterpret_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(kIconIdTabPlugins),
                                                   IMAGE_ICON, sz, sz, LR_DEFAULTCOLOR));
    }
    cache[resId] = hIcon;
    return hIcon;
}

HICON SettingsDialog::IconForTab(int tabIndex) {
    if (tabIndex == kGeneral) return LoadIconCached(kIconIdTabGeneral, true);
    if (tabIndex == kMore) return LoadIconCached(kIconIdTabGeneral, true);
    if (tabIndex == kShortcuts) return LoadIconCached(kIconIdTabShortcuts, true);
    if (tabIndex == kPlugins) return LoadIconCached(kIconIdTabPlugins, true);
    if (tabIndex == kAbout) return LoadIconCached(kIconIdTabAbout, true);
    if (tabIndex >= kPageCount && static_cast<size_t>(tabIndex - kPageCount) < pluginTabs_.size()) {
        return LoadIconCached(PluginIconResourceId(pluginTabs_[static_cast<size_t>(tabIndex - kPageCount)].pluginId),
                              true);
    }
    return nullptr;
}

void SettingsDialog::OpenLocalLicense() {
    wchar_t exePath[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
        std::error_code ec;
        std::filesystem::path dir = std::filesystem::path(exePath).parent_path();
        for (int depth = 0; depth < 4 && !dir.empty(); ++depth) {
            const std::filesystem::path candidate = dir / L"LICENSE";
            if (std::filesystem::is_regular_file(candidate, ec)) {
                ShellExecuteW(hwnd_, L"open", candidate.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return;
            }
            dir = dir.parent_path();
        }
    }
    ShellExecuteW(hwnd_, L"open", L"https://www.gnu.org/licenses/gpl-3.0.html", nullptr, nullptr, SW_SHOWNORMAL);
}

void SettingsDialog::OnDrawTabItem(const DRAWITEMSTRUCT* dis) {
    if (!dis || !dis->hDC || dis->itemID == static_cast<UINT>(-1)) return;
    const int idx = static_cast<int>(dis->itemID);
    const bool selected = (dis->itemState & ODS_SELECTED) != 0;
    RECT rc = dis->rcItem;

    HBRUSH bg = CreateSolidBrush(selected ? GetSysColor(COLOR_HIGHLIGHT) : GetSysColor(COLOR_WINDOW));
    FillRect(dis->hDC, &rc, bg);
    DeleteObject(bg);

    // Subtle visual divider between core tabs (General/Shortcuts/Plugins/About) and loaded plugin tabs.
    if (idx == kPageCount) {
        HPEN pen = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_3DSHADOW));
        HGDIOBJ oldPen = SelectObject(dis->hDC, pen);
        MoveToEx(dis->hDC, rc.left + 4, rc.top, nullptr);
        LineTo(dis->hDC, rc.right - 4, rc.top);
        SelectObject(dis->hDC, oldPen);
        DeleteObject(pen);
    }

    const UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : 96;
    const int iconSz = MulDiv(24, static_cast<int>(dpi), 96);
    const int padLeft = MulDiv((idx >= kPageCount) ? 8 : 6, static_cast<int>(dpi), 96);
    const int gap = MulDiv(7, static_cast<int>(dpi), 96);

    if (HICON hIcon = IconForTab(idx)) {
        const int iconY = rc.top + ((rc.bottom - rc.top) - iconSz) / 2;
        DrawIconEx(dis->hDC, rc.left + padLeft, iconY, hIcon, iconSz, iconSz, 0, nullptr, DI_NORMAL);
    }

    std::wstring label;
    if (idx == kGeneral) label = L"General";
    else if (idx == kMore) label = L"More Settings";
    else if (idx == kShortcuts) label = L"Shortcuts";
    else if (idx == kPlugins) label = L"Plugins";
    else if (idx == kAbout) label = L"About";
    else if (idx >= kPageCount && static_cast<size_t>(idx - kPageCount) < pluginTabs_.size())
        label = Utf8ToWide(pluginTabs_[static_cast<size_t>(idx - kPageCount)].title);

    HFONT useFont = selected && boldFont_ ? boldFont_
                                          : reinterpret_cast<HFONT>(SendMessageW(hwnd_, WM_GETFONT, 0, 0));
    HGDIOBJ oldFont = useFont ? SelectObject(dis->hDC, useFont) : nullptr;
    SetBkMode(dis->hDC, TRANSPARENT);
    SetTextColor(dis->hDC, GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));

    RECT textRc = rc;
    textRc.left += padLeft + iconSz + gap;
    textRc.right -= 4;
    DrawTextW(dis->hDC, label.c_str(), -1, &textRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (oldFont) SelectObject(dis->hDC, oldFont);

    if (dis->itemState & ODS_FOCUS) {
        RECT focusRc = rc;
        InflateRect(&focusRc, -1, -1);
        DrawFocusRect(dis->hDC, &focusRc);
    }
}

void SettingsDialog::RebuildPluginTabs(const std::string& keepPluginId) {
    HWND tabs = GetDlgItem(hwnd_, kIdTabs);
    if (!tabs) return;
    pluginTabs_ = values_.listPluginTabs ? values_.listPluginTabs() : std::vector<DialogSettings::PluginTab>{};
    SendMessageW(tabs, WM_SETREDRAW, FALSE, 0);
    SendMessageW(tabs, LB_RESETCONTENT, 0, 0);

    const wchar_t* coreTitles[] = {L"General", L"More Settings", L"Shortcuts", L"Plugins", L"About"};
    for (int i = 0; i < kPageCount; ++i) {
        SendMessageW(tabs, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(coreTitles[i]));
    }
    int restoreIdx = currentTab_;
    for (size_t i = 0; i < pluginTabs_.size(); ++i) {
        const std::wstring wtitle = Utf8ToWide(pluginTabs_[i].title);
        const int tabIdx = kPageCount + static_cast<int>(i);
        SendMessageW(tabs, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wtitle.c_str()));
        if (!keepPluginId.empty() && pluginTabs_[i].pluginId == keepPluginId) restoreIdx = tabIdx;
    }
    SendMessageW(tabs, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tabs, nullptr, TRUE);

    if (restoreIdx < 0 || restoreIdx >= TotalTabCount()) restoreIdx = kPlugins;
    ShowPage(restoreIdx);
}

void SettingsDialog::PopulatePluginPage(size_t pluginTabIndex) {
    if (pluginTabIndex >= pluginTabs_.size()) return;
    HWND page = pages_[kPluginPageIndex];
    const auto& tab = pluginTabs_[pluginTabIndex];
    HICON hIcon = LoadIconCached(PluginIconResourceId(tab.pluginId), true);
    SendDlgItemMessageW(page, kIdPlugIcon, STM_SETICON, reinterpret_cast<WPARAM>(hIcon), 0);
    SetText(page, kIdPlugTitle, tab.title);
    SetText(page, kIdPlugSubtitle, tab.subtitle);
    SetText(page, kIdPlugDetails, tab.details);

    HWND list = GetDlgItem(page, kIdPlugList);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < tab.items.size(); ++i) {
        SetRow(list, static_cast<int>(i), {Utf8ToWide(tab.items[i].first), Utf8ToWide(tab.items[i].second)});
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);

    RECT pageRc{};
    GetClientRect(page, &pageRc);
    const UINT dpi = GetDpiForWindow(hwnd_);
    auto sc = [dpi](int px) { return MulDiv(px, static_cast<int>(dpi), 96); };
    const int pad = sc(6);
    const int btnH = sc(24);
    const int btnY = std::max(0, static_cast<int>(pageRc.bottom) - btnH - sc(8));
    int x = sc(10);

    HDC hdc = GetDC(page);
    HFONT dlgFont = reinterpret_cast<HFONT>(SendMessageW(page, WM_GETFONT, 0, 0));
    HGDIOBJ oldFont = (hdc && dlgFont) ? SelectObject(hdc, dlgFont) : nullptr;
    const size_t nActions = std::min(tab.actions.size(), static_cast<size_t>(kMaxPluginActions));
    for (int i = 0; i < kMaxPluginActions; ++i) {
        HWND btn = GetDlgItem(page, kIdPlugAction0 + i);
        if (!btn) continue;
        if (static_cast<size_t>(i) < nActions) {
            const std::wstring wlabel = Utf8ToWide(tab.actions[static_cast<size_t>(i)].second);
            SetWindowTextW(btn, wlabel.c_str());
            SIZE sz{sc(80), btnH};
            if (hdc) GetTextExtentPoint32W(hdc, wlabel.c_str(), static_cast<int>(wlabel.size()), &sz);
            const int btnW = std::clamp(static_cast<int>(sz.cx) + sc(20), sc(68), sc(180));
            MoveWindow(btn, x, btnY, btnW, btnH, TRUE);
            ShowWindow(btn, SW_SHOW);
            EnableWindow(btn, TRUE);
            x += btnW + pad;
        } else {
            ShowWindow(btn, SW_HIDE);
            EnableWindow(btn, FALSE);
        }
    }
    if (hdc) {
        if (oldFont) SelectObject(hdc, oldFont);
        ReleaseDC(page, hdc);
    }
}

void SettingsDialog::RunPluginAction(int actionSlot) {
    if (currentTab_ < kPageCount) return;
    const size_t tabIdx = static_cast<size_t>(currentTab_ - kPageCount);
    if (tabIdx >= pluginTabs_.size()) return;
    const auto& tab = pluginTabs_[tabIdx];
    if (actionSlot < 0 || static_cast<size_t>(actionSlot) >= tab.actions.size()) return;
    if (!values_.runPluginSettingsAction) return;
    const std::string pluginId = tab.pluginId;
    const std::string actionId = tab.actions[static_cast<size_t>(actionSlot)].first;
    if (values_.runPluginSettingsAction(pluginId, actionId, hwnd_)) {
        RebuildPluginTabs(pluginId);
    }
}

void SettingsDialog::SelectPluginTabById(const std::string& pluginId) {
    for (size_t i = 0; i < pluginTabs_.size(); ++i) {
        if (pluginTabs_[i].pluginId == pluginId) {
            ShowPage(kPageCount + static_cast<int>(i));
            return;
        }
    }
    if (values_.showPluginSettings) values_.showPluginSettings(pluginId, hwnd_);
}

void SettingsDialog::ShowPage(int tabIndex) {
    if (tabIndex < 0 || tabIndex >= TotalTabCount()) tabIndex = kGeneral;
    currentTab_ = tabIndex;
    SendDlgItemMessageW(hwnd_, kIdTabs, LB_SETCURSEL, static_cast<WPARAM>(tabIndex), 0);
    if (tabIndex >= kPageCount) {
        PopulatePluginPage(static_cast<size_t>(tabIndex - kPageCount));
    }
    const int visibleChild = tabIndex >= kPageCount ? kPluginPageIndex : tabIndex;
    for (int i = 0; i < kChildPageCount; ++i) ShowWindow(pages_[i], i == visibleChild ? SW_SHOW : SW_HIDE);
}

void SettingsDialog::FillOrder(int selected) {
    HWND list = Item(kIdList);
    filling_ = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < values_.order.size(); ++i) SetRow(list, static_cast<int>(i), {L""});
    LabelSections();
    SelectRow(list, selected, static_cast<int>(values_.order.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    filling_ = false;
    UpdateButtons();
}

void SettingsDialog::SyncSections() {
    if (!values_.listSections) return;
    const std::vector<std::string> active = values_.listSections();
    std::vector<std::string> merged;
    merged.reserve(active.size());
    // Preserve the user's current unsaved ordering for sections that are still active.
    for (const std::string& s : values_.order) {
        if (std::find(active.begin(), active.end(), s) != active.end()) merged.push_back(s);
    }
    for (const std::string& s : active) {
        if (std::find(merged.begin(), merged.end(), s) == merged.end()) merged.push_back(s);
    }
    if (merged != values_.order) {
        const int sel = std::max(0, SelectedRow(kIdList));
        values_.order = std::move(merged);
        FillOrder(sel);
    }
}

bool SettingsDialog::IsHidden(const std::string& section) const {
    return std::find(values_.hidden.begin(), values_.hidden.end(), section) != values_.hidden.end();
}

// Shows each section's name and whether it is checked (visible on the main tab bar).
void SettingsDialog::LabelSections() {
    HWND list = Item(kIdList);
    const bool was = std::exchange(filling_, true);
    for (size_t i = 0; i < values_.order.size(); ++i) {
        const bool hidden = IsHidden(values_.order[i]);
        const std::wstring wide = Utf8ToWide(values_.order[i]);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.pszText = const_cast<wchar_t*>(wide.c_str());
        SendMessageW(list, LVM_SETITEMW, 0, reinterpret_cast<LPARAM>(&item));
        item.stateMask = LVIS_STATEIMAGEMASK;
        item.state = INDEXTOSTATEIMAGEMASK(hidden ? 1 : 2);
        SendMessageW(list, LVM_SETITEMSTATE, i, reinterpret_cast<LPARAM>(&item));
    }
    filling_ = was;
}

void SettingsDialog::SetHidden(int row, bool hidden) {
    if (row < 0 || row >= static_cast<int>(values_.order.size())) return;
    const std::string& section = values_.order[static_cast<size_t>(row)];
    values_.hidden.erase(std::remove(values_.hidden.begin(), values_.hidden.end(), section), values_.hidden.end());
    if (hidden) values_.hidden.push_back(section);
    if (std::all_of(values_.order.begin(), values_.order.end(), [&](const std::string& s) { return IsHidden(s); })) {
        values_.hidden.pop_back();  // One has to stay.
        MessageBeep(MB_ICONWARNING);
    }
    LabelSections();
}

void SettingsDialog::SetCapturing(bool on) {
    if (on == capturing_) return;
    capturing_ = on;
    SetWindowTextW(Item(kIdCapture), on ? L"Press the keys..." : L"");
    if (onCapture_) onCapture_(on);
}

// The box that shortcuts are pressed in. Tab, Enter and Esc keep their meaning in the dialog, unless combined.
LRESULT CALLBACK SettingsDialog::CaptureProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                             DWORD_PTR self) {
    auto held = [](int vk) { return (GetKeyState(vk) & 0x8000) != 0; };
    const bool combined = held(VK_CONTROL) || held(VK_MENU) || held(VK_LWIN) || held(VK_RWIN);
    switch (msg) {
        case WM_GETDLGCODE: {
            const auto* m = reinterpret_cast<const MSG*>(lParam);
            if (m && !combined && (m->wParam == VK_TAB || m->wParam == VK_RETURN || m->wParam == VK_ESCAPE)) break;
            return DLGC_WANTALLKEYS;
        }
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (wParam == VK_CONTROL || wParam == VK_MENU || wParam == VK_SHIFT || wParam == VK_LWIN || wParam == VK_RWIN)
                return 0;
            auto* dialog = reinterpret_cast<SettingsDialog*>(self);
            dialog->pressed_ = KeyChord{};
            dialog->pressed_.vk = static_cast<unsigned>(wParam);
            if (held(VK_CONTROL)) dialog->pressed_.mods |= kModCtrl;
            if (held(VK_MENU)) dialog->pressed_.mods |= kModAlt;
            if (held(VK_SHIFT)) dialog->pressed_.mods |= kModShift;
            if (held(VK_LWIN) || held(VK_RWIN)) dialog->pressed_.mods |= kModWin;
            PostMessageW(GetParent(hwnd), kMsgPressed, 0, 0);  // It may ask something, so not from in here.
            return 0;
        }
        case WM_KEYUP:
        case WM_SYSKEYUP:
        case WM_CHAR:
        case WM_SYSCHAR:
            return 0;
        case WM_NCDESTROY:
            RemoveWindowSubclass(hwnd, GuardedSubclassProc<CaptureProc>, id);
            break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK SettingsDialog::FilterProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                            DWORD_PTR self) {
    auto* dialog = reinterpret_cast<SettingsDialog*>(self);
    switch (msg) {
        case WM_KEYDOWN:
            if (dialog && (wParam == VK_DOWN || wParam == VK_UP || wParam == VK_NEXT || wParam == VK_PRIOR)) {
                SendMessageW(dialog->Item(kIdShortcuts), msg, wParam, lParam);
                return 0;
            }
            if (dialog && wParam == VK_RETURN) {
                if (dialog->SelectedShortcutIndex() >= 0) SetFocus(dialog->Item(kIdCapture));
                return 0;
            }
            break;
        case WM_NCDESTROY:
            RemoveWindowSubclass(hwnd, GuardedSubclassProc<FilterProc>, id);
            break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

int SettingsDialog::SelectedShortcutIndex() const {
    const int row = SelectedRow(kIdShortcuts);
    if (row < 0 || static_cast<size_t>(row) >= visibleShortcuts_.size()) return -1;
    return static_cast<int>(visibleShortcuts_[static_cast<size_t>(row)]);
}

void SettingsDialog::FillShortcuts(const std::string& keepAction) {
    HWND list = Item(kIdShortcuts);
    const std::string needle = Lower(shortcutFilter_);
    visibleShortcuts_.clear();
    int selectRow = 0;
    for (size_t i = 0; i < shortcuts_.size(); ++i) {
        if (!needle.empty()) {
            const KeyChord chord = ShortcutOf(shortcuts_[i].first);
            std::string chordStr = chord.valid() ? KeyChordToString(chord) : "None";
            if (chord.valid() && shortcuts_[i].first == kRowTabs) chordStr += " to F12";
            if (Lower(shortcuts_[i].second).find(needle) == std::string::npos &&
                Lower(shortcuts_[i].first).find(needle) == std::string::npos &&
                Lower(chordStr).find(needle) == std::string::npos) {
                continue;
            }
        }
        if (!keepAction.empty() && shortcuts_[i].first == keepAction) {
            selectRow = static_cast<int>(visibleShortcuts_.size());
        }
        visibleShortcuts_.push_back(i);
    }

    filling_ = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t row = 0; row < visibleShortcuts_.size(); ++row)
        SetRow(list, static_cast<int>(row), {Utf8ToWide(shortcuts_[visibleShortcuts_[row]].second), L""});
    LabelShortcuts();
    if (!visibleShortcuts_.empty()) SelectRow(list, selectRow, static_cast<int>(visibleShortcuts_.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    filling_ = false;
    UpdateButtons();
}

void SettingsDialog::LabelShortcuts() {
    HWND list = Item(kIdShortcuts);
    for (size_t row = 0; row < visibleShortcuts_.size(); ++row) {
        const size_t i = visibleShortcuts_[row];
        const KeyChord chord = ShortcutOf(shortcuts_[i].first);
        std::string text = chord.valid() ? KeyChordToString(chord) : "None";
        if (chord.valid() && shortcuts_[i].first == kRowTabs) text += " to F12";
        const std::wstring wide = Utf8ToWide(text);
        LVITEMW item{};
        item.iSubItem = 1;
        item.pszText = const_cast<wchar_t*>(wide.c_str());
        SendMessageW(list, LVM_SETITEMTEXTW, row, reinterpret_cast<LPARAM>(&item));
    }
}

KeyChord SettingsDialog::ShortcutOf(const std::string& action) const {
    if (action == kRowPanel) return values_.globalHotkey;
    if (action == kRowSettings) return values_.settingsHotkey;
    if (action == kRowTabs) return values_.tabKeys ? KeyChord{values_.tabMods, VK_F1} : KeyChord();
    auto it = values_.keybindings.find(action);
    return it == values_.keybindings.end() ? KeyChord() : it->second;
}

KeyChord SettingsDialog::DefaultOf(const std::string& action) const {
    const DialogSettings unset;
    const Settings defaults;
    KeyChord chord;
    if (action == kRowPanel) ParseKeyChord("ctrl+alt+`", chord);
    else if (action == kRowSettings) ParseKeyChord("ctrl+alt+space", chord);
    else if (action == kRowTabs) chord = KeyChord{defaults.tabSwitchMods, VK_F1};
    for (const auto& info : ShortcutList())
        if (action == info.action) ParseKeyChord(info.chord, chord);
    for (const auto& c : values_.pluginCommands)
        if (action == c.action) chord = c.usual;
    return chord;
}

void SettingsDialog::PutShortcut(const std::string& action, const KeyChord& chord) {
    if (action == kRowPanel) values_.globalHotkey = chord;
    else if (action == kRowSettings) values_.settingsHotkey = chord;
    else if (action == kRowTabs) {
        values_.tabKeys = chord.valid();
        if (chord.valid()) values_.tabMods = chord.mods;
    } else if (chord.valid()) values_.keybindings[action] = chord;
    else values_.keybindings.erase(action);
}

// Gives a row a shortcut, or none, taking it from any other row that has it if the user agrees.
void SettingsDialog::AssignShortcut(int row, KeyChord chord) {
    if (row < 0 || row >= static_cast<int>(shortcuts_.size())) return;
    const std::string action = shortcuts_[static_cast<size_t>(row)].first;
    const bool tabs = action == kRowTabs;
    if (chord.valid()) {
        std::string error;
        if (tabs && !IsTabKey(chord)) error = "Press one of F1 to F12 together with the keys to hold, such as Ctrl+Alt+F1.";
        if (tabs) chord.vk = VK_F1;
        if (error.empty()) error = ValidateShortcut(chord, action == kRowPanel || action == kRowSettings);
        if (!error.empty()) {
            ErrorBox(hwnd_, Utf8ToWide(error), HelpAt{"Keyboard shortcuts"});
            return;
        }
        std::string users;
        std::vector<std::string> others;
        for (const auto& [other, label] : shortcuts_) {
            const KeyChord theirs = ShortcutOf(other);
            if (other == action || !theirs.valid()) continue;
            const bool clash = tabs                ? theirs.mods == chord.mods && IsTabKey(theirs)
                               : other == kRowTabs ? theirs.mods == chord.mods && IsTabKey(chord)
                                                   : theirs == chord;
            if (!clash) continue;
            others.push_back(other);
            users += "\n    " + label;
        }
        if (!others.empty()) {
            const std::string question = KeyChordToString(chord) + (tabs ? " to F12" : "") + " is already used for:\n" +
                                         users + "\n\nUse it for this instead?";
            if (MessageBoxW(hwnd_, Utf8ToWide(question).c_str(), L"Termi-nous", MB_ICONQUESTION | MB_YESNO) != IDYES) return;
            for (const auto& other : others) PutShortcut(other, KeyChord());
        }
    }
    PutShortcut(action, chord);
    if (capturing_) SetWindowTextW(Item(kIdCapture), chord.valid() ? Utf8ToWide(KeyChordToString(chord)).c_str() : L"");
    LabelShortcuts();
    LabelSections();
    UpdateButtons();
}

void SettingsDialog::ResetShortcuts() {
    if (MessageBoxW(hwnd_, L"Reset all shortcuts to their defaults?", L"Termi-nous", MB_ICONQUESTION | MB_YESNO) != IDYES)
        return;
    for (const auto& row : shortcuts_) PutShortcut(row.first, DefaultOf(row.first));
    LabelShortcuts();
    LabelSections();
}

void SettingsDialog::MoveSection(int delta) {
    int from = SelectedRow(kIdList);
    int to = from + delta;
    if (from < 0 || to < 0 || to >= static_cast<int>(values_.order.size())) return;
    std::swap(values_.order[static_cast<size_t>(from)], values_.order[static_cast<size_t>(to)]);
    FillOrder(to);
}

int SettingsDialog::SelectedRow(int listId) const {
    return static_cast<int>(SendMessageW(Item(listId), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
}

MoreSetting* SettingsDialog::SelectedMore() {
    const int row = SelectedRow(kIdMoreList);
    return row >= 0 && static_cast<size_t>(row) < visibleMore_.size() ? &values_.more[visibleMore_[static_cast<size_t>(row)]] : nullptr;
}

std::string SettingsDialog::MoreText(const MoreSetting& setting) const {
    const auto edited = moreEdited_.find(setting.key);
    return edited == moreEdited_.end() ? MoreSettingText(setting) : edited->second;
}

void SettingsDialog::FillMore(const std::string& keepKey) {
    HWND list = Item(kIdMoreList);
    const std::string needle = Lower(GetText(pages_[kMore], kIdMoreFilter));
    const bool was = std::exchange(filling_, true);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    visibleMore_.clear();
    int selected = 0;
    for (size_t i = 0; i < values_.more.size(); ++i) {
        const MoreSetting& s = values_.more[i];
        if (Lower(s.label + "\n" + s.key + "\n" + s.help).find(needle) == std::string::npos) continue;
        const int row = static_cast<int>(visibleMore_.size());
        if (s.key == keepKey) selected = row;
        SetRow(list, row, {Utf8ToWide(s.label), Utf8ToWide(MoreSettingSummary(s, MoreText(s)))});
        visibleMore_.push_back(i);
    }
    SelectRow(list, selected, static_cast<int>(visibleMore_.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    filling_ = was;
    ShowMore();
}

void SettingsDialog::ShowMore() {
    const bool was = std::exchange(filling_, true);
    const HWND page = pages_[kMore];
    const MoreSetting* s = SelectedMore();
    const int box = !s ? 0 : s->isJson() ? kIdMoreJson : s->choices.empty() ? kIdMoreText : kIdMoreChoice;
    for (const int id : {kIdMoreChoice, kIdMoreText, kIdMoreJson}) ShowWindow(GetDlgItem(page, id), id == box ? SW_SHOW : SW_HIDE);
    SetText(page, kIdMoreAbout, s ? s->help + (s->help.empty() ? "" : "\n") + "In settings.json: " + s->key : "Nothing matches the search.");
    if (box == kIdMoreChoice) {
        const HWND combo = GetDlgItem(page, box);
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        const std::string now = MoreText(*s);
        for (size_t i = 0; i < s->choices.size(); ++i) {
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(s->choices[i]).c_str()));
            if (s->choices[i] == now) SendMessageW(combo, CB_SETCURSEL, i, 0);
        }
    } else if (s) {
        // An edit box breaks lines only at a carriage return and a line feed.
        std::string text;
        for (const char c : MoreText(*s)) text += c == '\n' ? "\r\n" : std::string(1, c);
        SetText(page, box, text);
    }
    const HWND button = GetDlgItem(page, kIdMoreDefault);
    const bool usual = s && !s->usual.isNull();
    if (!usual && GetFocus() == button) SetFocus(Item(kIdMoreList));
    EnableWindow(button, usual);
    filling_ = was;
}

// Keeps what the box holds until Save, and shows it in the list.
void SettingsDialog::EditMore(const std::string& text) {
    const MoreSetting* s = SelectedMore();
    if (!s) return;
    if (text == MoreSettingText(*s)) moreEdited_.erase(s->key);
    else moreEdited_[s->key] = text;
    std::wstring shown = Utf8ToWide(MoreSettingSummary(*s, text));
    LVITEMW item{};
    item.iSubItem = 1;
    item.pszText = shown.data();
    SendMessageW(Item(kIdMoreList), LVM_SETITEMTEXTW, static_cast<WPARAM>(SelectedRow(kIdMoreList)), reinterpret_cast<LPARAM>(&item));
}

// Reads what was changed into values_, or shows the first that can't be used.
bool SettingsDialog::CheckMore() {
    values_.moreChanged.clear();
    for (const MoreSetting& s : values_.more) {
        const auto edited = moreEdited_.find(s.key);
        if (edited == moreEdited_.end()) continue;
        Json value;
        std::string error;
        if (ParseMoreSetting(s, edited->second, value, error)) {
            values_.moreChanged.push_back({s.key, std::move(value)});
            continue;
        }
        ShowPage(kMore);
        SetText(pages_[kMore], kIdMoreFilter, "");
        FillMore(s.key);
        SetFocus(Item(s.isJson() ? kIdMoreJson : kIdMoreText));
        ErrorBox(hwnd_, Utf8ToWide(s.label + ": " + error), kHelpSettingsFile);
        return false;
    }
    return true;
}

void SettingsDialog::FillPlugins(int selected) {
    HWND list = Item(kIdPlugins);
    pluginRows_ = values_.listPlugins ? values_.listPlugins() : std::vector<DialogSettings::PluginRow>{};
    filling_ = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    if (pluginImageList_) ImageList_RemoveAll(pluginImageList_);
    for (size_t i = 0; i < pluginRows_.size(); ++i) {
        const auto& p = pluginRows_[i];
        const std::wstring state = p.loaded ? L"Loaded" : p.problem.empty() ? L"Not loaded" : L"Couldn't load";
        SetRow(list, static_cast<int>(i), {Utf8ToWide(p.name), Utf8ToWide(p.version), state});
        if (pluginImageList_) {
            HICON hIcon = LoadIconCached(PluginIconResourceId(p.id), false);
            if (hIcon) {
                const int imgIdx = ImageList_AddIcon(pluginImageList_, hIcon);
                if (imgIdx >= 0) {
                    LVITEMW imgItem{};
                    imgItem.mask = LVIF_IMAGE;
                    imgItem.iItem = static_cast<int>(i);
                    imgItem.iImage = imgIdx;
                    SendMessageW(list, LVM_SETITEMW, 0, reinterpret_cast<LPARAM>(&imgItem));
                }
            }
        }
        LVITEMW item{};
        item.stateMask = LVIS_STATEIMAGEMASK;
        item.state = INDEXTOSTATEIMAGEMASK(p.loaded ? 2 : 1);
        SendMessageW(list, LVM_SETITEMSTATE, i, reinterpret_cast<LPARAM>(&item));
    }
    SelectRow(list, selected, static_cast<int>(pluginRows_.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    filling_ = false;
    UpdateButtons();
}

void SettingsDialog::TogglePlugin(int row, bool load) {
    if (row < 0 || row >= static_cast<int>(pluginRows_.size()) || !values_.setPluginLoaded) return;
    std::string error;
    const auto p = pluginRows_[static_cast<size_t>(row)];  // a copy: unloading may ask, and the rows be read again meanwhile
    if (!values_.setPluginLoaded(p.id, load, error) && !error.empty() && error != "Kept loaded.") {
        const std::wstring message = Utf8ToWide((load ? "Couldn't load " : "Couldn't unload ") + p.name + ". " + error);
        ErrorBox(hwnd_, message, HelpAt{"Plugins"});
    }
    FillPlugins(row);  // shows how it really is now
    SyncSections();
    RebuildPluginTabs();
}

void SettingsDialog::UpdateButtons() {
    const int section = SelectedRow(kIdList);
    // A disabled button must not keep the keyboard focus.
    auto enable = [&](int id, int fallback, bool on) {
        HWND button = Item(id);
        if (!on && GetFocus() == button) SetFocus(Item(fallback));
        EnableWindow(button, on);
    };
    enable(kIdUp, kIdList, section > 0);
    enable(kIdDown, kIdList, section >= 0 && section + 1 < static_cast<int>(values_.order.size()));
    // The plugin chosen: what it is, and whether it has settings to open.
    const int pluginRow = SelectedRow(kIdPlugins);
    const DialogSettings::PluginRow* plugin =
        pluginRow >= 0 && pluginRow < static_cast<int>(pluginRows_.size()) ? &pluginRows_[static_cast<size_t>(pluginRow)] : nullptr;
    enable(kIdPluginSettings, kIdPlugins, plugin && plugin->loaded && plugin->hasSettings);
    std::string about;
    if (plugin) about = plugin->description + (plugin->problem.empty() ? "" : "\n\n" + plugin->problem);
    else if (pluginRows_.empty()) about = "No plugins were found. They go in the \"plugins\" folder next to Termi-nous.exe.";
    SetText(pages_[kPlugins], kIdPluginAbout, about);
    const bool shortcut = SelectedShortcutIndex() >= 0;
    enable(kIdClear, kIdShortcuts, shortcut);
    enable(kIdDefault, kIdShortcuts, shortcut);
    enable(kIdShortcutFilterClear, kIdShortcutFilter, !shortcutFilter_.empty());
}

}  // namespace tn
