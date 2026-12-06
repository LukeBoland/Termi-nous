// The Password Managers plugin: type a password or user name from Windows Credential Manager, 1Password, Bitwarden,
// KeePassXC, Dashlane or Keeper into the session in use, such as at a login or sudo prompt. Choosing an entry is the approval
// for that one use. KeePass databases' master passwords, once given, are kept in memory until locked again.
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
#include <commdlg.h>
#include <wincred.h>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comdlg32.lib")

namespace {

using namespace tn;
using namespace tn::vault;

enum : WORD { kIdQuery = 100, kIdList, kIdStatus, kIdEnter, kIdUser, kIdUnlock, kIdPassword };
enum : WPARAM { kListed = 1, kFetched, kUnlocked };
constexpr UINT_PTR kTimerFilter = 1;

std::wstring g_op, g_bw, g_kp, g_dl, g_kc;  // the tools, where they are installed (g_kp: keepassxc-cli, g_dl: dcli, g_kc: keeper)
std::string g_kcConfig;                     // optional Keeper Commander config.json path from settings
std::string g_bwSession;                    // Bitwarden's session key once unlocked, in memory only
bool g_bwLocked = false;

// A KeePass database from settings.json, and its master password once given, in memory only. `open` once unlocked:
// with a password given, or, for one with no password (a key file or YubiKey alone), once asked to.
struct KeePassDb {
    std::string path, password;
    KeePassOptions options;
    bool open = false;
};
std::vector<KeePassDb> g_kpDbs;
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
std::vector<std::string> g_listKpFailed;  // databases whose password didn't open them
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
    if (SearchPathW(nullptr, name, L".cmd", MAX_PATH, found, nullptr)) return found;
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
    g_kp = FindTool(L"keepassxc-cli", {L"%ProgramFiles%\\KeePassXC\\keepassxc-cli.exe",
                                       L"%LOCALAPPDATA%\\Programs\\KeePassXC\\keepassxc-cli.exe"});
    g_dl = FindTool(L"dcli", {L"%APPDATA%\\npm\\dcli.cmd", L"%LOCALAPPDATA%\\Microsoft\\WinGet\\Links\\dcli.exe"});
    g_kc = FindTool(L"keeper", {L"%ProgramFiles%\\Keeper Commander\\keeper.exe",
                                L"%ProgramFiles(x86)%\\Keeper Commander\\keeper.exe",
                                L"%LOCALAPPDATA%\\Programs\\Keeper Commander\\keeper.exe"});
    const Json pmSettings = plugin::Setting("passwordManagers");
    g_kcConfig = pmSettings["keeperConfig"].asString();

    // The KeePass databases named in settings.json, keeping the passwords given for those still there.
    std::vector<KeePassDb> dbs;
    const Json list = pmSettings["keepassDatabases"];
    for (size_t i = 0; list.isArray() && i < list.size(); ++i) {
        KeePassDb db;
        if (list.at(i).isObject()) {
            db.path = list.at(i)["database"].asString();
            db.options.keyFile = list.at(i)["keyFile"].asString();
            db.options.yubikey = list.at(i)["yubikey"].asString();
            db.options.noPassword = list.at(i)["noPassword"].asBool(false);
        } else {
            db.path = list.at(i).asString();
        }
        if (db.path.empty()) continue;
        for (KeePassDb& old : g_kpDbs)
            if (old.path == db.path && old.options == db.options) {
                db.password = std::move(old.password);
                db.open = old.open;
            }
        dbs.push_back(std::move(db));
    }
    for (KeePassDb& old : g_kpDbs) Wipe(old.password);
    g_kpDbs = std::move(dbs);
}

// A database's file name, as the list shows where an entry is from.
std::string FileName(const std::string& path) {
    const size_t slash = path.find_last_of("\\/");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// keepassxc-cli's arguments before the database: quiet (no password prompt printed), and the key file if there is one.
std::wstring KeePassArgs(const std::string& command, const KeePassDb& db) {
    return Utf8ToWide(KeePassArguments(command, db.path, db.options));
}

// Runs a tool without a window, with extra environment variables (how secrets are passed: never on a command line,
// which other programs can read) or a line on its standard input (`input`, how keepassxc-cli takes a password), and
// collects what it prints.
bool RunTool(const std::wstring& tool, const std::wstring& args, const std::vector<std::pair<std::wstring, std::string>>& env,
             std::string& output, unsigned long timeoutMs = 60000, const std::string* input = nullptr) {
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
    HANDLE inRead = nullptr, inWrite = nullptr;
    if (input) {
        if (!CreatePipe(&inRead, &inWrite, &sa, 0)) {
            CloseHandle(readEnd);
            CloseHandle(writeEnd);
            if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
            return false;
        }
        SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
    }
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = input ? inRead : nul;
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
    if (inRead) CloseHandle(inRead);
    if (!ok) {
        CloseHandle(readEnd);
        if (inWrite) CloseHandle(inWrite);
        return false;
    }
    if (g_job) AssignProcessToJobObject(g_job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    if (inWrite) {
        // A line is far less than the pipe holds, so this doesn't wait for the tool to read it.
        std::string line = *input + "\n";
        DWORD wrote = 0;
        WriteFile(inWrite, line.data(), static_cast<DWORD>(line.size()), &wrote, nullptr);
        Wipe(line);
        CloseHandle(inWrite);
    }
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

std::wstring SourceName(const Entry& e) {
    if (e.source == "1password") return L"1Password";
    if (e.source == "bitwarden") return L"Bitwarden";
    if (e.source == "dashlane") return L"Dashlane";
    if (e.source == "keeper") return L"Keeper";
    if (e.source == "keepass") return Utf8ToWide(FileName(e.where));
    return L"Windows";
}

// The first KeePass database still waiting for its password, or null.
KeePassDb* LockedKeePass() {
    if (g_kp.empty()) return nullptr;
    for (KeePassDb& db : g_kpDbs)
        if (!db.open) return &db;
    return nullptr;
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
    ShowWindow(Item(kIdUnlock), (g_bwLocked && !g_bw.empty()) || LockedKeePass() ? SW_SHOW : SW_HIDE);
    EnableWindow(Item(kIdUnlock), !g_busy);
}

void Fill() {
    if (!g_window) return;
    g_shown = FilterEntries(g_entries, GetText(g_window, kIdQuery));
    HWND list = Item(kIdList);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < g_shown.size(); ++i)
        SetRow(list, static_cast<int>(i), {Utf8ToWide(g_shown[i].title), Utf8ToWide(g_shown[i].user), SourceName(g_shown[i])});
    SelectRow(list, 0, static_cast<int>(g_shown.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    if (!g_busy) {
        std::wstring status = g_entries.empty() ? L"Nothing found." : std::to_wstring(g_shown.size()) + L" of " +
                                                                          std::to_wstring(g_entries.size()) + L" entries.";
        if (g_bwLocked) status += L" Bitwarden is locked.";
        if (!g_kp.empty())
            for (const KeePassDb& db : g_kpDbs)
                if (!db.open) status += L" " + Utf8ToWide(FileName(db.path)) + L" is locked.";
        if (g_kp.empty() && !g_kpDbs.empty()) status += L" KeePassXC's keepassxc-cli wasn't found.";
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
    // The databases with a password, copied for the worker (and wiped there).
    std::vector<KeePassDb> kpOpen;
    if (!g_kp.empty())
        for (const KeePassDb& db : g_kpDbs)
            if (db.open) kpOpen.push_back(db);
    bool touch = false;
    for (const KeePassDb& db : kpOpen) touch = touch || IsYubiKeySlot(db.options.yubikey);
    StartJob(touch ? L"Looking in your password managers... Touch your YubiKey if it flashes."
                   : L"Looking in your password managers...", [local, op = g_op, bw = g_bw, env = BitwardenEnv(), kp = g_kp,
                                                        kpOpen, dl = g_dl, kc = g_kc, kcConfig = g_kcConfig]() mutable {
        std::vector<Entry> all = local;
        std::vector<std::string> problems, kpFailed;
        bool bwLocked = false;
        for (KeePassDb& db : kpOpen) {
            std::string out;
            // The export holds the passwords too; only the group, title and user name are read from it.
            if (RunTool(kp, KeePassArgs("export -f csv", db), {}, out, 60000, db.options.noPassword ? nullptr : &db.password)) {
                for (Entry& e : ParseKeePassCsv(out, db.path)) all.push_back(e);
            } else {
                kpFailed.push_back(db.path);
                problems.push_back(FileName(db.path) + (IsYubiKeySlot(db.options.yubikey)
                                                            ? " didn't open. Is the password right, and the YubiKey in?"
                                                            : " didn't open. Is the password right?"));
            }
            Wipe(out);
            Wipe(db.password);
        }
        if (!dl.empty()) {
            std::string out;
            if (RunTool(dl, L"password --output json", {}, out)) {
                for (Entry& e : ParseDashlaneList(out)) all.push_back(e);
            } else {
                problems.push_back("Dashlane didn't answer: run dcli sync once in a terminal, so that it is logged in.");
            }
            Wipe(out);  // it lists the passwords too
        }
        if (!kc.empty()) {
            std::string out;
            if (RunTool(kc, Utf8ToWide(KeeperArguments("list -l --format json", kcConfig)), {}, out)) {
                for (Entry& e : ParseKeeperList(out)) all.push_back(e);
            } else {
                problems.push_back(
                    "Keeper didn't answer: run keeper shell and turn on persistent login (this-device persistent_login on).");
            }
            Wipe(out);
        }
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
        g_listKpFailed = std::move(kpFailed);
        g_mailbox.Post(kListed);
    });
    for (KeePassDb& db : kpOpen) Wipe(db.password);
}

void Listed() {
    JobDone();
    g_entries = std::move(g_listed);
    g_problems = std::move(g_listProblems);
    g_bwLocked = g_listBwLocked;
    // A password that didn't open its database is let go, so that it is asked for again.
    for (const std::string& path : g_listKpFailed)
        for (KeePassDb& db : g_kpDbs)
            if (db.path == path) {
                Wipe(db.password);
                db.open = false;
            }
    g_listKpFailed.clear();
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
    KeePassDb db;
    if (e.source == "keepass") {
        for (const KeePassDb& d : g_kpDbs)
            if (d.path == e.where) db = d;
        if (!db.open) {
            SetStatus(Utf8ToWide(FileName(e.where)) + L" is locked again; unlock it first.");
            return;
        }
    }
    const bool touch = e.source == "keepass" && IsYubiKeySlot(db.options.yubikey);
    StartJob(L"Getting it from " + SourceName(e) + (touch ? L"... Touch your YubiKey if it flashes." : L"..."), [e, op = g_op, bw = g_bw, env = BitwardenEnv(), kp = g_kp,
                                                            dl = g_dl, kc = g_kc, kcConfig = g_kcConfig, db]() mutable {
        std::string secret;
        bool ok = false;
        if (e.source == "1password") ok = RunTool(op, L"item get " + Utf8ToWide(e.id) + L" --fields label=password --reveal", {}, secret);
        else if (e.source == "bitwarden") ok = RunTool(bw, L"get password " + Utf8ToWide(e.id), env, secret);
        else if (e.source == "dashlane")
            ok = RunTool(dl, L"password " + Utf8ToWide(QuoteArgument("id=" + e.id)) + L" --output password", {}, secret);
        else if (e.source == "keeper" && IsKeeperUid(e.id)) {
            std::string out;
            if (RunTool(kc, Utf8ToWide(KeeperArguments("get --format json -- " + e.id, kcConfig)), {}, out)) {
                ok = ParseKeeperPassword(out, secret);
            }
            Wipe(out);
        }
        else if (e.source == "keepass")
            ok = RunTool(kp, KeePassArgs("show -s -a Password", db) + L" " + Utf8ToWide(QuoteArgument(e.id)), {}, secret,
                         60000, db.options.noPassword ? nullptr : &db.password);
        Wipe(db.password);
        TrimLineEnd(secret);
        if (!ok || secret.empty()) {
            Wipe(secret);
            g_secretProblem = "It couldn't be got from " + WideToUtf8(SourceName(e)) + ".";
        } else {
            g_secret = std::move(secret);
            g_secretProblem.clear();
        }
        g_mailbox.Post(kFetched);
    });
    Wipe(db.password);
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

// Asks for a master password, in a box that shows only dots. False if cancelled.
bool AskMasterPassword(const std::wstring& title, const std::wstring& label, std::string& password) {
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
    TemplateBuilder t(title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 232, 66);
    t.Add(kStatic, label.c_str(), kNoId, SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 10, 8, 212, 9);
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
    if (!(g_bwLocked && !g_bw.empty())) {
        // A KeePass database: its password is kept, and tried by listing its entries again. One with no password (a
        // key file or YubiKey alone) is just tried.
        KeePassDb* db = LockedKeePass();
        if (!db) return;
        const std::wstring name = Utf8ToWide(FileName(db->path));
        if (!db->options.noPassword) {
            if (!AskMasterPassword(L"Unlock " + name, L"The master password of " + name + L":", password)) return;
            db->password = std::move(password);
        }
        db->open = true;
        List();
        return;
    }
    if (!AskMasterPassword(L"Unlock Bitwarden", L"Bitwarden's master password:", password)) return;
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
    t.Add(kButton, L"&Unlock...", kIdUnlock, WS_TABSTOP | BS_PUSHBUTTON, 238, 157, 74, 14);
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
    for (KeePassDb& db : g_kpDbs) {
        Wipe(db.password);
        db.open = false;
    }
    g_entries.clear();
    plugin::Host() = nullptr;
}

// Asks for a KeePass database (.kdbx) and adds it to settings.json's list.
void AddKeePass() {
    std::wstring path(32768, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = plugin::MainWindow();
    ofn.lpstrFilter = L"KeePass databases (*.kdbx)\0*.kdbx\0All files\0*.*\0";
    ofn.lpstrFile = path.data();
    ofn.nMaxFile = static_cast<DWORD>(path.size());
    ofn.lpstrTitle = L"Add a KeePass Database";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    path.resize(wcslen(path.c_str()));
    const std::string chosen = WideToUtf8(path);
    Json settings = plugin::Setting("passwordManagers");
    if (!settings.isObject()) settings = Json::MakeObject();
    Json list = settings["keepassDatabases"];
    if (!list.isArray()) list = Json::MakeArray();
    for (size_t i = 0; i < list.size(); ++i) {
        const Json& item = list.at(i);
        if ((item.isObject() ? item["database"].asString() : item.asString()) == chosen) {
            plugin::Banner(FileName(chosen) + " is already among the password managers.", 4000);
            return;
        }
    }
    list.push(Json(chosen));
    settings.set("keepassDatabases", list);
    std::string error;
    if (!plugin::SaveSetting("passwordManagers", settings, &error)) {
        plugin::Banner("It couldn't be saved: " + error, 6000);
        return;
    }
    FindTools();
    plugin::Banner(FileName(chosen) + (g_kp.empty() ? " added; keepassxc-cli, which comes with KeePassXC, is needed to read it."
                                                     : " added: Ctrl+Shift+U asks for its password."), 6000);
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand type{"type", "Type a Password from a Password Manager...", "ctrl+shift+u"};
    add(context, &type);
    const TnCommand lock{"lock", "Lock the Password Managers Again", nullptr};
    add(context, &lock);
    const TnCommand addKeePass{"addKeePass", "Add a KeePass Database to the Password Managers...", nullptr};
    add(context, &addKeePass);
}

void RunCommand(const char* id) {
    const std::string command = id;
    if (command == "type") {
        Show();
    } else if (command == "lock") {
        Wipe(g_bwSession);
        for (KeePassDb& db : g_kpDbs) {
            Wipe(db.password);
            db.open = false;
        }
        plugin::Banner("Termi-nous has let go of Bitwarden's key and the KeePass passwords; it asks for them next time.", 5000);
    } else if (command == "addKeePass") {
        AddKeePass();
    }
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "vault",
    "Password Managers",
    "Types a password or user name from Windows Credential Manager, 1Password (op), Bitwarden (bw), KeePassXC "
    "(keepassxc-cli), Dashlane (dcli) or Keeper (keeper) into the session "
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
