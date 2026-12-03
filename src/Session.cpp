#include "Session.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <utility>

#include "Utf.h"

#ifdef _WIN32
#include <shlobj.h>

#include "Elevated.h"
#include "Telnet.h"
#endif

namespace tn {

#ifdef _WIN32

namespace {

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
            return false;
        }
        SetHandleInformation(inWrite_, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(outRead_, HANDLE_FLAG_INHERIT, 0);

        COORD size{static_cast<SHORT>(std::max(1, cols)), static_cast<SHORT>(std::max(1, rows))};
        HRESULT hr = CreatePseudoConsole(size, inRead, outWrite, 0, &hpc_);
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
        }

        // Build custom environment block if the profile specifies extra variables.
        std::vector<wchar_t> envBlock;
        DWORD createFlags = EXTENDED_STARTUPINFO_PRESENT;
        if (!profile_.environment.empty()) {
            LPWCH baseEnv = GetEnvironmentStringsW();
            if (baseEnv) {
                const wchar_t* p = baseEnv;
                while (*p) {
                    size_t len = wcslen(p) + 1;
                    envBlock.insert(envBlock.end(), p, p + len);
                    p += len;
                }
                FreeEnvironmentStringsW(baseEnv);
            }
            for (const auto& kv : profile_.environment) {
                std::wstring entry = Utf8ToWide(kv.first + "=" + kv.second);
                envBlock.insert(envBlock.end(), entry.begin(), entry.end());
                envBlock.push_back(L'\0');
            }
            envBlock.push_back(L'\0');
            createFlags |= CREATE_UNICODE_ENVIRONMENT;
        }

        BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, createFlags,
                                 envBlock.empty() ? nullptr : envBlock.data(),
                                 cwd.empty() ? nullptr : cwd.c_str(), &si.StartupInfo, &pi_);
        DeleteProcThreadAttributeList(si.lpAttributeList);
        if (!ok) {
            if (errorOut) *errorOut = "CreateProcessW failed (" + profile_.commandLine + "): " + WideToUtf8(LastErrorMessage());
            return false;
        }

        alive_ = true;
        startedAt_ = GetTickCount64();
        reader_ = std::thread([this]() { ReaderLoop(); });
        watcher_ = std::thread([this]() { WatchProcess(); });

        if (!profile_.startupCommand.empty()) {
            Write(profile_.startupCommand + "\r\n");
        }
        return true;
    }

    void Write(const std::string& data) override {
        if (!alive_ || inWrite_ == INVALID_HANDLE_VALUE || data.empty()) return;
        DWORD written = 0;
        WriteFile(inWrite_, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    }

    void Resize(int cols, int rows) override {
        std::lock_guard<std::mutex> lock(hpcMutex_);
        if (!hpc_) return;
        COORD size{static_cast<SHORT>(std::max(1, cols)), static_cast<SHORT>(std::max(1, rows))};
        ResizePseudoConsole(hpc_, size);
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
        // Both threads have finished, so nothing else can be using these handles.
        if (inWrite_ != INVALID_HANDLE_VALUE) { CloseHandle(inWrite_); inWrite_ = INVALID_HANDLE_VALUE; }
        if (outRead_ != INVALID_HANDLE_VALUE) { CloseHandle(outRead_); outRead_ = INVALID_HANDLE_VALUE; }
        if (pi_.hProcess) { CloseHandle(pi_.hProcess); pi_.hProcess = nullptr; }
        if (pi_.hThread) { CloseHandle(pi_.hThread); pi_.hThread = nullptr; }
    }

    bool IsAlive() const override { return alive_; }
    int ExitCode() const override { return exitCode_; }

private:
    // Closes the pseudoconsole once, whichever thread gets here first. The close itself runs outside the lock
    // because it can block until the reader has drained the remaining output.
    void ClosePty() {
        HPCON hpc = nullptr;
        {
            std::lock_guard<std::mutex> lock(hpcMutex_);
            std::swap(hpc, hpc_);
        }
        if (hpc) ClosePseudoConsole(hpc);
    }

    // ConPTY keeps the output pipe open after the shell exits, so the reader would wait forever. Closing the
    // pseudoconsole when the process ends lets the reader drain what is left, reach end-of-file and report the exit.
    void WatchProcess() {
        WaitForSingleObject(pi_.hProcess, INFINITE);
        ClosePty();
    }

    void ReaderLoop() {
        char buf[8192];
        while (!stopReading_) {
            DWORD n = 0;
            BOOL ok = ReadFile(outRead_, buf, sizeof(buf), &n, nullptr);
            if (!ok || n == 0) break;
            if (onData_) onData_(buf, n);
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
    std::atomic<bool> stopReading_{false};
    std::atomic<bool> alive_{false};
    std::atomic<int> exitCode_{0};
};

// Serial COM port session supporting configurable baud rate, data bits, parity, stop bits,
// flow control, and transmit character/line delays.
class SerialSession : public ISession {
public:
    SerialSession(const SerialSettings& settings, std::function<void(const char*, size_t)> onData,
                  std::function<void(int)> onExit)
        : cfg_(settings), onData_(std::move(onData)), onExit_(std::move(onExit)) {}

    ~SerialSession() override { Terminate(); }

    bool Start(int, int, std::string* errorOut) override {
        if (cfg_.port.empty()) {
            if (errorOut) *errorOut = "No port was chosen";
            return false;
        }
        std::wstring dev = L"\\\\.\\" + Utf8ToWide(cfg_.port);
        hComm_ = CreateFileW(dev.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hComm_ == INVALID_HANDLE_VALUE) {
            if (errorOut) *errorOut = "Failed to open " + cfg_.port + ": " + WideToUtf8(LastErrorMessage());
            return false;
        }

        DCB dcb{};
        dcb.DCBlength = sizeof(dcb);
        if (!GetCommState(hComm_, &dcb)) {
            if (errorOut) *errorOut = "GetCommState failed on " + cfg_.port;
            CloseHandle(hComm_);
            hComm_ = INVALID_HANDLE_VALUE;
            return false;
        }
        dcb.BaudRate = static_cast<DWORD>(cfg_.baudRate);
        dcb.ByteSize = static_cast<BYTE>(std::clamp(cfg_.dataBits, 5, 8));
        dcb.Parity = cfg_.parity == "odd" ? ODDPARITY
                   : cfg_.parity == "even" ? EVENPARITY
                   : cfg_.parity == "mark" ? MARKPARITY
                   : cfg_.parity == "space" ? SPACEPARITY
                                            : NOPARITY;
        dcb.StopBits = cfg_.stopBits == "1.5" ? ONE5STOPBITS : cfg_.stopBits == "2" ? TWOSTOPBITS : ONESTOPBIT;

        dcb.fOutxCtsFlow = (cfg_.flowControl == "rtscts");
        dcb.fRtsControl = (cfg_.flowControl == "rtscts") ? RTS_CONTROL_HANDSHAKE : RTS_CONTROL_ENABLE;
        dcb.fOutxDsrFlow = (cfg_.flowControl == "dtrdsr");
        dcb.fDtrControl = (cfg_.flowControl == "dtrdsr") ? DTR_CONTROL_HANDSHAKE : DTR_CONTROL_ENABLE;
        dcb.fOutX = dcb.fInX = (cfg_.flowControl == "xonxoff");

        if (!SetCommState(hComm_, &dcb)) {
            if (errorOut) *errorOut = "SetCommState failed on " + cfg_.port;
            CloseHandle(hComm_);
            hComm_ = INVALID_HANDLE_VALUE;
            return false;
        }

        COMMTIMEOUTS to{};
        to.ReadIntervalTimeout = 20;
        to.ReadTotalTimeoutMultiplier = 0;
        to.ReadTotalTimeoutConstant = 50;
        to.WriteTotalTimeoutMultiplier = 10;
        to.WriteTotalTimeoutConstant = 50;
        SetCommTimeouts(hComm_, &to);

        alive_ = true;
        // Text is sent on its own thread, since writing can wait on flow control and the delays.
        writer_.Start(
            [this](const char* p, size_t n) {
                DWORD written = 0;
                return WriteFile(hComm_, p, static_cast<DWORD>(n), &written, nullptr) != FALSE;
            },
            cfg_.charDelayMs, cfg_.lineDelayMs);
        std::string banner = "\x1b[36m[Connected to " + cfg_.port + " @ " + std::to_string(cfg_.baudRate) + " baud]\x1b[0m\r\n";
        if (onData_) onData_(banner.data(), banner.size());
        reader_ = std::thread([this]() { ReaderLoop(); });
        return true;
    }

    void Write(const std::string& data) override {
        if (!alive_ || hComm_ == INVALID_HANDLE_VALUE || data.empty()) return;
        writer_.Write(data);
        if (cfg_.localEcho && onData_) onData_(data.data(), data.size());
    }

    void Resize(int, int) override {}

    void Terminate() override {
        alive_ = false;
        writer_.Stop([](std::thread& t) { CancelSynchronousIo(t.native_handle()); });
        if (hComm_ != INVALID_HANDLE_VALUE) {
            CancelIoEx(hComm_, nullptr);
            CloseHandle(hComm_);
            hComm_ = INVALID_HANDLE_VALUE;
        }
        if (reader_.joinable()) reader_.join();
    }

    bool IsAlive() const override { return alive_; }

private:
    void ReaderLoop() {
        char buf[1024];
        while (alive_) {
            DWORD n = 0;
            BOOL ok = ReadFile(hComm_, buf, sizeof(buf), &n, nullptr);
            if (!ok) {
                if (GetLastError() == ERROR_OPERATION_ABORTED) break;
                break;
            }
            if (n > 0 && onData_) onData_(buf, n);
        }
        alive_ = false;
        if (onExit_) onExit_(0);
    }

    SerialSettings cfg_;
    std::function<void(const char*, size_t)> onData_;
    std::function<void(int)> onExit_;
    HANDLE hComm_ = INVALID_HANDLE_VALUE;
    PacedWriter writer_;
    std::thread reader_;
    std::atomic<bool> alive_{false};
};

}  // namespace

#endif  // _WIN32

PluginSessionFactory& PluginSessions() {
    static PluginSessionFactory factory;
    return factory;
}

void SetPluginSessionFactory(PluginSessionFactory factory) { PluginSessions() = std::move(factory); }

void PacedWriter::Start(Sink sink, int charDelayMs, int lineDelayMs) {
    Stop();
    sink_ = std::move(sink);
    charDelayMs_ = std::max(0, charDelayMs);
    lineDelayMs_ = std::max(0, lineDelayMs);
    stopping_ = false;
    running_ = true;
    thread_ = std::thread([this] { Run(); });
}

void PacedWriter::Write(const std::string& data) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_ || !running_) return;
        queue_ += data;
    }
    wake_.notify_all();
}

size_t PacedWriter::pending() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

void PacedWriter::Run() {
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
        wake_.wait(lock, [&] { return stopping_ || !queue_.empty(); });
        if (stopping_) break;
        std::string batch;
        if (charDelayMs_ == 0 && lineDelayMs_ == 0) {
            batch.swap(queue_);
        } else {
            batch = queue_.substr(0, 1);
            queue_.erase(0, 1);
        }
        lock.unlock();
        const bool sent = sink_(batch.data(), batch.size());
        lock.lock();
        if (!sent) break;
        int pause = charDelayMs_;
        if (batch.size() == 1 && (batch[0] == '\r' || batch[0] == '\n')) pause += lineDelayMs_;
        if (pause > 0 && wake_.wait_for(lock, std::chrono::milliseconds(pause), [&] { return stopping_; })) break;
    }
    running_ = false;
}

void PacedWriter::Stop(const std::function<void(std::thread&)>& cancel) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        queue_.clear();
    }
    wake_.notify_all();
    if (!thread_.joinable()) return;
    while (cancel && running_) {
        cancel(thread_);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    thread_.join();
}

#ifdef _WIN32
std::unique_ptr<ISession> CreateLocalSession(const Profile& profile, std::function<void(const char*, size_t)> onData,
                                             std::function<void(int)> onExit) {
    return std::make_unique<ConPtySession>(profile, std::move(onData), std::move(onExit));
}
#endif

PaneSession::PaneSession(uint64_t id, const Profile& profile, int cols, int rows, int scrollback,
                         const std::vector<Trigger>& triggers, const std::string& logDir)
    : id_(id), profile_(profile), term_(cols, rows, static_cast<size_t>(std::max(0, scrollback))) {
    term_.onResponse = [this](const std::string& resp) {
        if (session_) session_->Write(resp);
    };
    term_.onBell = [this]() { bellPending_ = true; };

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
#ifdef _WIN32
    notifyHwnd_ = notifyHwnd;
    auto onData = [this](const char* data, size_t len) { OnRawDataFromThread(data, len); };
    auto onExit = [this](int code) { OnExitFromThread(code); };

    if (profile_.elevated != ElevatedShell::None) {
        session_ = CreateElevatedSession(profile_.elevated, notifyHwnd, onData, onExit);
    } else if (profile_.type == ProfileType::Plugin) {
        if (!PluginSessions()) {
            if (errorOut) *errorOut = "Its plugin isn't loaded.";
            term_.Feed("\x1b[1;31m[Its plugin isn't loaded.]\x1b[0m\r\n");
            exited_ = true;
            return false;
        }
        session_ = PluginSessions()(profile_, onData, onExit);
    } else if (profile_.type == ProfileType::Telnet) {
        session_ = CreateTelnetSession(profile_.telnetHost, profile_.telnetPort, onData, onExit);
    } else if (profile_.type == ProfileType::Serial) {
        session_ = std::make_unique<SerialSession>(profile_.serial, onData, onExit);
    } else {
        session_ = std::make_unique<ConPtySession>(profile_, onData, onExit);
    }
    std::string err;
    if (!session_->Start(term_.cols(), term_.rows(), &err)) {
        std::string msg = "\x1b[1;31m[Session failed to start: " + err + "]\x1b[0m\r\n";
        term_.Feed(msg);
        exited_ = true;
        if (errorOut) *errorOut = err;
        return false;
    }
    return true;
#else
    (void)notifyHwnd;
    if (errorOut) *errorOut = "Unsupported platform";
    return false;
#endif
}

void PaneSession::Terminate() {
    if (session_) {
        session_->Terminate();
        session_.reset();
    }
    if (logStream_.is_open()) logStream_.close();
}

void PaneSession::OnRawDataFromThread(const char* data, size_t len) {
    {
        std::lock_guard<std::mutex> lock(outMutex_);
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
#ifdef _WIN32
    if (notifyHwnd_) PostMessageW(notifyHwnd_, WM_APP_SESSION_EXIT, static_cast<WPARAM>(id_), static_cast<LPARAM>(code));
#endif
}

bool PaneSession::DrainOutput(bool isActivePane, std::string* triggerAlertOut) {
    std::string chunk;
    {
        std::lock_guard<std::mutex> lock(outMutex_);
        postPending_ = false;
        if (pendingOut_.empty()) return false;
        chunk.swap(pendingOut_);
    }

    int64_t prevEnd = term_.endLine();
    term_.Feed(chunk);
    WriteLogEvent(chunk);

    if (!isActivePane) unreadActivity_ = true;

    // Check if any newly updated lines match a notification trigger.
    if (triggerAlertOut && !triggers_.empty()) {
        int64_t from = std::max(term_.firstLine(), prevEnd - 2);
        for (int64_t ln = from; ln < term_.endLine(); ++ln) {
            bool notify = false;
            EvaluateTriggers(ln, &notify);
            if (notify && triggerAlertOut->empty()) {
                *triggerAlertOut = WideToUtf8(U32ToWide(term_.LineText(ln)));
            }
        }
    }
    return true;
}

void PaneSession::SendInput(const std::string& data) {
    if (!session_ || !session_->IsAlive()) return;
    scrollOffset_ = 0;

    if (profile_.commandHistory) {
        RecordInputCharForHistory(data);
    }

    if (profile_.type == ProfileType::Serial && data == "\r") {
        if (profile_.serial.newline == "crlf") { session_->Write("\r\n"); return; }
        if (profile_.serial.newline == "lf") { session_->Write("\n"); return; }
    }
    session_->Write(data);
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

void PaneSession::Resize(int cols, int rows) {
    cols = std::max(2, cols);
    rows = std::max(1, rows);
    if (cols == term_.cols() && rows == term_.rows()) return;
    term_.Resize(cols, rows);
    if (session_) session_->Resize(cols, rows);
    int maxScroll = static_cast<int>(term_.screenTop() - term_.firstLine());
    scrollOffset_ = std::clamp(scrollOffset_, 0, std::max(0, maxScroll));
}

void PaneSession::ScrollBy(int deltaLines) {
    int maxScroll = static_cast<int>(term_.screenTop() - term_.firstLine());
    scrollOffset_ = std::clamp(scrollOffset_ + deltaLines, 0, std::max(0, maxScroll));
}

void PaneSession::ScrollToTop() {
    scrollOffset_ = static_cast<int>(term_.screenTop() - term_.firstLine());
}

void PaneSession::ScrollToAbsLine(int64_t absLine) {
    int64_t targetTop = absLine - term_.rows() / 2;
    int64_t offset = term_.screenTop() - targetTop;
    int maxScroll = static_cast<int>(term_.screenTop() - term_.firstLine());
    scrollOffset_ = std::clamp(static_cast<int>(offset), 0, std::max(0, maxScroll));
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

std::vector<TriggerHighlight> PaneSession::EvaluateTriggers(int64_t absLine, bool* notifyOut) const {
    std::vector<TriggerHighlight> out;
    if (triggers_.empty()) return out;
    std::string utf8 = WideToUtf8(U32ToWide(term_.LineText(absLine)));
    if (utf8.empty()) return out;
    for (const auto& ct : triggers_) {
        if (!ct.valid) continue;
        std::sregex_iterator it(utf8.begin(), utf8.end(), ct.regex), end;
        for (; it != end; ++it) {
            if (ct.spec.notify && notifyOut) *notifyOut = true;
            if (ct.spec.hasColor) {
                TriggerHighlight h;
                h.col = static_cast<int>(it->position());
                h.length = static_cast<int>(it->length());
                h.color = ct.spec.color;
                out.push_back(h);
            }
        }
    }
    return out;
}

std::string PaneSession::DisplayTitle() const {
    if (!term_.title().empty()) return term_.title();
    return profile_.name;
}

void PaneSession::OpenLogFile(const std::string& logDir) {
#ifdef _WIN32
    std::wstring dir = Utf8ToWide(logDir);
    if (dir.empty()) {
        PWSTR docs = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs))) {
            dir = std::wstring(docs) + L"\\Termi-nous Logs";
            CoTaskMemFree(docs);
        } else {
            dir = L".\\logs";
        }
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    std::time_t now = std::time(nullptr);
    char ts[64];
    std::tm tm{};
    localtime_s(&tm, &now);
    std::strftime(ts, sizeof(ts), "%Y%m%d-%H%M%S", &tm);
    std::wstring file = dir + L"\\session-" + std::to_wstring(id_) + L"-" + Utf8ToWide(ts) + L".cast";
    logStream_.open(file, std::ios::binary);
    if (logStream_.is_open()) {
        logStartTick_ = static_cast<int64_t>(GetTickCount64());
        logStream_ << "{\"version\": 2, \"width\": " << term_.cols() << ", \"height\": " << term_.rows()
                   << ", \"timestamp\": " << static_cast<long long>(now) << "}\n";
    }
#else
    (void)logDir;
#endif
}

void PaneSession::WriteLogEvent(const std::string& data) {
#ifdef _WIN32
    if (!logStream_.is_open() || data.empty()) return;
    double elapsed = static_cast<double>(static_cast<int64_t>(GetTickCount64()) - logStartTick_) / 1000.0;
    Json ev = Json::MakeArray();
    ev.push(Json(elapsed));
    ev.push(Json("o"));
    ev.push(Json(data));
    logStream_ << ev.Dump(0) << "\n";
#else
    (void)data;
    (void)logStartTick_;
#endif
}

}  // namespace tn
