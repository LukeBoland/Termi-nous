#include "Session.h"
#include "ErrorLog.h"
#include "AuditLog.h"
#include "SecretVault.h"
#include "Timezone.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <utility>

#include "Utf.h"

#ifdef _WIN32
#include <shlobj.h>

#include "Elevated.h"
#endif

namespace tn {

namespace {

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

}  // namespace

#ifdef _WIN32

namespace {

// The pseudoconsole: Microsoft's own build of it (conpty.dll, with OpenConsole.exe beside it) when it is next to the
// program, or else the one in Windows. Windows' older one keeps its own copy of the screen, re-wraps it on a resize
// and paints it again, joining rows it took as wrapped (any full-width row, such as an AI agent's input box or apt's
// progress bar) into bars across the screen; the newer one leaves that to the terminal, which reflows its lines.
struct ConPtyApi {
    using CreateFn = HRESULT(WINAPI*)(COORD, HANDLE, HANDLE, DWORD, HPCON*);
    using ResizeFn = HRESULT(WINAPI*)(HPCON, COORD);
    using CloseFn = void(WINAPI*)(HPCON);
    CreateFn create = CreatePseudoConsole;
    ResizeFn resize = ResizePseudoConsole;
    CloseFn close = ClosePseudoConsole;
    bool bundled = false;

    static const ConPtyApi& Get() {
        static const ConPtyApi api = Load();
        return api;
    }

private:
    static ConPtyApi Load() {
        ConPtyApi api;
        wchar_t exe[MAX_PATH]{};
        const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) return api;
        std::wstring dir(exe, n);
        dir.resize(dir.find_last_of(L"\\/") + 1);
        if (GetFileAttributesW((dir + L"OpenConsole.exe").c_str()) == INVALID_FILE_ATTRIBUTES) return api;
        // From the program's folder only, by its full path.
        HMODULE dll = LoadLibraryExW((dir + L"conpty.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!dll) return api;
        auto create = reinterpret_cast<CreateFn>(GetProcAddress(dll, "ConptyCreatePseudoConsole"));
        auto resize = reinterpret_cast<ResizeFn>(GetProcAddress(dll, "ConptyResizePseudoConsole"));
        auto close = reinterpret_cast<CloseFn>(GetProcAddress(dll, "ConptyClosePseudoConsole"));
        if (!create || !resize || !close) return api;
        api.create = create;
        api.resize = resize;
        api.close = close;
        api.bundled = true;
        return api;
    }
};

// ConPTY local shell implementation using Windows Pseudo Console API.
class ConPtySession : public ISession {
public:
    ConPtySession(const Profile& profile, std::function<void(const char*, size_t)> onData,
                  std::function<void(int)> onExit)
        : profile_(profile), onData_(std::move(onData)), onExit_(std::move(onExit)) {}

    ~ConPtySession() override { Terminate(); }

    bool Start(int cols, int rows, std::string* errorOut) override {
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;

        HANDLE inRead = INVALID_HANDLE_VALUE, outWrite = INVALID_HANDLE_VALUE;
        if (!CreatePipe(&inRead, &inWrite_, &sa, 0) || !CreatePipe(&outRead_, &outWrite, &sa, 0)) {
            if (errorOut) *errorOut = "CreatePipe failed: " + WideToUtf8(LastErrorMessage());
            if (inRead != INVALID_HANDLE_VALUE) CloseHandle(inRead);
            return false;
        }
        SetHandleInformation(inWrite_, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(outRead_, HANDLE_FLAG_INHERIT, 0);

        COORD size{static_cast<SHORT>(std::max(1, cols)), static_cast<SHORT>(std::max(1, rows))};
        HRESULT hr = ConPtyApi::Get().create(size, inRead, outWrite, 0, &hpc_);
        CloseHandle(inRead);
        CloseHandle(outWrite);
        if (FAILED(hr)) {
            if (errorOut) *errorOut = "CreatePseudoConsole failed";
            return false;
        }

        SIZE_T attrSize = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
        attrBuf_.resize(attrSize);
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        // Null std handles stop the child from picking up our own redirected stdio instead of the pseudoconsole.
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf_.data());
        if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attrSize) ||
            !UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, hpc_, sizeof(hpc_),
                                       nullptr, nullptr)) {
            if (errorOut) *errorOut = "UpdateProcThreadAttribute failed";
            return false;
        }

        std::wstring cmd = Utf8ToWide(profile_.commandLine.empty() ? "powershell.exe" : profile_.commandLine);
        std::wstring cwd;
        if (!profile_.startingDirectory.empty()) {
            wchar_t expanded[MAX_PATH * 2];
            std::wstring raw = Utf8ToWide(profile_.startingDirectory);
            DWORD n = ExpandEnvironmentStringsW(raw.c_str(), expanded, static_cast<DWORD>(std::size(expanded)));
            cwd = (n > 0 && n <= std::size(expanded)) ? expanded : raw;
        } else if (GetFileAttributesW(LaunchFolder().c_str()) != INVALID_FILE_ATTRIBUTES) {
            cwd = LaunchFolder();
        }

        // The environment: Termi-nous's own, with what every session gets from its terminal (that it has true colour,
        // and which terminal it is, as programs such as Gemini CLI look for) and then what the profile sets.
        std::vector<std::pair<std::string, std::string>> vars = {{"COLORTERM", "truecolor"}, {"TERM_PROGRAM", "Termi-nous"}};
        if (const std::string posixTz = PosixTzValue(profile_.timezone); !posixTz.empty()) {
            vars.push_back({"TZ", posixTz});
        }
        {
            // Into WSL too: WSLENV lists the variables that cross over.
            wchar_t wslenv[2048];
            const DWORD n = GetEnvironmentVariableW(L"WSLENV", wslenv, static_cast<DWORD>(std::size(wslenv)));
            std::string list = n > 0 && n < std::size(wslenv) ? WideToUtf8(std::wstring(wslenv, n)) : std::string();
            for (const char* name : {"COLORTERM", "TERM_PROGRAM"})
                if ((":" + list + ":").find(std::string(":") + name + ":") == std::string::npos)
                    list += (list.empty() ? "" : ":") + std::string(name);
            vars.push_back({"WSLENV", list});
        }
        std::vector<std::string> missingSecrets;
        auto resolvedEnv = ResolveVaultEnvironment(profile_.environment, GetVaultSecret, &missingSecrets);
        for (auto& kv : resolvedEnv) {
            bool replaced = false;
            for (auto& v : vars)
                if (_stricmp(v.first.c_str(), kv.first.c_str()) == 0) {
                    v.second = std::move(kv.second);
                    replaced = true;
                }
            if (!replaced) vars.push_back(std::move(kv));
        }
        std::vector<wchar_t> envBlock;
        DWORD createFlags = EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT;
        if (LPWCH baseEnv = GetEnvironmentStringsW()) {
            // What is set here replaces what is inherited: with both, the first would count.
            auto overridden = [&](const wchar_t* entry) {
                const wchar_t* eq = wcschr(entry + 1, L'=');  // names like "=C:" start with '='
                const size_t nameLen = eq ? static_cast<size_t>(eq - entry) : wcslen(entry);
                for (const auto& kv : vars) {
                    const std::wstring name = Utf8ToWide(kv.first);
                    if (name.size() == nameLen && _wcsnicmp(name.c_str(), entry, nameLen) == 0) return true;
                }
                return false;
            };
            const wchar_t* p = baseEnv;
            while (*p) {
                size_t len = wcslen(p) + 1;
                if (!overridden(p)) envBlock.insert(envBlock.end(), p, p + len);
                p += len;
            }
            FreeEnvironmentStringsW(baseEnv);
        }
        for (auto& kv : vars) {
            std::wstring entry = Utf8ToWide(kv.first + "=" + kv.second);
            envBlock.insert(envBlock.end(), entry.begin(), entry.end());
            envBlock.push_back(L'\0');
            if (!entry.empty()) SecureZeroMemory(entry.data(), entry.size() * sizeof(wchar_t));
            WipeString(kv.second);
        }
        envBlock.push_back(L'\0');

        BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, createFlags,
                                 envBlock.empty() ? nullptr : envBlock.data(),
                                 cwd.empty() ? nullptr : cwd.c_str(), &si.StartupInfo, &pi_);
        WipeWideBuffer(envBlock);
        DeleteProcThreadAttributeList(si.lpAttributeList);
        if (!ok) {
            if (errorOut) *errorOut = "Windows couldn't run \"" + profile_.commandLine + "\": " + WideToUtf8(LastErrorMessage());
            return false;
        }
        for (const std::string& miss : missingSecrets) {
            const std::string note = "\x1b[33m[Secret vault: \"" + miss + "\" not found in Windows Credential Manager]\x1b[0m\r\n";
            if (onData_) onData_(note.data(), note.size());
        }

        alive_ = true;
        startedAt_ = GetTickCount64();
        reader_ = std::thread([this]() { ReaderLoop(); });
        watcher_ = std::thread([this]() { WatchProcess(); });
        writer_ = std::thread([this]() { WriterLoop(); });

        if (!profile_.startupCommand.empty()) {
            Write(profile_.startupCommand + "\r\n");
        }
        return true;
    }

    void Write(const std::string& data) override {
        if (!alive_ || inWrite_ == INVALID_HANDLE_VALUE || data.empty()) return;
        {
            std::lock_guard<std::mutex> lock(writeLock_);
            toWrite_ += data;
        }
        writeReady_.notify_one();
    }

    void Resize(int cols, int rows) override {
        std::lock_guard<std::mutex> lock(hpcMutex_);
        if (!hpc_) return;
        COORD size{static_cast<SHORT>(std::max(1, cols)), static_cast<SHORT>(std::max(1, rows))};
        ConPtyApi::Get().resize(hpc_, size);
    }

    void Terminate() override {
        alive_ = false;
        // Losing its console while it is still starting up makes Windows show the user an "unable to start correctly
        // (0xc0000142)" error for the shell, so end one that has only just been launched first. It has nothing to lose.
        if (pi_.hProcess && GetTickCount64() - startedAt_ < kStartupMs) {
            TerminateProcess(pi_.hProcess, 0);
            WaitForSingleObject(pi_.hProcess, 1000);
        }
        ClosePty();
        if (pi_.hProcess && WaitForSingleObject(pi_.hProcess, 50) == WAIT_TIMEOUT) TerminateProcess(pi_.hProcess, 0);
        if (watcher_.joinable()) watcher_.join();
        if (writer_.joinable()) {
            {
                std::lock_guard<std::mutex> lock(writeLock_);
                stopWriting_ = true;
            }
            writeReady_.notify_one();
            while (WaitForSingleObject(writer_.native_handle(), 10) == WAIT_TIMEOUT) CancelSynchronousIo(writer_.native_handle());
            writer_.join();
        }
        if (reader_.joinable()) {
            // The reader normally ends on its own once the pseudoconsole is gone. If not, abort its blocking read,
            // repeating because a cancel that lands between two reads has no effect.
            HANDLE reader = reader_.native_handle();
            DWORD wait = WaitForSingleObject(reader, 200);
            stopReading_ = true;
            while (wait == WAIT_TIMEOUT) {
                CancelSynchronousIo(reader);
                wait = WaitForSingleObject(reader, 10);
            }
            reader_.join();
        }
        // The threads have finished, so nothing else can be using these handles.
        if (inWrite_ != INVALID_HANDLE_VALUE) { CloseHandle(inWrite_); inWrite_ = INVALID_HANDLE_VALUE; }
        if (outRead_ != INVALID_HANDLE_VALUE) { CloseHandle(outRead_); outRead_ = INVALID_HANDLE_VALUE; }
        if (pi_.hProcess) { CloseHandle(pi_.hProcess); pi_.hProcess = nullptr; }
        if (pi_.hThread) { CloseHandle(pi_.hThread); pi_.hThread = nullptr; }
    }

    bool IsAlive() const override { return alive_; }
    int ExitCode() const override { return exitCode_; }
    uint32_t ProcessId() const override { return alive_ ? pi_.dwProcessId : 0; }

private:
    // Closes the pseudoconsole once, whichever thread gets here first. The close itself runs outside the lock
    // because it can block until the reader has drained the remaining output.
    void ClosePty() {
        HPCON hpc = nullptr;
        {
            std::lock_guard<std::mutex> lock(hpcMutex_);
            std::swap(hpc, hpc_);
        }
        if (hpc) ConPtyApi::Get().close(hpc);
    }

    // ConPTY keeps the output pipe open after the shell exits, so the reader would wait forever. Closing the
    // pseudoconsole when the process ends lets the reader drain what is left, reach end-of-file and report the exit.
    void WatchProcess() {
        WaitForSingleObject(pi_.hProcess, INFINITE);
        ClosePty();
    }

    // What is typed or pasted goes to the program from here, as it waits while the program isn't reading.
    void WriterLoop() {
        std::unique_lock<std::mutex> lock(writeLock_);
        for (;;) {
            writeReady_.wait(lock, [this] { return stopWriting_ || !toWrite_.empty(); });
            if (stopWriting_) break;
            std::string data;
            data.swap(toWrite_);
            lock.unlock();
            bool ok = true;
            for (size_t at = 0; ok && at < data.size();) {
                DWORD written = 0;
                ok = WriteFile(inWrite_, data.data() + at, static_cast<DWORD>(std::min<size_t>(data.size() - at, 65536)), &written, nullptr) &&
                     written > 0;
                at += written;
            }
            SecureZeroMemory(data.data(), data.size());
            lock.lock();
            if (!ok) break;  // the session is over
        }
    }

    void ReaderLoop() {
        char buf[8192];
        while (!stopReading_) {
            DWORD n = 0;
            BOOL ok = ReadFile(outRead_, buf, sizeof(buf), &n, nullptr);
            if (!ok || n == 0) break;
            if (onData_) Guarded("Reading what a session printed", [&] { onData_(buf, n); });
        }
        DWORD code = 0;
        if (pi_.hProcess) {
            WaitForSingleObject(pi_.hProcess, 500);
            GetExitCodeProcess(pi_.hProcess, &code);
        }
        exitCode_ = static_cast<int>(code);
        alive_ = false;
        if (onExit_) onExit_(exitCode_);
    }

    bool IsElevated() const override { return alive_ && IsProcessElevated(); }

    Profile profile_;
    std::function<void(const char*, size_t)> onData_;
    std::function<void(int)> onExit_;
    static constexpr ULONGLONG kStartupMs = 2000;
    ULONGLONG startedAt_ = 0;
    std::mutex hpcMutex_;
    HPCON hpc_ = nullptr;  // Guarded by hpcMutex_ once the threads are running.
    HANDLE inWrite_ = INVALID_HANDLE_VALUE;
    HANDLE outRead_ = INVALID_HANDLE_VALUE;
    PROCESS_INFORMATION pi_{};
    std::vector<uint8_t> attrBuf_;
    std::thread reader_;
    std::thread watcher_;
    std::thread writer_;
    std::mutex writeLock_;
    std::condition_variable writeReady_;
    std::string toWrite_;
    bool stopWriting_ = false;
    std::atomic<bool> stopReading_{false};
    std::atomic<bool> alive_{false};
    std::atomic<int> exitCode_{0};
};

}  // namespace

#endif  // _WIN32

PluginSessionFactory& PluginSessions() {
    static PluginSessionFactory factory;
    return factory;
}

void SetPluginSessionFactory(PluginSessionFactory factory) { PluginSessions() = std::move(factory); }

namespace {

std::string Base64(const std::string& bytes) {
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < bytes.size(); i += 3) {
        uint32_t v = static_cast<uint8_t>(bytes[i]) << 16;
        if (i + 1 < bytes.size()) v |= static_cast<uint8_t>(bytes[i + 1]) << 8;
        if (i + 2 < bytes.size()) v |= static_cast<uint8_t>(bytes[i + 2]);
        out += digits[(v >> 18) & 63];
        out += digits[(v >> 12) & 63];
        out += i + 1 < bytes.size() ? digits[(v >> 6) & 63] : '=';
        out += i + 2 < bytes.size() ? digits[v & 63] : '=';
    }
    return out;
}

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// PowerShell's prompt, wrapped: the exit status of what ran (D), the folder (OSC 9;9), the prompt (A) and where the
// command starts (B), around whatever prompt there was, such as one a profile set (Oh My Posh, Starship). Reading $?
// resets it, so a failure is made again (an error ignored, not kept in $Error) for that prompt to see: prompts that show
// whether the last command failed read it.
const char kPowerShellIntegration[] =
    "$global:__tnPrompt = $function:prompt\n"
    "function global:prompt {\n"
    "  $tnOk = $?\n"
    "  $tnCode = if ($tnOk) { 0 } elseif ($global:LASTEXITCODE) { $global:LASTEXITCODE } else { 1 }\n"
    "  $e = [char]27; $b = [char]7\n"
    "  if (-not $tnOk) { Write-Error 'failed' -ErrorAction Ignore }\n"
    "  $p = & $global:__tnPrompt\n"
    "  $cwd = if ($PWD.Provider.Name -eq 'FileSystem') { \"$e]9;9;`\"$($PWD.ProviderPath)`\"$b\" } else { '' }\n"
    "  \"$e]133;D;$tnCode$b$cwd$e]133;A$b$p$e]133;B$b\"\n"
    "}\n";

}  // namespace

Profile WithShellIntegration(Profile profile, const std::string& inheritedPrompt) {
    if (!profile.shellIntegration || profile.type != ProfileType::Local) return profile;
    const std::string cmd = profile.commandLine;
    // The program: the first word, or what is in quotes.
    size_t programEnd = 0;
    std::string program;
    if (!cmd.empty() && cmd[0] == '"') {
        const size_t close = cmd.find('"', 1);
        program = cmd.substr(1, close == std::string::npos ? std::string::npos : close - 1);
        programEnd = close == std::string::npos ? cmd.size() : close + 1;
    } else {
        programEnd = std::min(cmd.size(), cmd.find(' '));
        program = cmd.substr(0, programEnd);
    }
    const size_t slash = program.find_last_of("\\/");
    program = LowerAscii(program.substr(slash == std::string::npos ? 0 : slash + 1));
    const std::string args = LowerAscii(cmd.substr(programEnd));
    auto has = [&](const char* word) {
        size_t at = 0;
        while ((at = args.find(word, at)) != std::string::npos) {
            const size_t end = at + std::char_traits<char>::length(word);
            if ((at == 0 || args[at - 1] == ' ') && (end == args.size() || args[end] == ' ' || args[end] == ':')) return true;
            at = end;
        }
        return false;
    };
    const bool powershell = program == "powershell.exe" || program == "powershell" || program == "pwsh.exe" ||
                            program == "pwsh" || program == "pwsh-preview.exe";
    if (powershell) {
        for (const char* own : {"-command", "-c", "-file", "-f", "-encodedcommand", "-ec", "-e", "-noexit", "-noninteractive"})
            if (has(own)) return profile;
        std::string utf16;
        for (char c : std::string(kPowerShellIntegration)) {
            utf16 += c;
            utf16 += '\0';
        }
        profile.commandLine += " -NoExit -EncodedCommand " + Base64(utf16);
        return profile;
    }
    if (program == "cmd.exe" || program == "cmd") {
        if (has("/c") || has("/k") || has("/r")) return profile;
        for (const auto& [name, value] : profile.environment)
            if (LowerAscii(name) == "prompt") return profile;  // the profile sets its own
        const std::string inner = inheritedPrompt.empty() ? "$P$G" : inheritedPrompt;
        profile.environment.push_back({"PROMPT", "$e]133;D$e\\$e]9;9;$P$e\\$e]133;A$e\\" + inner + "$e]133;B$e\\"});
    }
    return profile;
}

#ifdef _WIN32
std::unique_ptr<ISession> CreateLocalSession(const Profile& profile, std::function<void(const char*, size_t)> onData,
                                             std::function<void(int)> onExit) {
    return std::make_unique<ConPtySession>(profile, std::move(onData), std::move(onExit));
}

bool BundledConPtyInUse() { return ConPtyApi::Get().bundled; }
#endif

PaneSession::PaneSession(uint64_t id, const Profile& profile, int cols, int rows, int scrollback,
                         const std::vector<Trigger>& triggers, const std::string& logDir, bool auditLogging)
    : id_(id),
      profile_(profile),
      term_(cols, rows, static_cast<size_t>(std::max(0, scrollback))),
      logDir_(logDir),
      auditEnabled_(auditLogging || profile.auditLogging || profile.logging) {
    term_.onResponse = [this](const std::string& resp) {
        if (session_) session_->Write(resp);
    };
    term_.onBell = [this]() { bellPending_ = true; };
    term_.onNotify = [this](const std::string& title, const std::string& body) {
        // Marked like a bell on its tab, and shown as a notification when the user is elsewhere.
        bellPending_ = true;
        notifyPending_ = true;
        notifyTitle_ = title.substr(0, 200);
        notifyBody_ = body.substr(0, 1000);
    };

    for (const auto& t : triggers) {
        CompiledTrigger ct;
        ct.spec = t;
        try {
            auto flags = std::regex::ECMAScript | std::regex::optimize;
            if (!t.caseSensitive) flags |= std::regex::icase;
            ct.regex = std::regex(t.pattern, flags);
            ct.valid = true;
        } catch (...) {
            ct.valid = false;
        }
        if (ct.valid) triggers_.push_back(std::move(ct));
    }

    if (profile_.logging) OpenLogFile(logDir);
}

PaneSession::~PaneSession() { Terminate(); }

bool PaneSession::Start(HWND notifyHwnd, std::string* errorOut) {
    uiThread_ = std::this_thread::get_id();
#ifdef _WIN32
    notifyHwnd_ = notifyHwnd;
    auto onData = [this](const char* data, size_t len) { OnRawDataFromThread(data, len); };
    auto onExit = [this](int code) { OnExitFromThread(code); };

    if (profile_.elevated != ElevatedShell::None) {
        session_ = CreateElevatedSession(profile_.elevated, profile_.elevatedTarget, notifyHwnd, onData, onExit);
    } else if (profile_.type == ProfileType::Plugin) {
        if (!PluginSessions()) {
            if (errorOut) *errorOut = "Its plugin isn't loaded. Turn it on in Settings > Plugins.";
            term_.Feed("\x1b[1;31m[Its plugin isn't loaded. Turn it on in Settings > Plugins.]\x1b[0m\r\n");
            exited_ = true;
            return false;
        }
        session_ = PluginSessions()(profile_, onData, onExit);
    } else {
        char prompt[1024] = "";
        if (GetEnvironmentVariableA("PROMPT", prompt, sizeof(prompt)) >= sizeof(prompt)) prompt[0] = 0;
        session_ = std::make_unique<ConPtySession>(WithShellIntegration(profile_, prompt), onData, onExit);
    }
    std::string err;
    if (!session_->Start(term_.cols(), term_.rows(), &err)) {
        std::string msg = "\x1b[1;31m[Session failed to start: " + err + "]\x1b[0m\r\n";
        term_.Feed(msg);
        exited_ = true;
        if (errorOut) *errorOut = err;
        return false;
    }
    auditStarted_ = true;
    LogAuditEvent("session_start");
    return true;
#else
    (void)notifyHwnd;
    if (errorOut) *errorOut = "Unsupported platform";
    return false;
#endif
}

void PaneSession::Terminate() {
    {
        // A reader waiting for room must not keep the session from ending.
        std::lock_guard<std::mutex> lock(outMutex_);
        closing_ = true;
    }
    outSpace_.notify_all();
    if (session_) {
        session_->Terminate();
        session_.reset();
    }
    if (auditStarted_ && !auditEnded_.exchange(true)) {
        LogAuditEvent("session_end", {}, exited_.load(), exitCode_.load());
    }
    StopRecording();
}

void PaneSession::OnRawDataFromThread(const char* data, size_t len) {
    {
        std::unique_lock<std::mutex> lock(outMutex_);
        // Room first: the program then waits for the window, as for a pipe, instead of the queue outgrowing it.
        if (std::this_thread::get_id() != uiThread_)
            outSpace_.wait(lock, [&] { return pendingOut_.size() < kMaxPendingOutput || closing_; });
        pendingOut_.append(data, len);
    }
#ifdef _WIN32
    if (notifyHwnd_ && !postPending_.exchange(true)) {
        PostMessageW(notifyHwnd_, WM_APP_SESSION_OUTPUT, static_cast<WPARAM>(id_), 0);
    }
#endif
}

void PaneSession::OnExitFromThread(int code) {
    exitCode_ = code;
    exited_ = true;
    if (auditStarted_ && !auditEnded_.exchange(true)) {
        LogAuditEvent("session_end", {}, true, code);
    }
#ifdef _WIN32
    if (notifyHwnd_) PostMessageW(notifyHwnd_, WM_APP_SESSION_EXIT, static_cast<WPARAM>(id_), static_cast<LPARAM>(code));
#endif
}

bool PaneSession::DrainOutput(bool isActivePane, std::string* triggerAlertOut, size_t maxBytes) {
    std::string chunk;
    {
        std::lock_guard<std::mutex> lock(outMutex_);
        if (pendingOut_.size() <= maxBytes) {
            postPending_ = false;  // the next output posts a message again
            if (pendingOut_.empty()) return false;
            chunk.swap(pendingOut_);
        } else {
            // Some stays; the window comes back for it (HasPendingOutput), so no message is posted meanwhile.
            chunk.assign(pendingOut_, 0, maxBytes);
            pendingOut_.erase(0, maxBytes);
        }
    }
    outSpace_.notify_all();

    WriteLogEvent(chunk);  // as it came
    // An update the program marked as one is shown once it is all here.
    const std::string shown = sync_.Pass(chunk, NowMs());
    if (shown.empty()) return false;
    int64_t prevEnd = term_.endLine();
    FeedOutput(shown);

    if (!isActivePane) unreadActivity_ = true;

    // Check if any newly updated lines match a notification trigger.
    if (triggerAlertOut && !triggers_.empty()) {
        int64_t from = std::max(term_.firstLine(), prevEnd - 2);
        for (int64_t ln = from; ln < term_.endLine(); ++ln) {
            bool notify = false;
            std::string problem;
            EvaluateTriggers(ln, &notify, &problem);
            if (!problem.empty()) *triggerAlertOut = problem;
            if (notify && triggerAlertOut->empty()) {
                *triggerAlertOut = WideToUtf8(U32ToWide(term_.LineText(ln)));
            }
        }
    }
    return true;
}

bool PaneSession::TakeNotification(std::string& title, std::string& body) {
    if (!notifyPending_) return false;
    notifyPending_ = false;
    title.swap(notifyTitle_);
    body.swap(notifyBody_);
    notifyTitle_.clear();
    notifyBody_.clear();
    return true;
}

void PaneSession::FeedOutput(const std::string& text) {
    // The view's offset counts from the bottom, so lines added below would move it: kept on its top line instead.
    const bool keepTop = scrollOffset_ > 0 && !term_.altScreen();
    const int64_t top = keepTop ? TopLine() : -1;
    term_.Feed(text);
    if (keepTop) KeepTop(top);
    if (auditEnabled_) {
        std::lock_guard<std::mutex> lock(outMutex_);
        auditCwd_ = term_.workingDirectory();
    }
}

int64_t PaneSession::TopLine() const {
    if (scrollOffset_ <= 0 || term_.altScreen()) return -1;
    const std::vector<ViewRow> rows = ViewRows();
    return rows.empty() ? -1 : rows.front().line;
}

void PaneSession::KeepTop(int64_t topLine) {
    if (topLine < 0 || term_.altScreen()) {
        scrollOffset_ = std::clamp(scrollOffset_, 0, MaxScroll());
        return;
    }
    if (topLine < term_.firstLine()) {  // gone from the scrollback: the oldest there is instead
        scrollOffset_ = MaxScroll();
        return;
    }
    const auto ranges = Ranges();
    const int64_t total = ViewLineCount(term_.firstLine(), term_.endLine(), ranges);
    const int64_t top = ViewIndexOf(topLine, term_.firstLine(), ranges);
    scrollOffset_ = std::clamp(static_cast<int>(total - term_.rows() - top), 0, MaxScroll());
}

bool PaneSession::FlushHeldOutput() {
    const std::string late = sync_.Expire(NowMs());
    if (late.empty()) return false;
    FeedOutput(late);
    return true;
}

void PaneSession::SendInput(const std::string& data) {
    if (!session_ || !session_->IsAlive()) return;
    scrollOffset_ = 0;

    if (currentInputLine_.empty() && auditInputLine_.empty()) {
        typingSince_ = NowMs();
        plainTyping_ = true;
        hiddenPrompt_ = AsksForSecret(WideToUtf8(U32ToWide(term_.LineText(term_.cursorLine()))));
    }
    if (data.size() > 4 || data.find('\x1b') != std::string::npos || data.find('\t') != std::string::npos) plainTyping_ = false;
    if (data.find_first_of("\r\n") != std::string::npos && TypingSecret()) {
        currentInputLine_.clear();
        auditInputLine_.clear();
        if (auditEnabled_) LogAuditEvent("command", "[REDACTED]");
        term_.NoteCommandStarted();
        session_->Write(data);
        hiddenPrompt_ = false;
        return;
    }
    if (profile_.commandHistory) {
        RecordInputCharForHistory(data);
    }
    if (auditEnabled_) {
        RecordInputForAudit(data);
    }
    // Enter at a marked prompt: how long the command takes is counted from here.
    if (data.find('\r') != std::string::npos) term_.NoteCommandStarted();

    session_->Write(data);
}

bool PaneSession::TypingSecret() const {
    if (hiddenPrompt_) return true;
    const std::string& typed = auditEnabled_ ? auditInputLine_ : currentInputLine_;
    // Given time to be echoed, its start should be on the cursor's line or, when it is long, the ones before.
    if (!plainTyping_ || typed.size() < 4 || NowMs() - typingSince_ < 700) return false;
    std::string shown;
    const int64_t at = term_.cursorLine();
    for (int64_t line = std::max(term_.firstLine(), at - 3); line <= at; ++line) shown += WideToUtf8(U32ToWide(term_.LineText(line)));
    return shown.find(typed.substr(0, 4)) == std::string::npos;
}

void PaneSession::SendSecret(std::string data) {
    if (session_ && session_->IsAlive()) {
        scrollOffset_ = 0;
        currentInputLine_.clear();  // what was typed before it isn't a command line of its own either
        auditInputLine_.clear();    // secrets never enter the audit log
        session_->Write(data);
    }
#ifdef _WIN32
    SecureZeroMemory(data.data(), data.size());
#else
    for (char& c : data) *static_cast<volatile char*>(&c) = 0;
#endif
}

void PaneSession::SendCommandLine(const std::string& cmd) {
    SendInput(cmd + "\r");
}

void PaneSession::RecordInputCharForHistory(const std::string& data) {
    for (char c : data) {
        if (c == '\r' || c == '\n') {
            if (!currentInputLine_.empty()) {
                // Intercept built-in `history` command emulation when enabled.
                if (currentInputLine_ == "history") {
                    std::string out = "\r\n";
                    for (size_t i = 0; i < cmdHistory_.size(); ++i) {
                        out += "  " + std::to_string(i + 1) + "  " + cmdHistory_[i] + "\r\n";
                    }
                    term_.Feed(out);
                }
                if (cmdHistory_.empty() || cmdHistory_.back() != currentInputLine_) {
                    cmdHistory_.push_back(currentInputLine_);
                    if (cmdHistory_.size() > 500) cmdHistory_.erase(cmdHistory_.begin());
                }
                currentInputLine_.clear();
            }
        } else if (c == 0x7F || c == 0x08) {
            if (!currentInputLine_.empty()) currentInputLine_.pop_back();
        } else if (c == 0x03 || c == 0x15) {
            currentInputLine_.clear();
        } else if (static_cast<unsigned char>(c) >= 0x20) {
            currentInputLine_ += c;
        }
    }
}

std::vector<FoldRange> PaneSession::Ranges() const {
    if (folded_.empty() || term_.altScreen()) return {};
    return FoldRanges(term_.commandMarks(), folded_, term_.firstLine(), term_.endLine());
}

int64_t PaneSession::ViewTotal() const { return ViewLineCount(term_.firstLine(), term_.endLine(), Ranges()); }

int PaneSession::MaxScroll() const { return static_cast<int>(std::max<int64_t>(0, ViewTotal() - term_.rows())); }

std::vector<ViewRow> PaneSession::ViewRows() const {
    const auto ranges = Ranges();
    const int64_t first = term_.firstLine(), end = term_.endLine();
    const int64_t total = ViewLineCount(first, end, ranges);
    const int64_t top = std::max<int64_t>(0, total - term_.rows() - scrollOffset_);
    return ViewRowsFrom(top, term_.rows(), first, end, ranges);
}

bool PaneSession::ToggleFold(int64_t promptLine) {
    // Folds of commands gone from the scrollback go too.
    for (auto it = folded_.begin(); it != folded_.end() && *it < term_.firstLine();) it = folded_.erase(it);
    // Scrolled up, the view stays on the line at its top (a fold opening there shows its first line there).
    const int64_t top = TopLine();
    if (folded_.erase(promptLine)) {
        KeepTop(top);
        return true;
    }
    for (const CommandMark& m : term_.commandMarks()) {
        if (m.promptLine != promptLine || !Foldable(m)) continue;
        folded_.insert(promptLine);
        KeepTop(top);
        return true;
    }
    return false;
}

bool PaneSession::ToggleLastFold() {
    if (term_.altScreen()) return false;
    const auto& marks = term_.commandMarks();
    for (auto it = marks.rbegin(); it != marks.rend(); ++it)
        if (Foldable(*it)) return ToggleFold(it->promptLine);
    return false;
}

bool PaneSession::FoldAll(bool fold) {
    const size_t before = folded_.size();
    const int64_t top = TopLine();
    if (!fold) {
        folded_.clear();
    } else {
        for (const CommandMark& m : term_.commandMarks())
            if (Foldable(m) && m.promptLine >= term_.firstLine()) folded_.insert(m.promptLine);
    }
    KeepTop(top);
    return folded_.size() != before;
}

void PaneSession::Resize(int cols, int rows) {
    cols = std::max(2, cols);
    rows = std::max(1, rows);
    if (cols == term_.cols() && rows == term_.rows()) return;
    const auto rangesBefore = Ranges();
    const int64_t totalBefore = ViewLineCount(term_.firstLine(), term_.endLine(), rangesBefore);
    const int oldMax = MaxScroll();
    const bool atBottom = scrollOffset_ <= 0 || scrollOffset_ >= oldMax;

    const bool widthChanged = cols != term_.cols();
    term_.Resize(cols, rows);
    if (session_) session_->Resize(cols, rows);
    WriteLogResize(cols, rows);
    if (widthChanged) {
        // The lines were re-wrapped: folds follow their prompts; a selection's columns no longer mean the same text.
        std::set<int64_t> folded;
        for (int64_t prompt : folded_) folded.insert(term_.RemapLine(prompt));
        folded_.swap(folded);
        hasSelection_ = false;
    }

    const auto rangesAfter = Ranges();
    const int64_t totalAfter = ViewLineCount(term_.firstLine(), term_.endLine(), rangesAfter);

    if (atBottom) {
        scrollOffset_ = 0;
    } else {
        scrollOffset_ = std::clamp(scrollOffset_ + static_cast<int>(totalAfter - totalBefore), 0, MaxScroll());
    }
}

void PaneSession::ScrollBy(int deltaLines) { scrollOffset_ = std::clamp(scrollOffset_ + deltaLines, 0, MaxScroll()); }

void PaneSession::ScrollToTop() { scrollOffset_ = MaxScroll(); }

void PaneSession::ScrollToAbsLine(int64_t absLine) {
    // Going to a line in folded output, such as a search match, unfolds it.
    for (const FoldRange& r : Ranges())
        if (absLine >= r.start && absLine < r.start + r.length) folded_.erase(r.prompt);
    const auto ranges = Ranges();
    const int64_t total = ViewLineCount(term_.firstLine(), term_.endLine(), ranges);
    const int64_t targetTop = ViewIndexOf(absLine, term_.firstLine(), ranges) - term_.rows() / 2;
    const int64_t offset = total - term_.rows() - targetTop;
    scrollOffset_ = std::clamp(static_cast<int>(offset), 0, MaxScroll());
}

void PaneSession::BeginSelection(int64_t absLine, int col, bool block) {
    hasSelection_ = true;
    blockSelection_ = block;
    selStartLine_ = selEndLine_ = absLine;
    selStartCol_ = selEndCol_ = col;
}

void PaneSession::UpdateSelection(int64_t absLine, int col) {
    if (!hasSelection_) return;
    selEndLine_ = absLine;
    selEndCol_ = col;
}

std::u32string PaneSession::SelectedText() const {
    if (!hasSelection_) return {};
    return term_.GetText(selStartLine_, selStartCol_, selEndLine_, selEndCol_, blockSelection_);
}

bool PaneSession::IsCellSelected(int64_t absLine, int col) const {
    if (!hasSelection_) return false;
    int64_t l0 = selStartLine_, l1 = selEndLine_;
    int c0 = selStartCol_, c1 = selEndCol_;
    if (l0 > l1 || (l0 == l1 && c0 > c1)) {
        std::swap(l0, l1);
        std::swap(c0, c1);
    }
    if (absLine < l0 || absLine > l1) return false;
    if (blockSelection_) {
        int left = std::min(c0, c1), right = std::max(c0, c1);
        return col >= left && col < right;
    }
    if (l0 == l1) return col >= c0 && col < c1;
    if (absLine == l0) return col >= c0;
    if (absLine == l1) return col < c1;
    return true;
}

void PaneSession::SetSearch(const std::u32string& query, bool caseSensitive) {
    searchQuery_ = query;
    searchCase_ = caseSensitive;
    searchMatches_ = term_.Search(query, caseSensitive);
    currentMatch_ = searchMatches_.empty() ? -1 : static_cast<int>(searchMatches_.size()) - 1;
    if (currentMatch_ >= 0) ScrollToAbsLine(searchMatches_[static_cast<size_t>(currentMatch_)].line);
}

void PaneSession::ClearSearch() {
    searchQuery_.clear();
    searchMatches_.clear();
    currentMatch_ = -1;
}

void PaneSession::NextMatch(int dir) {
    if (searchMatches_.empty()) return;
    int n = static_cast<int>(searchMatches_.size());
    currentMatch_ = (currentMatch_ + dir + n) % n;
    ScrollToAbsLine(searchMatches_[static_cast<size_t>(currentMatch_)].line);
}

void PaneSession::GoToMatch(int64_t line, int col) {
    for (size_t i = 0; i < searchMatches_.size(); ++i)
        if (searchMatches_[i].line == line && searchMatches_[i].col == col) {
            currentMatch_ = static_cast<int>(i);
            ScrollToAbsLine(line);
            return;
        }
}

std::vector<TriggerHighlight> PaneSession::EvaluateTriggers(int64_t absLine, bool* notifyOut, std::string* problem) const {
    std::vector<TriggerHighlight> out;
    if (triggers_.empty()) return out;
    // Matched in UTF-8, but drawn in cells: a byte's position isn't its column once the line has a character of more
    // than one byte (a box-drawing line, an accent) or a wide one before the match.
    std::vector<int> cellOf, cellEndOf;
    const std::string utf8 = term_.LineUtf8(absLine, cellOf, cellEndOf);
    if (utf8.empty()) return out;
    for (const auto& ct : triggers_) {
        if (!ct.valid) continue;
        try {
            std::sregex_iterator it(utf8.begin(), utf8.end(), ct.regex), end;
            for (; it != end; ++it) {
                if (ct.spec.notify && notifyOut) *notifyOut = true;
                if (ct.spec.hasColor) {
                    TriggerHighlight h;
                    const size_t start = static_cast<size_t>(it->position());
                    const size_t length = static_cast<size_t>(it->length());
                    if (length == 0 || start + length > cellOf.size()) continue;
                    h.col = cellOf[start];
                    h.length = cellEndOf[start + length - 1] - h.col;
                    h.color = ct.spec.color;
                    out.push_back(h);
                }
            }
        } catch (const std::regex_error& e) {
            // Searching gives up by throwing when a pattern such as (a+)+$ would take for ever.
            ct.valid = false;
            const std::string why = "the pattern \"" + ct.spec.pattern + "\" is too complicated for a line of output, so it is off in this session. "
                                    "Make it simpler in settings.json";
            LogError("Trigger", why + " (" + e.what() + ")");
            if (problem) *problem = why;
        }
    }
    return out;
}

std::string PaneSession::DisplayTitle() const {
    if (!term_.title().empty()) return term_.title();
    return profile_.name;
}

void PaneSession::RecordInputForAudit(const std::string& data) {
    for (char c : data) {
        if (c == '\r' || c == '\n') {
            if (!auditInputLine_.empty()) {
                LogAuditEvent("command", auditInputLine_);
                auditInputLine_.clear();
            }
        } else if (c == 0x7F || c == 0x08) {
            if (!auditInputLine_.empty()) auditInputLine_.pop_back();
        } else if (c == 0x03 || c == 0x15) {
            auditInputLine_.clear();
        } else if (static_cast<unsigned char>(c) >= 0x20) {
            auditInputLine_ += c;
        }
    }
}

void PaneSession::LogAuditEvent(const std::string& type, const std::string& detail, bool hasExit, int code) {
    if (!auditEnabled_) return;
    AuditEvent ev;
    ev.type = type;
    ev.sessionId = id_;
    ev.profile = profile_.name;
    ev.kind = profile_.kind;
    {
        std::lock_guard<std::mutex> lock(outMutex_);
        ev.cwd = !auditCwd_.empty() ? auditCwd_ : profile_.startingDirectory;
    }
    ev.elevated = isElevated() || profile_.elevated != ElevatedShell::None;
    ev.detail = detail;
    ev.hasExitCode = hasExit;
    ev.exitCode = code;
    AppendAuditEvent(logDir_, ev);
}

bool PaneSession::StartRecording(std::string* errorOut) {
    if (logStream_.is_open()) return true;
    const std::wstring file = MakeRecordingPath(logDir_, id_, profile_.name);
    std::error_code ec;
    const std::filesystem::path p(file);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    logStream_.open(p, std::ios::binary | std::ios::trunc);
    if (!logStream_.is_open()) {
        if (errorOut) *errorOut = "Couldn't open recording file.";
        return false;
    }
    logStartTick_ = static_cast<int64_t>(NowMs());
    recordingPath_ = WideToUtf8(file);
    Json header = Json::MakeObject();
    header.set("version", 2);
    header.set("width", term_.cols());
    header.set("height", term_.rows());
    header.set("timestamp", static_cast<double>(std::time(nullptr)));
    if (!profile_.name.empty()) header.set("title", profile_.name);
    logStream_ << header.Dump(0) << "\n";
    logStream_.flush();
    LogAuditEvent("recording_start", recordingPath_);
    return true;
}

void PaneSession::StopRecording() {
    if (!logStream_.is_open()) return;
    logStream_.flush();
    logStream_.close();
    const std::string closed = std::move(recordingPath_);
    recordingPath_.clear();
    if (!closed.empty()) LogAuditEvent("recording_stop", closed);
}

void PaneSession::OpenLogFile(const std::string& logDir) {
    logDir_ = logDir;
    StartRecording();
}

void PaneSession::WriteLogEvent(const std::string& data) {
    if (!logStream_.is_open() || data.empty()) return;
    const double elapsed = static_cast<double>(std::max<int64_t>(0, static_cast<int64_t>(NowMs()) - logStartTick_)) / 1000.0;
    Json ev = Json::MakeArray();
    ev.push(Json(elapsed));
    ev.push(Json("o"));
    ev.push(Json(data));
    logStream_ << ev.Dump(0) << "\n";
    logStream_.flush();
}

void PaneSession::WriteLogResize(int cols, int rows) {
    if (!logStream_.is_open()) return;
    const double elapsed = static_cast<double>(std::max<int64_t>(0, static_cast<int64_t>(NowMs()) - logStartTick_)) / 1000.0;
    Json ev = Json::MakeArray();
    ev.push(Json(elapsed));
    ev.push(Json("r"));
    ev.push(Json(std::to_string(cols) + "x" + std::to_string(rows)));
    logStream_ << ev.Dump(0) << "\n";
    logStream_.flush();
}

}  // namespace tn
