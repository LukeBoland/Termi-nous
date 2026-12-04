// The Password Managers plugin: type a password or user name from Windows Credential Manager, 1Password or Bitwarden
// into the session in use, such as at a login or sudo prompt. Choosing an entry is the approval for that one use.
// Nothing it gets is kept, logged, put on the clipboard or shown: it is typed into the session and wiped.
#include <atomic>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "DialogKit.h"
#include "Utf.h"
#include "VaultParse.h"

#include <commctrl.h>
#include <wincred.h>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "advapi32.lib")

namespace {

using namespace tn;
using namespace tn::vault;

enum : WORD { kIdQuery = 100, kIdList, kIdStatus, kIdEnter, kIdUser, kIdUnlock, kIdPassword };
enum : WPARAM { kListed = 1, kFetched, kUnlocked };
constexpr UINT_PTR kTimerFilter = 1;

std::wstring g_op, g_bw;               // the tools, where they are installed
std::string g_bwSession;               // Bitwarden's session key once unlocked, in memory only
bool g_bwLocked = false;
std::vector<Entry> g_entries, g_shown;
std::vector<std::string> g_problems;   // from the last listing

HWND g_window = nullptr;
plugin::Mailbox g_mailbox;
std::thread g_worker;
std::atomic<bool> g_busy{false};
HANDLE g_job = nullptr;

// What the worker hands back.
std::vector<Entry> g_listed;
std::vector<std::string> g_listProblems;
bool g_listBwLocked = false;
std::string g_secret, g_secretProblem;  // wiped as soon as it has been typed
bool g_secretEnter = false;
std::string g_unlockKey, g_unlockProblem;

std::wstring Expand(const wchar_t* s) {
    wchar_t buf[32768];
    const DWORD n = ExpandEnvironmentStringsW(s, buf, 32768);
    return n > 0 && n <= 32768 ? std::wstring(buf) : std::wstring();
}

std::wstring FindTool(const wchar_t* name, std::initializer_list<const wchar_t*> usual) {
    wchar_t found[MAX_PATH];
    if (SearchPathW(nullptr, name, L".exe", MAX_PATH, found, nullptr)) return found;
    for (const wchar_t* u : usual) {
        const std::wstring p = Expand(u);
        const DWORD a = GetFileAttributesW(p.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) return p;
    }
    return {};
}

void FindTools() {
    g_op = FindTool(L"op", {L"%LOCALAPPDATA%\\Microsoft\\WinGet\\Links\\op.exe", L"%ProgramFiles%\\1Password CLI\\op.exe"});
    g_bw = FindTool(L"bw", {L"%APPDATA%\\npm\\bw.cmd", L"%LOCALAPPDATA%\\Microsoft\\WinGet\\Links\\bw.exe"});
}

// Runs a tool without a window, with extra environment variables (how secrets are passed: never on a command line,
// which other programs can read), and collects what it prints.
bool RunTool(const std::wstring& tool, const std::wstring& args, const std::vector<std::pair<std::wstring, std::string>>& env,
             std::string& output, unsigned long timeoutMs = 60000) {
    std::wstring block;
    if (wchar_t* current = GetEnvironmentStringsW()) {
        for (const wchar_t* p = current; *p; p += wcslen(p) + 1) {
            bool replaced = false;
            for (const auto& [name, value] : env)
                if (_wcsnicmp(p, (name + L"=").c_str(), name.size() + 1) == 0) replaced = true;
            if (!replaced) block.append(p).push_back(L'\0');
        }
        FreeEnvironmentStringsW(current);
    }
    for (const auto& [name, value] : env) block.append(name + L"=" + Utf8ToWide(value)).push_back(L'\0');
    block.push_back(L'\0');

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) return false;
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = writeEnd;
    si.hStdError = nul;
    PROCESS_INFORMATION pi{};
    // A .cmd, as npm installs bw, runs through cmd.
    const bool script = tool.size() > 4 && _wcsicmp(tool.c_str() + tool.size() - 4, L".cmd") == 0;
    std::wstring cmd = script ? L"cmd.exe /d /s /c \"\"" + tool + L"\" " + args + L"\"" : L"\"" + tool + L"\" " + args;
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, block.data(),
                                   nullptr, &si, &pi);
    SecureZeroMemory(block.data(), block.size() * sizeof(wchar_t));
    CloseHandle(writeEnd);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(readEnd);
        return false;
    }
    if (g_job) AssignProcessToJobObject(g_job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    std::thread reader([&] {
        char buf[4096];
        DWORD got = 0;
        while (ReadFile(readEnd, buf, sizeof(buf), &got, nullptr) && got > 0) output.append(buf, got);
        SecureZeroMemory(buf, sizeof(buf));
    });
    const bool finished = WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_OBJECT_0;
    if (!finished) TerminateProcess(pi.hProcess, 1);
    reader.join();
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(readEnd);
    CloseHandle(pi.hProcess);
    return finished && code == 0;
}

std::vector<std::pair<std::wstring, std::string>> BitwardenEnv() {
    if (g_bwSession.empty()) return {};
    return {{L"BW_SESSION", g_bwSession}};
}

// Windows Credential Manager's generic credentials: names and user names only.
std::vector<Entry> CredentialEntries() {
    std::vector<Entry> out;
    DWORD count = 0;
    PCREDENTIALW* creds = nullptr;
    if (!CredEnumerateW(nullptr, 0, &count, &creds)) return out;
    for (DWORD i = 0; i < count; ++i) {
        const CREDENTIALW* c = creds[i];
        if (c->CredentialBlob && c->CredentialBlobSize) SecureZeroMemory(c->CredentialBlob, c->CredentialBlobSize);
        if (c->Type != CRED_TYPE_GENERIC || !c->TargetName || !c->CredentialBlobSize) continue;
        std::string target = WideToUtf8(c->TargetName);
        const std::string legacy = "LegacyGeneric:target=";
        const std::string title = target.rfind(legacy, 0) == 0 ? target.substr(legacy.size()) : target;
        out.push_back({"credman", target, title, c->UserName ? WideToUtf8(c->UserName) : ""});
    }
    CredFree(creds);
    return out;
}

bool CredentialSecret(const std::string& target, std::string& secret) {
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(Utf8ToWide(target).c_str(), CRED_TYPE_GENERIC, 0, &cred)) return false;
    const BYTE* blob = cred->CredentialBlob;
    const DWORD size = cred->CredentialBlobSize;
    // Usually UTF-16, as Windows itself stores them; otherwise taken as UTF-8.
    bool utf16 = size % 2 == 0 && size >= 2;
    for (DWORD i = 1; utf16 && i < size; i += 2)
        if (blob[i] != 0 && blob[i - 1] == 0) utf16 = false;
    if (utf16) {
        std::wstring wide(reinterpret_cast<const wchar_t*>(blob), size / 2);
        secret = WideToUtf8(wide);
        SecureZeroMemory(wide.data(), wide.size() * sizeof(wchar_t));
    } else {
        secret.assign(reinterpret_cast<const char*>(blob), size);
    }
    SecureZeroMemory(cred->CredentialBlob, size);
    CredFree(cred);
    return true;
}

std::wstring SourceName(const std::string& source) {
    if (source == "1password") return L"1Password";
    if (source == "bitwarden") return L"Bitwarden";
    return L"Windows";
}

HWND Item(int id) { return GetDlgItem(g_window, id); }

void SetStatus(const std::wstring& text) {
    if (g_window) SetDlgItemTextW(g_window, kIdStatus, text.c_str());
}

int Selected() {
    const int row = static_cast<int>(SendMessageW(Item(kIdList), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    return row >= 0 && row < static_cast<int>(g_shown.size()) ? row : -1;
}

void UpdateButtons() {
    if (!g_window) return;
    const bool any = Selected() >= 0 && !g_busy;
    for (int id : {static_cast<int>(IDOK), static_cast<int>(kIdEnter), static_cast<int>(kIdUser)}) EnableWindow(Item(id), any);
    ShowWindow(Item(kIdUnlock), g_bwLocked && !g_bw.empty() ? SW_SHOW : SW_HIDE);
    EnableWindow(Item(kIdUnlock), !g_busy);
}

void Fill() {
    if (!g_window) return;
    g_shown = FilterEntries(g_entries, GetText(g_window, kIdQuery));
    HWND list = Item(kIdList);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < g_shown.size(); ++i)
        SetRow(list, static_cast<int>(i), {Utf8ToWide(g_shown[i].title), Utf8ToWide(g_shown[i].user), SourceName(g_shown[i].source)});
    SelectRow(list, 0, static_cast<int>(g_shown.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    if (!g_busy) {
        std::wstring status = g_entries.empty() ? L"Nothing found." : std::to_wstring(g_shown.size()) + L" of " +
                                                                          std::to_wstring(g_entries.size()) + L" entries.";
        if (g_bwLocked) status += L" Bitwarden is locked.";
        for (const std::string& p : g_problems) status += L" " + Utf8ToWide(p);
        SetStatus(status);
    }
    UpdateButtons();
}

// Starts a job on the worker thread, unless one is running.
template <typename Job>
bool StartJob(const std::wstring& doing, Job job) {
    if (g_busy) return false;
    if (g_worker.joinable()) g_worker.join();
    g_busy = true;
    g_job = plugin::MakeKillJob();
    SetStatus(doing);
    UpdateButtons();
    g_worker = std::thread(std::move(job));
    return true;
}

void JobDone() {
    if (g_worker.joinable()) g_worker.join();
    if (g_job) CloseHandle(g_job);
    g_job = nullptr;
    g_busy = false;
}

void List() {
    // Credential Manager answers at once; the tools can take a moment, or ask for a fingerprint.
    std::vector<Entry> local = CredentialEntries();
    StartJob(L"Looking in your password managers...", [local, op = g_op, bw = g_bw, env = BitwardenEnv()] {
        std::vector<Entry> all = local;
        std::vector<std::string> problems;
        bool bwLocked = false;
        if (!op.empty()) {
            std::string out;
            if (RunTool(op, L"item list --categories Login --format json", {}, out)) {
                for (Entry& e : ParseOnePasswordList(out)) all.push_back(e);
            } else {
                problems.push_back("1Password didn't answer; is it unlocked, with the app's CLI integration on?");
            }
            Wipe(out);
        }
        if (!bw.empty()) {
            std::string status;
            RunTool(bw, L"status", env, status);
            if (BitwardenStatus(status) == "unlocked") {
                std::string out;
                if (RunTool(bw, L"list items", env, out)) {
                    for (Entry& e : ParseBitwardenList(out)) all.push_back(e);
                } else {
                    problems.push_back("Bitwarden didn't answer.");
                }
                Wipe(out);  // it lists the passwords too
            } else if (BitwardenStatus(status) == "unauthenticated") {
                problems.push_back("Bitwarden isn't logged in: run bw login once.");
            } else {
                bwLocked = true;
            }
        }
        g_listed = std::move(all);
        g_listProblems = std::move(problems);
        g_listBwLocked = bwLocked;
        g_mailbox.Post(kListed);
    });
}

void Listed() {
    JobDone();
    g_entries = std::move(g_listed);
    g_problems = std::move(g_listProblems);
    g_bwLocked = g_listBwLocked;
    Fill();
}

// Gets the password (or user name) of the entry chosen, then types it.
void Use(int how) {
    const int row = Selected();
    if (row < 0) return;
    const Entry e = g_shown[static_cast<size_t>(row)];
    const bool user = how == kIdUser;
    if (user) {
        // Not a secret, but typed the same way: as keystrokes, into this session alone.
        char why[256] = {};
        if (!plugin::Host()->TypeSecretIntoActiveSession(plugin::Host()->host, e.user.c_str(), 0, why, sizeof(why)))
            SetStatus(Utf8ToWide(why));
        else if (g_window) PostMessageW(g_window, WM_CLOSE, 0, 0);
        return;
    }
    g_secretEnter = how == kIdEnter;
    if (e.source == "credman") {
        std::string secret;
        if (!CredentialSecret(e.id, secret)) {
            SetStatus(L"Windows couldn't read that credential.");
            return;
        }
        g_secret = std::move(secret);
        g_secretProblem.clear();
        g_mailbox.Post(kFetched);
        return;
    }
    StartJob(L"Getting it from " + SourceName(e.source) + L"...", [e, op = g_op, bw = g_bw, env = BitwardenEnv()] {
        std::string secret;
        bool ok = false;
        if (e.source == "1password") ok = RunTool(op, L"item get " + Utf8ToWide(e.id) + L" --fields label=password --reveal", {}, secret);
        else if (e.source == "bitwarden") ok = RunTool(bw, L"get password " + Utf8ToWide(e.id), env, secret);
        TrimLineEnd(secret);
        if (!ok || secret.empty()) {
            Wipe(secret);
            g_secretProblem = "It couldn't be got from " + WideToUtf8(SourceName(e.source)) + ".";
        } else {
            g_secret = std::move(secret);
            g_secretProblem.clear();
        }
        g_mailbox.Post(kFetched);
    });
}

void Fetched() {
    if (g_busy) JobDone();
    if (!g_secretProblem.empty()) {
        SetStatus(Utf8ToWide(g_secretProblem));
        UpdateButtons();
        return;
    }
    char why[256] = {};
    const bool typed = plugin::Host()->TypeSecretIntoActiveSession(plugin::Host()->host, g_secret.c_str(), g_secretEnter ? 1 : 0,
                                                                    why, sizeof(why)) != 0;
    Wipe(g_secret);
    if (!typed) {
        SetStatus(Utf8ToWide(why));
        UpdateButtons();
        return;
    }
    if (g_window) PostMessageW(g_window, WM_CLOSE, 0, 0);
}

// Asks for Bitwarden's master password, in a box that shows only dots. False if cancelled.
bool AskMasterPassword(std::string& password) {
    struct Box {
        std::string value;
        static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            if (msg == WM_INITDIALOG) {
                SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
                CenterOnOwner(hwnd);
                SetFocus(GetDlgItem(hwnd, kIdPassword));
                return FALSE;
            }
            auto* self = reinterpret_cast<Box*>(GetWindowLongPtrW(hwnd, DWLP_USER));
            if (!self || msg != WM_COMMAND) return FALSE;
            if (LOWORD(wParam) == IDOK) {
                self->value = GetText(hwnd, kIdPassword);
                SetDlgItemTextW(hwnd, kIdPassword, L"");
                EndDialog(hwnd, IDOK);
                return TRUE;
            }
            if (LOWORD(wParam) == IDCANCEL) {
                SetDlgItemTextW(hwnd, kIdPassword, L"");
                EndDialog(hwnd, IDCANCEL);
                return TRUE;
            }
            return FALSE;
        }
    } box;
    TemplateBuilder t(L"Unlock Bitwarden", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 232, 66);
    t.Add(kStatic, L"Bitwarden's &master password:", kNoId, SS_LEFT, 10, 8, 212, 9);
    t.Add(kEditBox, L"", kIdPassword, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 10, 22, 212, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"Unlock", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 44, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 44, 54, 15);
    if (DialogBoxIndirectParamW(plugin::Module(), t.get(), g_window, Box::Proc, reinterpret_cast<LPARAM>(&box)) != IDOK) {
        Wipe(box.value);
        return false;
    }
    password = std::move(box.value);
    return !password.empty();
}

void Unlock() {
    std::string password;
    if (!AskMasterPassword(password)) return;
    // The password goes to bw in its environment, for --passwordenv, and is wiped here once it has been passed on.
    std::vector<std::pair<std::wstring, std::string>> env = {{L"TN_BW_PASSWORD", password}};
    Wipe(password);
    StartJob(L"Unlocking Bitwarden...", [bw = g_bw, env]() mutable {
        std::string key;
        const bool ok = RunTool(bw, L"unlock --raw --passwordenv TN_BW_PASSWORD", env, key);
        Wipe(env[0].second);
        TrimLineEnd(key);
        if (ok && !key.empty()) {
            g_unlockKey = std::move(key);
            g_unlockProblem.clear();
        } else {
            Wipe(key);
            g_unlockProblem = "Bitwarden didn't unlock. Is the master password right?";
        }
        g_mailbox.Post(kUnlocked);
    });
    Wipe(env[0].second);
}

void Unlocked() {
    JobDone();
    if (!g_unlockProblem.empty()) {
        SetStatus(Utf8ToWide(g_unlockProblem));
        UpdateButtons();
        return;
    }
    Wipe(g_bwSession);
    g_bwSession = std::move(g_unlockKey);
    g_bwLocked = false;
    List();
}

void CloseWindow() {
    if (!g_window) return;
    if (plugin::Host()) plugin::Host()->RemoveDialog(plugin::Host()->host, g_window);
    DestroyWindow(g_window);
    g_window = nullptr;
    g_shown.clear();
}

LRESULT CALLBACK QueryProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (msg == WM_KEYDOWN && (wParam == VK_DOWN || wParam == VK_UP || wParam == VK_NEXT || wParam == VK_PRIOR)) {
        SendMessageW(Item(kIdList), msg, wParam, lParam);
        return 0;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_INITDIALOG: return TRUE;
        case WM_TIMER:
            if (wParam == kTimerFilter) {
                KillTimer(hwnd, kTimerFilter);
                Fill();
            }
            return TRUE;
        case WM_NOTIFY: {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom != kIdList) return FALSE;
            if (n->code == LVN_ITEMCHANGED) UpdateButtons();
            else if (n->code == NM_DBLCLK) Use(IDOK);
            return TRUE;
        }
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case kIdQuery:
                    if (HIWORD(wParam) == EN_CHANGE) SetTimer(hwnd, kTimerFilter, 80, nullptr);
                    return TRUE;
                case IDOK:
                case kIdEnter:
                case kIdUser: Use(LOWORD(wParam)); return TRUE;
                case kIdUnlock: Unlock(); return TRUE;
                case IDCANCEL: CloseWindow(); return TRUE;
            }
            return FALSE;
        case WM_CLOSE: CloseWindow(); return TRUE;
    }
    return FALSE;
}

void Show() {
    if (g_window) {
        SetForegroundWindow(g_window);
        SetFocus(Item(kIdQuery));
        return;
    }
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    TemplateBuilder t(L"Type a Password", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 320, 214);
    t.Add(kStatic, L"&Find:", kNoId, SS_LEFT, 8, 8, 24, 9);
    t.Add(kEditBox, L"", kIdQuery, WS_TABSTOP | ES_AUTOHSCROLL, 34, 6, 278, 13, WS_EX_CLIENTEDGE);
    t.Add(WC_LISTVIEWW, L"", kIdList,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 24, 304, 130);
    t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_NOPREFIX, 8, 158, 226, 18);
    t.Add(kButton, L"&Unlock Bitwarden...", kIdUnlock, WS_TABSTOP | BS_PUSHBUTTON, 238, 157, 74, 14);
    t.Add(kButton, L"Type &password", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 8, 192, 62, 15);
    t.Add(kButton, L"Password and &Enter", kIdEnter, WS_TABSTOP | BS_PUSHBUTTON, 74, 192, 78, 15);
    t.Add(kButton, L"Type user &name", kIdUser, WS_TABSTOP | BS_PUSHBUTTON, 156, 192, 64, 15);
    t.Add(kButton, L"Close", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 258, 192, 54, 15);
    t.Add(kStatic, L"Typed into the session in use, and nowhere else.", kNoId, SS_LEFT, 8, 178, 304, 9);
    g_window = CreateDialogIndirectParamW(plugin::Module(), t.get(), plugin::MainWindow(), DialogProc, 0);
    if (!g_window) return;
    plugin::Host()->AddDialog(plugin::Host()->host, g_window);
    SetWindowSubclass(Item(kIdQuery), QueryProc, 1, 0);
    SetColumns(Item(kIdList), {{L"Name", 50}, {L"User", 32}, {L"From", 18}});
    SendMessageW(Item(kIdList), LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
    MONITORINFO mi{sizeof(mi)};
    RECT r{};
    GetWindowRect(g_window, &r);
    if (GetMonitorInfoW(plugin::ActiveMonitor(), &mi)) {
        const RECT& w = mi.rcWork;
        SetWindowPos(g_window, HWND_TOP, w.left + (w.right - w.left - (r.right - r.left)) / 2,
                     w.top + (w.bottom - w.top - (r.bottom - r.top)) / 3, 0, 0, SWP_NOSIZE);
    }
    ShowWindow(g_window, SW_SHOW);
    SetForegroundWindow(g_window);
    SetFocus(Item(kIdQuery));
    FindTools();
    List();
}

int Load(const TnHostApi* host, char* error, size_t errorSize) {
    plugin::Host() = host;
    if (!g_mailbox.Open(L"TermiNousVaultPlugin", [](WPARAM what, LPARAM) {
            if (what == kListed) Listed();
            else if (what == kFetched) Fetched();
            else if (what == kUnlocked) Unlocked();
        })) {
        plugin::CopyOut("Its window couldn't be made.", error, errorSize);
        plugin::Host() = nullptr;
        return 0;
    }
    FindTools();
    return 1;
}

void Unload() {
    CloseWindow();
    if (g_job) CloseHandle(g_job);  // ends a tool that is still running
    g_job = nullptr;
    if (g_worker.joinable()) g_worker.join();
    g_busy = false;
    g_mailbox.Close();
    Wipe(g_secret);
    Wipe(g_bwSession);
    Wipe(g_unlockKey);
    g_entries.clear();
    plugin::Host() = nullptr;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand type{"type", "Type a Password from a Password Manager...", "ctrl+shift+u"};
    add(context, &type);
    const TnCommand lock{"lock", "Lock Bitwarden Again", nullptr};
    add(context, &lock);
}

void RunCommand(const char* id) {
    const std::string command = id;
    if (command == "type") {
        Show();
    } else if (command == "lock") {
        Wipe(g_bwSession);
        plugin::Banner("Termi-nous has let go of Bitwarden's key; it asks for the master password next time.", 5000);
    }
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "vault",
    "Password Managers",
    "Types a password or user name from Windows Credential Manager, 1Password (op) or Bitwarden (bw) into the session "
    "in use, such as at a login or sudo prompt. Nothing is kept, logged or put on the clipboard. Ctrl+Shift+U.",
    "1.0",
    Load,
    nullptr,
    Unload,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    Commands,
    RunCommand,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
