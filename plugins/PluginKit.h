// C++ conveniences for writing a Termi-nous plugin on top of include/TermiNousPlugin.h. Header only; each plugin DLL
// gets its own copy of what it keeps.
#pragma once

#include "../include/TermiNousPlugin.h"
#include "ErrorLog.h"
#include "Help.h"
#include "Json.h"
#include "Utf.h"
#include "Win32Common.h"

#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <shellapi.h>
#include <shobjidl.h>

namespace tn::plugin {

// The host's API, as given to Load. Null while the plugin isn't loaded.
inline const TnHostApi*& Host() {
    static const TnHostApi* host = nullptr;
    return host;
}

// The plugin DLL itself, for registering window classes.
inline HINSTANCE Module() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&Host), &self);
    return self;
}

// The plugin's id: the name of its DLL, and of its help file.
inline std::string Id() {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(Module(), path, MAX_PATH);
    std::wstring name = path;
    name = name.substr(name.find_last_of(L'\\') + 1);
    return WideToUtf8(name.substr(0, name.find_last_of(L'.')));
}

// The Help button of the plugin's message boxes and windows, opened by the host.
inline const bool kHelpOpens = [] {
    OpenHelpWith() = [](const HelpAt& help) {
        if (Host()) Host()->ShowHelp(Host()->host, help.file ? help.file : Id().c_str(), help.section);
    };
    return true;
}();

inline HWND MainWindow() { return Host() ? static_cast<HWND>(Host()->MainWindow(Host()->host)) : nullptr; }
inline HMONITOR ActiveMonitor() { return Host() ? static_cast<HMONITOR>(Host()->ActiveMonitor(Host()->host)) : nullptr; }

inline void Banner(const std::string& text, int milliseconds = 5000) {
    if (Host()) Host()->ShowBanner(Host()->host, text.c_str(), milliseconds);
}

// A banner with a Help button, for what is in the error log already or doesn't belong there.
inline void HelpBanner(const std::string& text, int milliseconds, const HelpAt& help) {
    if (Host())
        Host()->ShowErrorBanner(Host()->host, text.c_str(), milliseconds, help.file ? help.file : Id().c_str(), help.section);
}

// Something that went wrong: shown with a Help button, and in the error log.
inline void ErrorBanner(const std::string& text, int milliseconds = 6000, const HelpAt& help = kHelpTrouble) {
    LogError(text, "");
    HelpBanner(text, milliseconds, help);
}

// What is wrong with the settings: the first is shown, and all of them are in the error log.
inline void Warn(const std::vector<std::string>& warnings) {
    for (const std::string& w : warnings) LogError("Reading settings.json", w);
    if (!warnings.empty())
        HelpBanner(warnings.front() + (warnings.size() > 1 ? " (and " + std::to_string(warnings.size() - 1) +
                                                                 " more: Open Error Log in the command palette)"
                                                           : ""),
                   6000, HelpAt{"Settings"});
}

// A top-level key of settings.json; null if it isn't there.
// Opens a page of Windows' settings ("ms-settings:..."), or a tool such as "devmgmt.msc", for a section's menu row.
inline void OpenWindowsSettings(const wchar_t* target, const std::string& name) {
    const auto opened = reinterpret_cast<INT_PTR>(ShellExecuteW(MainWindow(), L"open", target, nullptr, nullptr, SW_SHOWNORMAL));
    if (opened <= 32) ErrorBanner("Windows couldn't open " + name);
}

inline Json Setting(const char* key) {
    Json value;
    if (!Host()) return value;
    const size_t size = Host()->GetSetting(Host()->host, key, nullptr, 0);
    if (size == 0) return value;
    std::string text(size, '\0');
    Host()->GetSetting(Host()->host, key, text.data(), text.size());
    text.resize(size - 1);
    Json::Parse(text, value);
    return value;
}

inline bool SaveSetting(const char* key, const Json& value, std::string* error = nullptr) {
    if (!Host()) return false;
    char problem[512] = {};
    const std::string text = value.Dump(0);
    if (Host()->SetSetting(Host()->host, key, text.c_str(), problem, sizeof(problem))) return true;
    if (error) *error = problem;
    return false;
}

// This plugin's hosts: its own list in settings.json and those of the host lookup list, as one list; null if none.
inline Json Hosts() {
    Json value;
    if (!Host()) return value;
    const size_t size = Host()->GetHosts(Host()->host, Id().c_str(), nullptr, 0);
    if (size == 0) return value;
    std::string text(size, '\0');
    Host()->GetHosts(Host()->host, Id().c_str(), text.data(), text.size());
    text.resize(size - 1);
    Json::Parse(text, value);
    return value;
}

// Saves them as edited: those of the lookup list go back there.
inline bool SaveHosts(const Json& hosts, std::string* error = nullptr) {
    if (!Host()) return false;
    char problem[512] = {};
    if (Host()->SaveHosts(Host()->host, Id().c_str(), hosts.Dump(0).c_str(), problem, sizeof(problem))) return true;
    if (error) *error = problem;
    return false;
}

// The password a host's saved password (passwordFrom) names, through the host: vault:, cred:, or a password manager's
// entry. True with it in `secret` (the caller wipes it), or false with why. Only on the window's thread.
inline bool ReadSavedPassword(const std::string& ref, const std::string& purpose, HWND owner, std::string& secret,
                              std::string& why) {
    if (!Host() || !Host()->ReadSavedPassword) {
        why = "Termi-nous can't read saved passwords here.";
        return false;
    }
    char problem[512] = {};
    secret.clear();
    const int ok = Host()->ReadSavedPassword(
        Host()->host, ref.c_str(), purpose.c_str(), owner, &secret,
        [](void* c, const char* s, size_t n) { static_cast<std::string*>(c)->assign(s, n); }, problem, sizeof(problem));
    if (ok) return true;
    why = problem;
    return false;
}

// The box for choosing a saved password; `ref` holds the one chosen before, and the one chosen after. False if cancelled.
inline bool ChooseSavedPassword(HWND owner, std::string& ref) {
    if (!Host() || !Host()->ChooseSavedPassword) return false;
    char buffer[2048] = {};
    for (size_t i = 0; i < ref.size() && i + 1 < sizeof(buffer); ++i) buffer[i] = ref[i];
    if (!Host()->ChooseSavedPassword(Host()->host, owner, buffer, sizeof(buffer))) return false;
    ref = buffer;
    return true;
}

inline void CopyOut(const std::string& text, char* buffer, size_t size) {
    if (!buffer || size == 0) return;
    const size_t n = text.size() < size - 1 ? text.size() : size - 1;
    for (size_t i = 0; i < n; ++i) buffer[i] = text[i];
    buffer[n] = '\0';
}

// Ends a thread that reads what a program writes. It ends once nothing holds the pipe open, but a program that one
// started may keep it open: that is waited for until `until` (as GetTickCount64 counts), and then given up on.
inline void JoinReader(std::thread& reader, ULONGLONG until) {
    for (;;) {
        const ULONGLONG now = GetTickCount64();
        if (WaitForSingleObject(reader.native_handle(), now < until ? static_cast<DWORD>(until - now) : 100) == WAIT_OBJECT_0) break;
        CancelSynchronousIo(reader.native_handle());
    }
    reader.join();
}

// Runs a command without a window and collects what it prints to standard output, giving up (and ending it) after
// `timeoutMs`. With a `job`, the process is put in it, so that closing the job ends it early. True if it finished in
// time; `exitCode` says how. With `withErrors`, what it prints to standard error is collected too (for a reason to show).
// Not starting, taking too long and, for a caller that asks for `exitCode`, failing are written to the error log, with
// what it printed to standard error.
inline bool RunAndRead(const std::wstring& commandLine, unsigned long timeoutMs, std::string& output,
                       HANDLE job = nullptr, unsigned long* exitCode = nullptr, bool withErrors = false) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) return false;
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    // The program alone: its arguments can hold what doesn't belong in a log.
    const std::string program = WideToUtf8(commandLine.empty() || commandLine[0] != L'"'
                                               ? commandLine.substr(0, commandLine.find(L' '))
                                               : commandLine.substr(1, commandLine.find(L'"', 1) - 1));
    HANDLE errorsRead = nullptr, errorsWrite = nullptr;
    if (!withErrors && CreatePipe(&errorsRead, &errorsWrite, &sa, 0)) SetHandleInformation(errorsRead, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                             OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = writeEnd;
    si.hStdError = withErrors ? writeEnd : errorsWrite ? errorsWrite : nul;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = commandLine;
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
                                   nullptr, nullptr, &si, &pi);
    if (!ok) LogError("Running " + program, WideToUtf8(LastErrorMessage()));
    CloseHandle(writeEnd);
    if (errorsWrite) CloseHandle(errorsWrite);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(readEnd);
        if (errorsRead) CloseHandle(errorsRead);
        return false;
    }
    if (job) AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    // Read on another thread, so that the wait can give up.
    std::thread reader([&] {
        char buf[4096];
        DWORD got = 0;
        while (ReadFile(readEnd, buf, sizeof(buf), &got, nullptr) && got > 0)
            Guarded("Reading what a program printed", [&] { output.append(buf, got); });
    });
    std::string errors;
    std::thread errorReader([&] {
        char buf[1024];
        DWORD got = 0;
        while (errorsRead && ReadFile(errorsRead, buf, sizeof(buf), &got, nullptr) && got > 0)
            if (errors.size() < 4096) errors.append(buf, got);
    });
    const ULONGLONG started = GetTickCount64();
    const bool finished = WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_OBJECT_0;
    if (!finished) TerminateProcess(pi.hProcess, 1);
    JoinReader(reader, finished ? started + timeoutMs : 0);
    // Unlike standard output, a service that the program started may keep this one: not waited for.
    while (WaitForSingleObject(errorReader.native_handle(), 500) == WAIT_TIMEOUT)
        CancelSynchronousIo(errorReader.native_handle());
    errorReader.join();
    if (errorsRead) CloseHandle(errorsRead);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    if (exitCode) *exitCode = code;
    // One ended with its job was stopped from here.
    if (!finished) LogError("Running " + program, "it didn't finish within " + std::to_string(timeoutMs / 1000) + " seconds");
    else if (exitCode && code != 0)
        LogError("Running " + program, "it ended with code " + std::to_string(static_cast<long>(code)) + ": " +
                                           (withErrors ? output.substr(0, 4096) : errors));
    CloseHandle(readEnd);
    CloseHandle(pi.hProcess);
    return finished;
}

// Asks for a folder with Windows' own picker. False if cancelled.
inline bool PickFolder(HWND owner, const wchar_t* title, std::wstring& out) {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return false;
    bool chosen = false;
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(title);
    IShellItem* item = nullptr;
    PWSTR path = nullptr;
    if (SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResult(&item)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        out = path;
        chosen = true;
    }
    CoTaskMemFree(path);
    if (item) item->Release();
    dialog->Release();
    return chosen;
}

// A job object whose processes end when it is closed.
inline HANDLE MakeKillJob() {
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    }
    return job;
}

// Stops a thread that runs programs in a kill job (MakeKillJob), as a plugin unloads: the job's programs are ended
// until the thread has finished (a program it starts meanwhile goes into the job, and is ended too), then the thread
// is joined, and only then is the job closed. Closing the job first would end its programs as well, but the thread
// could still give a program it starts to the closed handle, which by then may be another object's.
inline void EndJobAndJoin(HANDLE& job, std::thread& worker) {
    if (worker.joinable()) {
        for (;;) {
            if (job) TerminateJobObject(job, 1);
            if (WaitForSingleObject(worker.native_handle(), 20) != WAIT_TIMEOUT) break;
        }
        worker.join();
    }
    if (job) CloseHandle(job);
    job = nullptr;
}

// A message-only window of the plugin's own, so that its threads can hand work to the window thread. `handler` runs
// on the window thread for each Post.
class Mailbox {
public:
    using Handler = void (*)(WPARAM, LPARAM);
    bool Open(const wchar_t* className, Handler handler) {
        handler_ = handler;
        className_ = className;
        WNDCLASSW wc{};
        wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM w, LPARAM l) -> LRESULT {
            auto* self = reinterpret_cast<Mailbox*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (msg == WM_APP && self && self->handler_) {
                std::string why;
                if (!Guarded("An unexpected error", [&] { self->handler_(w, l); }, &why))
                    HelpBanner("Something went wrong: " + why + " Open Error Log in the command palette has more.", 8000, kHelpTrouble);
                return 0;
            }
            return DefWindowProcW(hwnd, msg, w, l);
        };
        wc.hInstance = Module();
        wc.lpszClassName = className;
        RegisterClassW(&wc);
        hwnd_ = CreateWindowExW(0, className, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, Module(), nullptr);
        if (hwnd_) SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        return hwnd_ != nullptr;
    }
    void Close() {
        if (hwnd_) DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        // Messages still queued for it are dropped with it.
        if (className_) UnregisterClassW(className_, Module());
    }
    void Post(WPARAM w = 0, LPARAM l = 0) const {
        if (hwnd_) PostMessageW(hwnd_, WM_APP, w, l);
    }
    HWND hwnd() const { return hwnd_; }

private:
    HWND hwnd_ = nullptr;
    Handler handler_ = nullptr;
    const wchar_t* className_ = nullptr;
};

// Convenience builder for API 9 GetSettingsTab callbacks: keeps backing strings alive during the callback.
inline void ProvideSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*), const std::string& title,
                               const std::string& subtitle, const std::string& details,
                               const std::vector<std::pair<std::string, std::string>>& items,
                               const std::vector<std::pair<std::string, std::string>>& actions) {
    if (!provide) return;
    std::vector<TnSettingsItem> cItems;
    cItems.reserve(items.size());
    for (const auto& kv : items) cItems.push_back({kv.first.c_str(), kv.second.c_str()});
    std::vector<TnSettingsAction> cActions;
    cActions.reserve(actions.size());
    for (const auto& kv : actions) cActions.push_back({kv.first.c_str(), kv.second.c_str()});
    const TnSettingsTab tab{
        title.c_str(),
        subtitle.c_str(),
        details.empty() ? nullptr : details.c_str(),
        cItems.empty() ? nullptr : cItems.data(),
        cItems.size(),
        cActions.empty() ? nullptr : cActions.data(),
        cActions.size(),
    };
    provide(context, &tab);
}

}  // namespace tn::plugin
