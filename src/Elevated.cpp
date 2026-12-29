#include "Elevated.h"

#ifdef _WIN32

#include <bcrypt.h>
#include <objbase.h>
#include <sddl.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>

#include "ErrorLog.h"
#include "Utf.h"

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace tn {

namespace {

// Each message is a type, a 32-bit length and that many bytes.
enum class Msg : char {
    Size = 'S',    // to the helper: columns and rows; the first one starts the shell
    Input = 'I',   // to the helper
    Ready = 'K',   // from the helper: it is elevated and the shell is running
    Output = 'O',  // from the helper
    Error = 'E',   // from the helper: why the shell could not be started
    Exit = 'X',    // from the helper: the shell's exit code
};
constexpr size_t kHeader = 5;
constexpr uint32_t kMaxMessage = 1 << 20;
constexpr DWORD kPipeBuffer = 64 * 1024;
constexpr DWORD kConnectTimeoutMs = 30000;

std::string Frame(Msg type, const void* data, size_t size) {
    std::string f(kHeader + size, '\0');
    f[0] = static_cast<char>(type);
    uint32_t n = static_cast<uint32_t>(size);
    std::memcpy(&f[1], &n, sizeof(n));
    if (size) std::memcpy(&f[kHeader], data, size);
    return f;
}

std::string SizeFrame(int cols, int rows) {
    int32_t v[2] = {cols, rows};
    return Frame(Msg::Size, v, sizeof(v));
}

struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    explicit Handle(HANDLE handle) : h(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void reset() {
        if (h) CloseHandle(h);
        h = nullptr;
    }
    explicit operator bool() const { return h != nullptr; }
};

// Full paths are used, in folders only administrators can change, so that no other program of the same name can be
// picked up instead. They come from the system rather than from environment variables, which the user can change.
// PowerShell 7 and later installed elsewhere (PwshOther) are named by a target the helper checks and finds itself (see
// ParseElevatedTarget); the .NET tool and Scoop ones are in the user's own folders, as running them as administrator
// from Explorer would be.
struct ShellInfo {
    ElevatedShell shell;
    const wchar_t* name;  // on the helper's command line
    const KNOWNFOLDERID* folder;
    const wchar_t* path;
    const wchar_t* args;
};
constexpr ShellInfo kShells[] = {
    {ElevatedShell::Cmd, L"cmd", &FOLDERID_System, L"\\cmd.exe", L""},
    {ElevatedShell::PowerShell, L"powershell", &FOLDERID_System, L"\\WindowsPowerShell\\v1.0\\powershell.exe", L" -NoLogo"},
    {ElevatedShell::PowerShellX86, L"powershell-x86", &FOLDERID_SystemX86, L"\\WindowsPowerShell\\v1.0\\powershell.exe",
     L" -NoLogo"},
    {ElevatedShell::Pwsh, L"pwsh", &FOLDERID_ProgramFiles, L"\\PowerShell\\7\\pwsh.exe", L" -NoLogo"},
    {ElevatedShell::PwshPreview, L"pwsh-preview", &FOLDERID_ProgramFiles, L"\\PowerShell\\7-preview\\pwsh.exe", L" -NoLogo"},
    {ElevatedShell::PwshOther, L"pwsh-other", nullptr, L"", L" -NoLogo"},
    {ElevatedShell::GitBash, L"gitbash", &FOLDERID_ProgramFiles, L"\\Git\\bin\\bash.exe", L" --login -i"},
};

const ShellInfo* FindShell(ElevatedShell shell) {
    for (const auto& s : kShells)
        if (s.shell == shell) return &s;
    return nullptr;
}

std::wstring KnownFolder(const KNOWNFOLDERID& id) {
    PWSTR folder = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &folder))) path = folder;
    CoTaskMemFree(folder);
    return path;
}

// Where the shell is, or "" if it can't be named. For PwshOther, `target` says which.
std::wstring ShellPath(const ShellInfo& info, const std::string& target) {
    if (info.folder) {
        const std::wstring folder = KnownFolder(*info.folder);
        return folder.empty() ? folder : folder + info.path;
    }
    std::string where, name;
    if (!ParseElevatedTarget(target, where, name)) return {};
    const std::wstring wname = Utf8ToWide(name);
    std::wstring base;
    if (where == "pf" || where == "pf86") {
        base = KnownFolder(where == "pf" ? FOLDERID_ProgramFiles : FOLDERID_ProgramFilesX86);
        return base.empty() ? base : base + L"\\PowerShell\\" + wname + L"\\pwsh.exe";
    }
    if (where == "store") {
        base = KnownFolder(FOLDERID_ProgramFiles);
        return base.empty() ? base : base + L"\\WindowsApps\\" + wname + L"\\pwsh.exe";
    }
    const std::wstring home = KnownFolder(FOLDERID_Profile);
    if (home.empty()) return {};
    if (where == "dotnet") return home + L"\\.dotnet\\tools\\pwsh.exe";
    std::wstring scoop(32768, L'\0');
    scoop.resize(GetEnvironmentVariableW(L"SCOOP", scoop.data(), static_cast<DWORD>(scoop.size())));
    // From the environment, which any program of the user's can change: only a plain folder on a drive.
    if (scoop.size() < 3 || scoop.size() >= 32768 || !iswalpha(scoop[0]) || scoop[1] != L':' || scoop[2] != L'\\' ||
        scoop.find_first_of(L"\"%\r\n") != std::wstring::npos)
        scoop = home + L"\\scoop";
    return scoop + L"\\apps\\" + wname + L"\\current\\pwsh.exe";
}

std::wstring OwnPath() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return path;
}

std::wstring ProcessPath(HANDLE process) {
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &size)) return {};
    path.resize(size);
    return path;
}

// The state a session shares with its threads, which can outlive it while a consent prompt is up.
struct Link {
    ElevatedShell shell = ElevatedShell::Cmd;
    std::string target;  // which PowerShell, for PwshOther
    HWND owner = nullptr;
    Handle closeEvent{CreateEventW(nullptr, TRUE, FALSE, nullptr)};

    std::mutex callbackMutex;  // held during callbacks, so that none is running once the session has been closed
    bool closed = false;
    bool lineStart = true;  // what was shown last ended its line
    std::function<void(const char*, size_t)> onData;
    std::function<void(int)> onExit;

    std::mutex mutex;
    std::condition_variable wake;
    bool connected = false, finished = false;
    std::string outgoing;
    int cols = 80, rows = 24;

    std::atomic<bool> alive{true}, elevated{false};
    std::atomic<int> exitCode{0};

    void Data(const char* p, size_t n) {
        std::lock_guard<std::mutex> lock(callbackMutex);
        Show(p, n);
    }
    // On a line of its own.
    void Notice(const std::string& text) {
        std::lock_guard<std::mutex> lock(callbackMutex);
        std::string s = (lineStart ? "" : "\r\n") + ("\x1b[90m[" + text + "]\x1b[0m\r\n");
        Show(s.data(), s.size());
    }
    void Show(const char* p, size_t n) {  // with callbackMutex held
        if (closed || !onData || n == 0) return;
        lineStart = p[n - 1] == '\n';
        onData(p, n);
    }
    void Finish(int code) {
        exitCode = code;
        alive = false;
        std::lock_guard<std::mutex> lock(callbackMutex);
        if (!closed && onExit) onExit(code);
    }
};

// Overlapped reads and writes that give up when the session is closed.
bool Transfer(Link& link, HANDLE pipe, void* data, DWORD size, bool write) {
    char* p = static_cast<char*>(data);
    Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    while (size > 0) {
        OVERLAPPED ov{};
        ov.hEvent = event.h;
        ResetEvent(event.h);
        BOOL ok = write ? WriteFile(pipe, p, size, nullptr, &ov) : ReadFile(pipe, p, size, nullptr, &ov);
        if (!ok && GetLastError() != ERROR_IO_PENDING) return false;
        HANDLE waits[] = {event.h, link.closeEvent.h};
        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0) CancelIoEx(pipe, &ov);
        DWORD done = 0;
        if (!GetOverlappedResult(pipe, &ov, &done, TRUE) || done == 0) return false;
        p += done;
        size -= done;
    }
    return true;
}

// Waits for the helper to open a pipe, and makes sure that it was the helper that did.
bool AwaitHelper(Link& link, HANDLE pipe, HANDLE helper) {
    Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    OVERLAPPED ov{};
    ov.hEvent = event.h;
    if (!ConnectNamedPipe(pipe, &ov)) {
        DWORD error = GetLastError();
        if (error == ERROR_IO_PENDING) {
            HANDLE waits[] = {event.h, link.closeEvent.h, helper};
            DWORD wait = WaitForMultipleObjects(3, waits, FALSE, kConnectTimeoutMs);
            if (wait != WAIT_OBJECT_0) CancelIoEx(pipe, &ov);
            DWORD unused = 0;
            if (!GetOverlappedResult(pipe, &ov, &unused, TRUE)) return false;
        } else if (error != ERROR_PIPE_CONNECTED) {
            return false;
        }
    }
    ULONG client = 0;
    return GetNamedPipeClientProcessId(pipe, &client) && client == GetProcessId(helper);
}

void WriteLoop(std::shared_ptr<Link> link, HANDLE pipe) {
    for (;;) {
        std::string batch;
        {
            std::unique_lock<std::mutex> lock(link->mutex);
            link->wake.wait(lock, [&] { return link->finished || !link->outgoing.empty(); });
            if (link->finished) return;
            batch.swap(link->outgoing);
        }
        if (!Transfer(*link, pipe, batch.data(), static_cast<DWORD>(batch.size()), true)) return;
    }
}

int RunLink(const std::shared_ptr<Link>& link) {
    unsigned char random[16];
    SECURITY_ATTRIBUTES sa{};
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (BCryptGenRandom(nullptr, random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0 ||
        !MakePipeSecurity(sa, descriptor, true)) {
        link->Notice("Could not prepare the elevated session: " + WideToUtf8(LastErrorMessage()));
        return 1;
    }
    std::wstring name = L"Termi-nous-";
    for (unsigned char c : random) {
        name += L"0123456789abcdef"[c >> 4];
        name += L"0123456789abcdef"[c & 15];
    }
    const DWORD flags = FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE;
    const DWORD mode = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS;
    const std::wstring base = L"\\\\.\\pipe\\" + name;
    Handle out(CreateNamedPipeW((base + L"-out").c_str(), PIPE_ACCESS_INBOUND | flags, mode, 1, 0, kPipeBuffer, 0, &sa));
    Handle in(CreateNamedPipeW((base + L"-in").c_str(), PIPE_ACCESS_OUTBOUND | flags, mode, 1, kPipeBuffer, 0, 0, &sa));
    std::string pipeError = (out && in) ? std::string() : WideToUtf8(LastErrorMessage());
    LocalFree(descriptor);
    if (!out || !in) {
        link->Notice("Could not prepare the elevated session: " + pipeError);
        return 1;
    }

    const std::wstring exe = OwnPath();
    const ShellInfo* shell = FindShell(link->shell);
    if (!shell) return 1;
    std::wstring args =
        L"--elevated-host " + std::wstring(shell->name) + L" " + name + L" " + std::to_wstring(GetCurrentProcessId());
    if (shell->shell == ElevatedShell::PwshOther) args += L" " + Utf8ToWide(link->target);  // checked: no spaces
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    sei.hwnd = link->owner;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    link->Notice("Waiting for administrator approval...");
    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        DWORD error = GetLastError();
        link->Notice(error == ERROR_CANCELLED ? std::string("Administrator approval was declined")
                                              : "Could not start elevated: " + WideToUtf8(LastErrorMessage(error)));
        return static_cast<int>(error);
    }
    Handle helper(sei.hProcess);
    if (!AwaitHelper(*link, out.h, helper.h) || !AwaitHelper(*link, in.h, helper.h)) {
        link->Notice("The elevated session did not connect");
        return 1;
    }

    {
        std::lock_guard<std::mutex> lock(link->mutex);
        link->connected = true;
        link->outgoing = SizeFrame(link->cols, link->rows);
    }
    std::thread writer(WriteLoop, link, in.h);

    int code = 1;
    bool exited = false;
    std::string body;
    for (;;) {
        char header[kHeader];
        if (!Transfer(*link, out.h, header, kHeader, false)) break;
        uint32_t size = 0;
        std::memcpy(&size, header + 1, sizeof(size));
        if (size > kMaxMessage) break;
        body.resize(size);
        if (size && !Transfer(*link, out.h, body.data(), size, false)) break;
        Msg type = static_cast<Msg>(header[0]);
        if (type == Msg::Ready) {
            link->elevated = true;
        } else if (type == Msg::Output) {
            link->Data(body.data(), body.size());
        } else if (type == Msg::Error) {
            link->Notice(body);
        } else if (type == Msg::Exit && size == sizeof(int32_t)) {
            int32_t v = 0;
            std::memcpy(&v, body.data(), sizeof(v));
            code = v;
            exited = true;
            break;
        }
    }
    if (!exited) link->Notice("The connection to the elevated session was lost");
    {
        std::lock_guard<std::mutex> lock(link->mutex);
        link->connected = false;
        link->finished = true;
    }
    link->wake.notify_all();
    SetEvent(link->closeEvent.h);  // Releases the writer if the helper has stopped reading.
    writer.join();
    return code;  // Closing the pipes ends the helper.
}

class ElevatedSession : public ISession {
public:
    ElevatedSession(ElevatedShell shell, const std::string& target, HWND owner,
                    std::function<void(const char*, size_t)> onData, std::function<void(int)> onExit)
        : link_(std::make_shared<Link>()) {
        link_->shell = shell;
        link_->target = target;
        link_->owner = owner;
        link_->onData = std::move(onData);
        link_->onExit = std::move(onExit);
    }
    ~ElevatedSession() override { Terminate(); }

    bool Start(int cols, int rows, std::string* errorOut) override {
        if (!link_->closeEvent) {
            if (errorOut) *errorOut = WideToUtf8(LastErrorMessage());
            return false;
        }
        link_->cols = cols;
        link_->rows = rows;
        // Detached, because a consent prompt can't be cancelled and may stay up after the session is closed.
        std::thread([link = link_]() {
            HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            int code = 1;
            std::string why;
            if (!Guarded("Running a session as administrator", [&] { code = RunLink(link); }, &why))
                link->Notice("The elevated session ended because of an unexpected error: " + why);
            link->Finish(code);
            if (SUCCEEDED(com)) CoUninitialize();
        }).detach();
        return true;
    }

    // Keys typed before the shell is there are dropped rather than run with rights the user hasn't seen granted yet.
    void Write(const std::string& data) override {
        if (!link_->elevated) return;
        for (size_t i = 0; i < data.size(); i += kMaxMessage) {
            Send(Frame(Msg::Input, data.data() + i, std::min<size_t>(kMaxMessage, data.size() - i)));
        }
    }

    void Resize(int cols, int rows) override {
        std::lock_guard<std::mutex> lock(link_->mutex);
        link_->cols = cols;
        link_->rows = rows;
        if (!link_->connected) return;
        link_->outgoing += SizeFrame(cols, rows);
        link_->wake.notify_all();
    }

    void Terminate() override {
        {
            std::lock_guard<std::mutex> lock(link_->callbackMutex);
            link_->closed = true;
            link_->onData = nullptr;
            link_->onExit = nullptr;
        }
        link_->alive = false;
        SetEvent(link_->closeEvent.h);
        {
            std::lock_guard<std::mutex> lock(link_->mutex);
            link_->finished = true;
        }
        link_->wake.notify_all();
    }

    bool IsAlive() const override { return link_->alive; }
    int ExitCode() const override { return link_->exitCode; }
    bool IsElevated() const override { return link_->alive && link_->elevated; }

private:
    void Send(const std::string& frame) {
        std::lock_guard<std::mutex> lock(link_->mutex);
        if (!link_->connected) return;
        link_->outgoing += frame;
        link_->wake.notify_all();
    }

    std::shared_ptr<Link> link_;
};

Profile ShellProfile(const ShellInfo& info, const std::string& target) {
    wchar_t dir[MAX_PATH] = L"";
    GetSystemDirectoryW(dir, MAX_PATH);
    Profile p;
    p.name = WideToUtf8(info.name);
    p.commandLine = WideToUtf8(L"\"" + ShellPath(info, target) + L"\"" + info.args);
    p.startingDirectory = WideToUtf8(dir);
    return p;
}

bool ReadExact(HANDLE pipe, void* data, DWORD size) {
    char* p = static_cast<char*>(data);
    while (size > 0) {
        DWORD n = 0;
        if (!ReadFile(pipe, p, size, &n, nullptr) || n == 0) return false;
        p += n;
        size -= n;
    }
    return true;
}

HANDLE OpenHostPipe(const std::wstring& path, DWORD access, DWORD parentId) {
    // Identification only, so that the non-elevated server can't act with this process's rights.
    HANDLE pipe = CreateFileW(path.c_str(), access, 0, nullptr, OPEN_EXISTING,
                              SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) return pipe;
    ULONG server = 0;
    if (!GetNamedPipeServerProcessId(pipe, &server) || server != parentId) {
        CloseHandle(pipe);
        return INVALID_HANDLE_VALUE;
    }
    return pipe;
}

}  // namespace

std::wstring CurrentUserSid() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) return {};
    Handle token(raw);
    DWORD size = 0;
    GetTokenInformation(token.h, TokenUser, nullptr, 0, &size);
    std::string buf(size, '\0');
    if (!GetTokenInformation(token.h, TokenUser, buf.data(), size, &size)) return {};
    LPWSTR sid = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &sid)) return {};
    const std::wstring out = sid;
    LocalFree(sid);
    return out;
}

bool MakePipeSecurity(SECURITY_ATTRIBUTES& sa, PSECURITY_DESCRIPTOR& descriptor, bool administrators) {
    const std::wstring sid = CurrentUserSid();
    if (sid.empty()) return false;
    const std::wstring sddl = L"D:P(A;;GA;;;" + sid + (administrators ? L")(A;;GA;;;BA)" : L")");
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr))
        return false;
    sa = {sizeof(sa), descriptor, FALSE};
    return true;
}

bool IsProcessElevated() {
    static const bool elevated = [] {
        HANDLE raw = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) return false;
        Handle token(raw);
        TOKEN_ELEVATION e{};
        DWORD size = 0;
        return GetTokenInformation(token.h, TokenElevation, &e, sizeof(e), &size) && e.TokenIsElevated != 0;
    }();
    return elevated;
}

bool IsElevatedShellAvailable(ElevatedShell shell, const std::string& target) {
    const ShellInfo* info = FindShell(shell);
    const std::wstring path = info ? ShellPath(*info, target) : std::wstring();
    const DWORD attributes = path.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

std::unique_ptr<ISession> CreateElevatedSession(ElevatedShell shell, const std::string& target, HWND owner,
                                                std::function<void(const char*, size_t)> onData,
                                                std::function<void(int)> onExit) {
    const ShellInfo* info = FindShell(shell);
    if (info && IsProcessElevated())
        return CreateLocalSession(ShellProfile(*info, target), std::move(onData), std::move(onExit));
    return std::make_unique<ElevatedSession>(shell, target, owner, std::move(onData), std::move(onExit));
}

int RunElevatedHost(const std::wstring& shellName, const std::wstring& pipeName, unsigned long parentId,
                    const std::wstring& targetName) {
    const ShellInfo* shell = nullptr;
    for (const auto& s : kShells)
        if (shellName == s.name) shell = &s;
    if (!shell) return 2;
    // Only PowerShell 7 and later named by a target take one, and it must be one of the known places.
    const std::string target = WideToUtf8(targetName);
    std::string where, name;
    if ((shell->shell == ElevatedShell::PwshOther) != !target.empty()) return 2;
    if (!target.empty() && !ParseElevatedTarget(target, where, name)) return 2;

    // The name has a fixed form, so nothing else can be reached through it.
    const std::wstring prefix = L"Termi-nous-";
    if (pipeName.size() != prefix.size() + 32 || pipeName.compare(0, prefix.size(), prefix) != 0 ||
        pipeName.find_first_not_of(L"0123456789abcdef", prefix.size()) != std::wstring::npos)
        return 2;

    // Only serve the program this is a copy of.
    Handle parent(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parentId));
    if (!parent || CompareStringOrdinal(ProcessPath(parent.h).c_str(), -1, OwnPath().c_str(), -1, TRUE) != CSTR_EQUAL)
        return 3;

    const std::wstring base = L"\\\\.\\pipe\\" + pipeName;
    Handle out(OpenHostPipe(base + L"-out", GENERIC_WRITE, parentId));
    if (!out) return 4;
    Handle in(OpenHostPipe(base + L"-in", GENERIC_READ, parentId));
    if (!in) return 4;

    std::mutex outMutex;
    auto send = [&](Msg type, const void* data, size_t size) {
        std::string f = Frame(type, data, size);
        std::lock_guard<std::mutex> lock(outMutex);
        DWORD n = 0;
        return WriteFile(out.h, f.data(), static_cast<DWORD>(f.size()), &n, nullptr) && n == f.size();
    };
    if (!IsProcessElevated()) {
        const char text[] = "Windows did not grant administrator rights";
        send(Msg::Error, text, sizeof(text) - 1);
        return 5;
    }

    std::unique_ptr<ISession> session;
    std::string body;
    for (;;) {
        char header[kHeader];
        if (!ReadExact(in.h, header, kHeader)) break;  // Termi-nous closed the session or has gone.
        uint32_t size = 0;
        std::memcpy(&size, header + 1, sizeof(size));
        if (size > kMaxMessage) break;
        body.resize(size);
        if (size && !ReadExact(in.h, body.data(), size)) break;

        Msg type = static_cast<Msg>(header[0]);
        if (type == Msg::Size && size == 2 * sizeof(int32_t)) {
            int32_t v[2];
            std::memcpy(v, body.data(), sizeof(v));
            int cols = std::clamp<int>(v[0], 2, 1000), rows = std::clamp<int>(v[1], 1, 1000);
            if (session) {
                session->Resize(cols, rows);
                continue;
            }
            session = CreateLocalSession(
                ShellProfile(*shell, target), [&](const char* p, size_t n) { send(Msg::Output, p, n); },
                [&](int code) {
                    int32_t c = code;
                    send(Msg::Exit, &c, sizeof(c));
                });
            std::string error;
            send(Msg::Ready, nullptr, 0);
            if (!session->Start(cols, rows, &error)) {
                send(Msg::Error, error.data(), error.size());
                break;
            }
        } else if (type == Msg::Input && session) {
            session->Write(body);
        }
    }
    if (session) session->Terminate();
    return 0;
}

}  // namespace tn

#endif  // _WIN32
