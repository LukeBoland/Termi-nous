#include "Tunnels.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#ifdef _WIN32
#include <atomic>
#include <mutex>
#include <thread>

#include "Utf.h"
#include "Win32Common.h"
#endif

namespace tn {

namespace {

bool StartsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

// The number after `marker` in `line`, or an empty string.
std::string NumberAfter(const std::string& line, const char* marker) {
    size_t at = line.find(marker);
    if (at == std::string::npos) return {};
    at += std::char_traits<char>::length(marker);
    size_t end = at;
    while (end < line.size() && std::isdigit(static_cast<unsigned char>(line[end]))) ++end;
    return line.substr(at, end - at);
}

}  // namespace

SshLogLine ClassifySshLine(const std::string& raw) {
    std::string line = raw;
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
    SshLogLine r;
    if (line.empty()) return r;
    if (StartsWith(line, "debug")) {
        // A listener for -L or -D, or the server's agreement to -R.
        if (line.find("new port-listener") != std::string::npos ||
            line.find("remote forward success for") != std::string::npos)
            r.kind = SshLogLine::Forwarding;
        return r;
    }
    if (StartsWith(line, "Authenticated to ")) {
        r.kind = SshLogLine::Authenticated;
        return r;
    }
    if (StartsWith(line, "OpenSSH") || StartsWith(line, "Warning: Permanently added") || StartsWith(line, "bind ") ||
        line == "Could not request local forwarding." || StartsWith(line, "Transferred: ") ||
        StartsWith(line, "Bytes per second"))
        return r;  // the version, or details of a message that comes before or after
    r.kind = SshLogLine::Error;
    if (line.find("Host key verification failed") != std::string::npos) {
        r.kind = SshLogLine::Fatal;
        r.message = "The host's key wasn't accepted, or has changed since it was.";
    } else if (line.find("Permission denied (") != std::string::npos) {
        r.kind = SshLogLine::Fatal;
        r.message = "The server refused the login: the password or key wasn't accepted, or the login was cancelled.";
    } else if (const std::string port = NumberAfter(line, "cannot listen to port: "); !port.empty()) {
        r.message = "Port " + port + " can't be used on this computer: another program has it, or it is reserved.";
    } else if (const std::string rport = NumberAfter(line, "remote port forwarding failed for listen port ");
               !rport.empty()) {
        r.message = "The server couldn't listen on port " + rport + ": it may be in use, or not allowed.";
    } else {
        r.message = StartsWith(line, "ssh: ") ? line.substr(5) : line;
        if (!r.message.empty()) r.message[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(r.message[0])));
    }
    return r;
}

const char* TunnelStateName(TunnelState state) {
    switch (state) {
        case TunnelState::Connecting: return "Connecting";
        case TunnelState::Open: return "Open";
        case TunnelState::Retrying: return "Retrying";
        case TunnelState::Failed: return "Failed";
        default: return "Off";
    }
}

unsigned RetryDelayMs(int failures) {
    // 2, 4, 8, 16 and 32 seconds, then once a minute.
    if (failures < 1) return 0;
    return failures >= 6 ? 60000u : 1000u << failures;
}

#ifdef _WIN32

// What a reader thread passes to the window's thread.
struct TunnelManager::Channel {
    std::mutex mutex;
    std::vector<std::string> lines;
    bool ended = false;
    std::thread reader;
};

namespace {

uint64_t Now() { return GetTickCount64(); }

std::wstring& AskPassProgram() {
    static std::wstring path;
    return path;
}

}  // namespace

void SetAskPassProgram(const std::wstring& path) { AskPassProgram() = path; }

std::wstring AskPassEnvironment(const std::string& purpose) {
    if (AskPassProgram().empty()) return {};
    const std::wstring ours[] = {
        L"SSH_ASKPASS=" + AskPassProgram(),
        L"SSH_ASKPASS_REQUIRE=force",  // even without a display, as on Windows
        L"TERMINOUS_ASKPASS=1",
        L"TERMINOUS_ASKPASS_TITLE=" + Utf8ToWide(purpose),
    };
    auto replaced = [](const wchar_t* entry) {
        for (const wchar_t* name : {L"SSH_ASKPASS=", L"SSH_ASKPASS_REQUIRE=", L"TERMINOUS_ASKPASS=", L"TERMINOUS_ASKPASS_TITLE="})
            if (_wcsnicmp(entry, name, wcslen(name)) == 0) return true;
        return false;
    };
    std::wstring block;
    if (wchar_t* env = GetEnvironmentStringsW()) {
        for (const wchar_t* p = env; *p; p += wcslen(p) + 1)
            if (!replaced(p)) block.append(p).push_back(L'\0');
        FreeEnvironmentStringsW(env);
    }
    for (const auto& entry : ours) block.append(entry).push_back(L'\0');
    block.push_back(L'\0');
    return block;
}

namespace {

// Once ssh is logged in, a forward that hasn't said it is ready after this long is taken to be.
constexpr uint64_t kOpenAfterMs = 4000;
// More than this many unread lines are dropped: only the last ones matter.
constexpr size_t kMaxLines = 200;

}  // namespace

TunnelManager::TunnelManager(std::function<void()> wake) : wake_(std::move(wake)) {}

TunnelManager::~TunnelManager() { StopAll(); }

void TunnelManager::Configure(const std::vector<Tunnel>& tunnels, const std::vector<Host>& hosts) {
    std::vector<std::unique_ptr<Entry>> next;
    for (const Tunnel& t : tunnels) {
        const Host* host = FindTunnelHost(t, hosts);
        if (!host) continue;
        auto same = std::find_if(entries_.begin(), entries_.end(), [&](const std::unique_ptr<Entry>& e) {
            return e && e->tunnel == t && e->host == *host;
        });
        if (same != entries_.end()) {
            next.push_back(std::move(*same));
            continue;
        }
        auto e = std::make_unique<Entry>();
        e->tunnel = t;
        e->host = *host;
        next.push_back(std::move(e));
    }
    for (auto& old : entries_)
        if (old) Kill(*old);
    entries_ = std::move(next);
    for (size_t i = 0; i < entries_.size(); ++i)
        if (entries_[i]->tunnel.autoStart && entries_[i]->state == TunnelState::Stopped && !entries_[i]->process &&
            entries_[i]->message.empty())
            Start(i);
}

void TunnelManager::Start(size_t i) {
    if (i >= entries_.size()) return;
    Entry& e = *entries_[i];
    Kill(e);
    e.failures = 0;
    e.message.clear();
    if (!Launch(e)) {
        e.state = TunnelState::Failed;
    }
}

void TunnelManager::Stop(size_t i) {
    if (i >= entries_.size()) return;
    Entry& e = *entries_[i];
    Kill(e);
    e.state = TunnelState::Stopped;
    e.message = "Stopped";  // so that it isn't started again automatically
}

void TunnelManager::StopAll() {
    for (size_t i = 0; i < entries_.size(); ++i) Stop(i);
}

bool TunnelManager::Launch(Entry& e) {
    e.lastError.clear();
    e.fatal = false;
    e.wasOpen = false;
    e.authenticatedAt = 0;

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &sa, 0)) {
        e.message = "Couldn't start ssh: " + WideToUtf8(LastErrorMessage());
        return false;
    }
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

    // Only these two handles are passed on, not any that other sessions are setting up at the same time.
    HANDLE inherit[] = {writeEnd, nul};
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<unsigned char> attrBuf(attrSize);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize);
    UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                              nul == INVALID_HANDLE_VALUE ? sizeof(HANDLE) : sizeof(inherit), nullptr, nullptr);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = nul == INVALID_HANDLE_VALUE ? nullptr : nul;
    si.StartupInfo.hStdOutput = writeEnd;
    si.StartupInfo.hStdError = writeEnd;
    si.lpAttributeList = attrs;

    std::wstring cmd = Utf8ToWide(TunnelCommandLine(e.tunnel, e.host));
    std::wstring env = AskPassEnvironment("Tunnel " + e.tunnel.name);
    AllowSetForegroundWindow(ASFW_ANY);  // so that a password box can come to the front
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(
        nullptr, cmd.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
        env.empty() ? nullptr : env.data(), nullptr, &si.StartupInfo, &pi);
    const DWORD error = GetLastError();
    DeleteProcThreadAttributeList(attrs);
    CloseHandle(writeEnd);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(readEnd);
        e.message = error == ERROR_FILE_NOT_FOUND
                        ? "ssh.exe wasn't found. Install the OpenSSH client from Windows' optional features."
                        : "Couldn't start ssh: " + WideToUtf8(LastErrorMessage(error));
        return false;
    }

    // A job ends ssh, and anything it starts such as a ProxyCommand, when the tunnel stops or Termi-nous exits.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        AssignProcessToJobObject(job, pi.hProcess);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    e.process = pi.hProcess;
    e.job = job;
    e.state = TunnelState::Connecting;

    auto channel = std::make_shared<Channel>();
    e.channel = channel;
    std::function<void()> wake = wake_;
    channel->reader = std::thread([channel, readEnd, wake] {
        std::string pending;
        char buf[4096];
        DWORD got = 0;
        while (ReadFile(readEnd, buf, sizeof(buf), &got, nullptr) && got > 0) {
            pending.append(buf, got);
            std::vector<std::string> lines;
            for (size_t nl; (nl = pending.find('\n')) != std::string::npos; pending.erase(0, nl + 1))
                lines.push_back(pending.substr(0, nl));
            if (lines.empty()) continue;
            {
                std::lock_guard<std::mutex> lock(channel->mutex);
                channel->lines.insert(channel->lines.end(), lines.begin(), lines.end());
                if (channel->lines.size() > kMaxLines)
                    channel->lines.erase(channel->lines.begin(),
                                         channel->lines.end() - static_cast<std::ptrdiff_t>(kMaxLines));
            }
            if (wake) wake();
        }
        CloseHandle(readEnd);
        {
            std::lock_guard<std::mutex> lock(channel->mutex);
            if (!pending.empty()) channel->lines.push_back(pending);
            channel->ended = true;
        }
        if (wake) wake();
    });
    return true;
}

void TunnelManager::Kill(Entry& e) {
    if (e.job) {
        TerminateJobObject(static_cast<HANDLE>(e.job), 1);
        CloseHandle(static_cast<HANDLE>(e.job));
        e.job = nullptr;
    }
    if (e.process) {
        TerminateProcess(static_cast<HANDLE>(e.process), 1);
        CloseHandle(static_cast<HANDLE>(e.process));
        e.process = nullptr;
    }
    if (e.channel) {
        // With ssh gone, nothing holds the pipe open, so the reader finishes.
        if (e.channel->reader.joinable()) e.channel->reader.join();
        e.channel.reset();
    }
}

std::vector<std::string> TunnelManager::Poll() {
    std::vector<std::string> news;
    const uint64_t now = Now();
    for (auto& ptr : entries_) {
        Entry& e = *ptr;
        const std::string& name = e.tunnel.name;
        if (e.channel) {
            std::vector<std::string> lines;
            bool ended = false;
            {
                std::lock_guard<std::mutex> lock(e.channel->mutex);
                lines.swap(e.channel->lines);
                ended = e.channel->ended;
            }
            for (const std::string& line : lines) {
                const SshLogLine l = ClassifySshLine(line);
                if (l.kind == SshLogLine::Authenticated && !e.authenticatedAt) {
                    e.authenticatedAt = now;
                } else if (l.kind == SshLogLine::Forwarding && e.state == TunnelState::Connecting) {
                    e.state = TunnelState::Open;
                } else if (l.kind == SshLogLine::Error || l.kind == SshLogLine::Fatal) {
                    e.lastError = l.message;
                    e.fatal = e.fatal || l.kind == SshLogLine::Fatal;
                }
            }
            if (e.state == TunnelState::Connecting && e.authenticatedAt && now - e.authenticatedAt >= kOpenAfterMs &&
                !ended)
                e.state = TunnelState::Open;
            if (e.state == TunnelState::Open && !e.wasOpen) {
                e.wasOpen = true;
                e.failures = 0;
                e.message.clear();
                news.push_back("Tunnel " + name + " is open: " + DescribeTunnel(e.tunnel));
            }
            if (ended) {
                Kill(e);
                const std::string why = e.lastError.empty() ? "The connection closed." : e.lastError;
                e.message = why;
                if (e.fatal) {
                    e.state = TunnelState::Failed;
                    news.push_back("Tunnel " + name + " stopped. " + why);
                } else {
                    ++e.failures;
                    e.state = TunnelState::Retrying;
                    e.retryAt = now + RetryDelayMs(e.failures);
                    // Only the first failure in a row is worth telling, not every retry.
                    if (e.wasOpen || e.failures == 1)
                        news.push_back("Tunnel " + name + (e.wasOpen ? " dropped" : " couldn't open") + ". " + why +
                                       " Trying again.");
                }
            }
        } else if (e.state == TunnelState::Retrying && now >= e.retryAt) {
            const int failures = e.failures;
            const std::string message = e.message;
            if (Launch(e)) {
                e.failures = failures;
                e.message = message;
            } else {
                e.state = TunnelState::Failed;
                news.push_back("Tunnel " + name + " stopped. " + e.message);
            }
        }
    }
    return news;
}

#endif  // _WIN32

}  // namespace tn
