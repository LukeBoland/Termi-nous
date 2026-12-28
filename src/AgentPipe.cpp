#include "AgentPipe.h"

#ifdef _WIN32

#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

#include "AgentAccess.h"
#include "Elevated.h"
#include "ErrorLog.h"
#include "Utf.h"
#include "Win32Common.h"

namespace tn::agent {

namespace {

constexpr DWORD kTransferMs = 10 * 1000;  // for a request to arrive, and an answer to be taken
constexpr DWORD kBuffer = 64 * 1024;

struct Handle {
    HANDLE h = nullptr;
    explicit Handle(HANDLE handle) : h(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {}
    ~Handle() {
        if (h) CloseHandle(h);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

// Waits for an overlapped operation that was started; gives up at `deadline` (GetTickCount64) or when `stop` is set.
bool Finish(HANDLE pipe, OVERLAPPED& ov, HANDLE stop, ULONGLONG deadline, DWORD& done) {
    const ULONGLONG now = GetTickCount64();
    const DWORD wait = deadline == 0 ? INFINITE : deadline > now ? static_cast<DWORD>(deadline - now) : 0;
    HANDLE waits[] = {ov.hEvent, stop};
    if (WaitForMultipleObjects(stop ? 2 : 1, waits, FALSE, wait) != WAIT_OBJECT_0) CancelIoEx(pipe, &ov);
    return GetOverlappedResult(pipe, &ov, &done, TRUE) != FALSE;
}

bool Transfer(HANDLE pipe, void* data, size_t size, bool write, HANDLE stop, ULONGLONG deadline) {
    Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event.h) return false;
    char* p = static_cast<char*>(data);
    while (size > 0) {
        OVERLAPPED ov{};
        ov.hEvent = event.h;
        const DWORD part = static_cast<DWORD>(size < kBuffer ? size : kBuffer);
        const BOOL ok = write ? WriteFile(pipe, p, part, nullptr, &ov) : ReadFile(pipe, p, part, nullptr, &ov);
        if (!ok && GetLastError() != ERROR_IO_PENDING) return false;
        DWORD done = 0;
        if (!Finish(pipe, ov, stop, deadline, done) || done == 0) return false;
        p += done;
        size -= done;
    }
    return true;
}

bool SendText(HANDLE pipe, const std::string& text, HANDLE stop, ULONGLONG deadline) {
    const uint32_t size = static_cast<uint32_t>(text.size());
    std::string all(sizeof(size), '\0');
    std::memcpy(all.data(), &size, sizeof(size));
    all += text;
    return Transfer(pipe, all.data(), all.size(), true, stop, deadline);
}

bool ReceiveText(HANDLE pipe, std::string& text, size_t most, HANDLE stop, ULONGLONG deadline) {
    uint32_t size = 0;
    if (!Transfer(pipe, &size, sizeof(size), false, stop, deadline) || size > most) return false;
    text.assign(size, '\0');
    return Transfer(pipe, text.data(), size, false, stop, deadline);
}

HANDLE MakePipe(const std::wstring& name, bool first) {
    SECURITY_ATTRIBUTES sa{};
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!MakePipeSecurity(sa, descriptor, false)) return INVALID_HANDLE_VALUE;
    HANDLE pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
                                   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, PipeServer::kAtOnce,
                                   kBuffer, kBuffer, 0, &sa);
    const DWORD error = GetLastError();
    LocalFree(descriptor);
    SetLastError(error);
    return pipe;
}

}  // namespace

std::wstring PipeName() {
    const std::wstring sid = CurrentUserSid();
    DWORD session = 0;
    if (sid.empty() || !ProcessIdToSessionId(GetCurrentProcessId(), &session)) return {};
    return L"\\\\.\\pipe\\Termi-nous-agent-" + std::to_wstring(session) + L"-" + sid;
}

struct PipeServer::State {
    Answer answer;
    Handle stop{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::vector<std::unique_ptr<Handle>> pipes;
    std::vector<std::thread> threads;

    void Serve(HANDLE pipe) {
        Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        while (event.h && WaitForSingleObject(stop.h, 0) == WAIT_TIMEOUT) {
            OVERLAPPED ov{};
            ov.hEvent = event.h;
            bool connected = ConnectNamedPipe(pipe, &ov) != FALSE;
            if (!connected) {
                const DWORD error = GetLastError();
                DWORD unused = 0;
                connected = error == ERROR_PIPE_CONNECTED || (error == ERROR_IO_PENDING && Finish(pipe, ov, stop.h, 0, unused));
                if (!connected && error != ERROR_IO_PENDING) WaitForSingleObject(stop.h, 100);  // not round and round
            }
            std::string text;
            const auto there = [pipe] { return PeekNamedPipe(pipe, nullptr, 0, nullptr, nullptr, nullptr) != FALSE; };
            if (connected && ReceiveText(pipe, text, kMaxRequest, stop.h, GetTickCount64() + kTransferMs) &&
                SendText(pipe, answer(text, there), stop.h, GetTickCount64() + kTransferMs)) {
                // Until the other end has read it all and closed: disconnecting throws away what hasn't been read.
                char extra = 0;
                Transfer(pipe, &extra, 1, false, stop.h, GetTickCount64() + kTransferMs);
            }
            DisconnectNamedPipe(pipe);
        }
    }
};

PipeServer::PipeServer(Answer answer) : state_(std::make_unique<State>()) {
    state_->answer = std::move(answer);
}

PipeServer::~PipeServer() { Stop(); }

bool PipeServer::Start(const std::wstring& name, std::string& error) {
    if (name.empty() || !state_->stop.h) {
        error = "Windows couldn't say which user this is";
        return false;
    }
    for (int i = 0; i < kAtOnce; ++i) {
        // The first fails if there is a pipe by that name already: it could be another program's, listening in.
        auto pipe = std::make_unique<Handle>(MakePipe(name, i == 0));
        if (!pipe->h) {
            error = WideToUtf8(LastErrorMessage());
            state_->pipes.clear();
            return false;
        }
        state_->pipes.push_back(std::move(pipe));
    }
    for (const auto& pipe : state_->pipes)
        state_->threads.emplace_back([state = state_.get(), h = pipe->h] { Guarded("Serving AI agents", [&] { state->Serve(h); }); });
    return true;
}

void PipeServer::Stop() {
    SetEvent(state_->stop.h);
    for (std::thread& t : state_->threads) t.join();
    state_->threads.clear();
    state_->pipes.clear();
}

bool PipeServer::Stopping() const { return !Pause(0); }

bool PipeServer::Pause(unsigned long milliseconds) const { return WaitForSingleObject(state_->stop.h, milliseconds) == WAIT_TIMEOUT; }

bool PipeCall(const std::wstring& name, const std::wstring& program, const std::string& request, std::string& answer, std::string& error) {
    HANDLE raw = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 20; ++i) {
        // Identification only, so that whatever is at the other end can't act as this program.
        raw = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                          FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (raw != INVALID_HANDLE_VALUE || GetLastError() != ERROR_PIPE_BUSY) break;
        WaitNamedPipeW(name.c_str(), 500);
    }
    Handle pipe(raw);
    if (!pipe.h) {
        const DWORD code = GetLastError();
        error = code == ERROR_FILE_NOT_FOUND ? "off" : code == ERROR_PIPE_BUSY ? "busy" : WideToUtf8(LastErrorMessage(code));
        return false;
    }
    if (!program.empty()) {
        ULONG id = 0;
        std::wstring path(32768, L'\0');
        DWORD size = static_cast<DWORD>(path.size());
        Handle server(GetNamedPipeServerProcessId(pipe.h, &id) ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id) : nullptr);
        if (!server.h || !QueryFullProcessImageNameW(server.h, 0, path.data(), &size)) size = 0;
        path.resize(size);
        if (CompareStringOrdinal(path.c_str(), -1, program.c_str(), -1, TRUE) != CSTR_EQUAL) {
            error = "The program that answers isn't the Termi-nous next to this one: " + (path.empty() ? std::string("Windows won't say which it is") : WideToUtf8(path));
            return false;
        }
    }
    // The longest wait, a question to the user on top, and a little.
    const ULONGLONG most = static_cast<ULONGLONG>(kMaxWaitMs) * kMaxOps;
    if (!SendText(pipe.h, request, nullptr, GetTickCount64() + kTransferMs) ||
        !ReceiveText(pipe.h, answer, kMaxAnswer + 64 * 1024, nullptr, GetTickCount64() + most)) {
        error = "Termi-nous closed the connection: it was closed, or agent access was turned off";
        return false;
    }
    return true;
}

}  // namespace tn::agent

#endif  // _WIN32
