#include "Telnet.h"
#include "ErrorLog.h"

#include <algorithm>

#ifdef _WIN32
#include "Win32Common.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <atomic>
#include <mutex>
#include <utility>
#include "Utf.h"
#pragma comment(lib, "ws2_32.lib")
#endif

namespace tn {

namespace {

constexpr unsigned char kSe = 240, kSb = 250, kWill = 251, kWont = 252, kDo = 253, kDont = 254, kIac = 255;
constexpr unsigned char kEcho = 1, kSga = 3, kType = 24, kSize = 31;
constexpr size_t kMaxSub = 512;

void Put(std::string& out, unsigned char verb, unsigned char option) {
    out += static_cast<char>(kIac);
    out += static_cast<char>(verb);
    out += static_cast<char>(option);
}

}  // namespace

std::string TelnetCodec::Receive(const char* data, size_t size, std::string& reply) {
    std::string out;
    for (size_t i = 0; i < size; ++i) {
        const unsigned char c = static_cast<unsigned char>(data[i]);
        switch (state_) {
            case State::Data:
                if (c == kIac) {
                    state_ = State::Command;
                } else {
                    // A bare carriage return is sent as CR NUL.
                    if (!(c == 0 && afterCr_)) out += static_cast<char>(c);
                    afterCr_ = c == '\r';
                }
                break;
            case State::Command:
                state_ = State::Data;
                if (c == kIac) {
                    out += static_cast<char>(c);
                } else if (c >= kWill && c <= kDont) {
                    verb_ = c;
                    state_ = State::Option;
                } else if (c == kSb) {
                    sub_.clear();
                    state_ = State::Sub;
                }
                break;  // Other commands need no action from a terminal.
            case State::Option:
                OnOption(verb_, c, reply);
                state_ = State::Data;
                break;
            case State::Sub:
                if (c == kIac) state_ = State::SubCommand;
                else if (sub_.size() < kMaxSub) sub_ += static_cast<char>(c);
                break;
            case State::SubCommand:
                if (c == kSe) {
                    OnSub(reply);
                    state_ = State::Data;
                } else {
                    if (sub_.size() < kMaxSub) sub_ += static_cast<char>(c);
                    state_ = State::Sub;
                }
                break;
        }
    }
    return out;
}

// Replies only to changes, which is what keeps the two sides from answering each other forever.
void TelnetCodec::OnOption(unsigned char verb, unsigned char option, std::string& reply) {
    if (verb == kWill || verb == kWont) {
        bool* remote = option == kEcho ? &remoteEcho_ : option == kSga ? &remoteSga_ : nullptr;
        if (!remote) {
            if (verb == kWill) Put(reply, kDont, option);
            return;
        }
        const bool on = verb == kWill;
        if (*remote == on) return;
        *remote = on;
        Put(reply, on ? kDo : kDont, option);
        return;
    }
    bool* local = option == kSga ? &localSga_ : option == kType ? &localType_ : option == kSize ? &localSize_ : nullptr;
    if (!local) {
        if (verb == kDo) Put(reply, kWont, option);
        return;
    }
    const bool on = verb == kDo;
    if (*local == on) return;
    *local = on;
    Put(reply, on ? kWill : kWont, option);
    if (on && option == kSize) reply += SizeMessage();
}

void TelnetCodec::OnSub(std::string& reply) {
    // "Send your terminal type".
    if (!localType_ || sub_.size() < 2 || static_cast<unsigned char>(sub_[0]) != kType || sub_[1] != 1) return;
    Put(reply, kSb, kType);
    reply += '\0';
    reply += "xterm-256color";
    reply += static_cast<char>(kIac);
    reply += static_cast<char>(kSe);
}

std::string TelnetCodec::Encode(const std::string& input) const {
    std::string out;
    for (size_t i = 0; i < input.size(); ++i) {
        const char c = input[i];
        if (c == '\r') {
            out += "\r\n";
            if (i + 1 < input.size() && input[i + 1] == '\n') ++i;
        } else if (static_cast<unsigned char>(c) == kIac) {
            out += c;
            out += c;
        } else {
            out += c;
        }
    }
    return out;
}

std::string TelnetCodec::Resize(int cols, int rows) {
    cols_ = cols;
    rows_ = rows;
    return localSize_ ? SizeMessage() : std::string();
}

std::string TelnetCodec::SizeMessage() const {
    std::string out;
    Put(out, kSb, kSize);
    for (int value : {cols_, rows_}) {
        const int v = std::clamp(value, 0, 65535);
        for (int byte : {v >> 8, v & 255}) {
            out += static_cast<char>(byte);
            if (byte == kIac) out += static_cast<char>(byte);
        }
    }
    out += static_cast<char>(kIac);
    out += static_cast<char>(kSe);
    return out;
}

#ifdef _WIN32

namespace {

constexpr DWORD kConnectTimeoutMs = 15000;

struct Event {
    HANDLE h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Event() = default;
    ~Event() { CloseHandle(h); }
    Event(const Event&) = delete;
    Event& operator=(const Event&) = delete;
};

struct Socket {
    SOCKET s = INVALID_SOCKET;
    Socket() = default;
    ~Socket() { reset(); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    void reset(SOCKET other = INVALID_SOCKET) {
        if (s != INVALID_SOCKET) closesocket(s);
        s = other;
    }
};

// Shared with the session's thread, which can outlive it while looking up a name.
struct Connection {
    std::string host;
    int port = 23;

    std::mutex callbackMutex;  // held during callbacks, so that none is running once the session has been closed
    bool closed = false;
    bool lineStart = true;  // what was shown last ended its line
    std::function<void(const char*, size_t)> onData;
    std::function<void(const char*, size_t)> onNotice;  // the client's own messages, if they go apart from the data
    std::function<void(int)> onExit;

    Event close, wake;
    std::mutex mutex;  // guards what follows
    TelnetCodec codec{80, 24};
    std::string outgoing;

    std::atomic<bool> alive{true}, connected{false};
    std::atomic<int> exitCode{0};

    void Data(const std::string& s) {
        std::lock_guard<std::mutex> lock(callbackMutex);
        Show(s);
    }
    // On a line of its own.
    void Notice(const std::string& text) {
        std::lock_guard<std::mutex> lock(callbackMutex);
        const std::string s = (lineStart ? "" : "\r\n") + ("\x1b[90m[" + text + "]\x1b[0m\r\n");
        if (closed) return;
        if (!onNotice) return Show(s);
        lineStart = true;
        onNotice(s.data(), s.size());
    }
    // Something that went wrong, in the error log too. Not once it was closed here.
    void Failure(const std::string& text) {
        if (WaitForSingleObject(close.h, 0) == WAIT_OBJECT_0) return;
        LogError("Telnet to " + host + ":" + std::to_string(port), text);
        Notice(text);
    }
    // What is typed, shown here when the other side doesn't echo it: like the notices, not from the other side.
    void Local(const std::string& s) {
        std::lock_guard<std::mutex> lock(callbackMutex);
        if (closed || s.empty()) return;
        if (!onNotice) return Show(s);
        lineStart = s.back() == '\n';
        onNotice(s.data(), s.size());
    }
    void Show(const std::string& s) {  // with callbackMutex held
        if (closed || !onData || s.empty()) return;
        lineStart = s.back() == '\n';
        onData(s.data(), s.size());
    }
};

std::string SocketError(int error) { return WideToUtf8(LastErrorMessage(static_cast<DWORD>(error))); }

// Waits until the socket reports one of `events`; false if the session was closed or it took too long.
bool AwaitConnect(Connection& c, SOCKET s, int& error) {
    Event ready;
    WSAEventSelect(s, ready.h, FD_CONNECT);
    HANDLE waits[] = {ready.h, c.close.h};
    if (WaitForMultipleObjects(2, waits, FALSE, kConnectTimeoutMs) != WAIT_OBJECT_0) {
        error = WSAETIMEDOUT;
        return false;
    }
    WSANETWORKEVENTS ev{};
    WSAEnumNetworkEvents(s, ready.h, &ev);
    error = ev.iErrorCode[FD_CONNECT_BIT];
    return error == 0;
}

bool Connect(Connection& c, Socket& out) {
    ADDRINFOW hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    ADDRINFOW* list = nullptr;
    int error = GetAddrInfoW(Utf8ToWide(c.host).c_str(), std::to_wstring(c.port).c_str(), &hints, &list);
    for (ADDRINFOW* a = list; a && WaitForSingleObject(c.close.h, 0) != WAIT_OBJECT_0; a = a->ai_next) {
        Socket s;
        s.reset(socket(a->ai_family, a->ai_socktype, a->ai_protocol));
        if (s.s == INVALID_SOCKET) {
            error = WSAGetLastError();
            continue;
        }
        u_long nonBlocking = 1;
        ioctlsocket(s.s, FIONBIO, &nonBlocking);
        if (connect(s.s, a->ai_addr, static_cast<int>(a->ai_addrlen)) != 0) {
            error = WSAGetLastError();
            if (error != WSAEWOULDBLOCK || !AwaitConnect(c, s.s, error)) continue;
        }
        BOOL on = TRUE;
        setsockopt(s.s, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&on), sizeof(on));
        setsockopt(s.s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
        std::swap(out.s, s.s);
        break;
    }
    if (list) FreeAddrInfoW(list);
    if (out.s != INVALID_SOCKET) return true;
    c.Failure("Could not connect to " + c.host + ": " + SocketError(error));
    return false;
}

// Moves data until either side closes the connection.
int Relay(Connection& c, SOCKET s) {
    Event network;
    WSAEventSelect(s, network.h, FD_READ | FD_WRITE | FD_CLOSE);
    std::string sending;
    char buf[8192];
    for (;;) {
        HANDLE waits[] = {c.close.h, network.h, c.wake.h};
        if (WaitForMultipleObjects(3, waits, FALSE, INFINITE) == WAIT_OBJECT_0) return 0;
        WSANETWORKEVENTS ev{};
        WSAEnumNetworkEvents(s, network.h, &ev);

        bool ended = false;
        int error = 0;
        for (;;) {
            int n = recv(s, buf, sizeof(buf), 0);
            if (n > 0) {
                std::string text;
                {
                    std::lock_guard<std::mutex> lock(c.mutex);
                    text = c.codec.Receive(buf, static_cast<size_t>(n), c.outgoing);
                }
                c.Data(text);
                if (WaitForSingleObject(c.close.h, 0) == WAIT_OBJECT_0) return 0;
                continue;
            }
            if (n == 0) ended = true;
            else if (WSAGetLastError() != WSAEWOULDBLOCK) error = WSAGetLastError();
            break;
        }
        {
            std::lock_guard<std::mutex> lock(c.mutex);
            ResetEvent(c.wake.h);
            sending += c.outgoing;
            c.outgoing.clear();
        }
        while (!sending.empty() && !ended && error == 0) {
            int n = send(s, sending.data(), static_cast<int>(std::min<size_t>(sending.size(), 1 << 16)), 0);
            if (n > 0) {
                sending.erase(0, static_cast<size_t>(n));
            } else {
                if (WSAGetLastError() != WSAEWOULDBLOCK) error = WSAGetLastError();
                break;  // FD_WRITE follows when there is room again.
            }
        }
        // It asks for answers without taking them: they would pile up until memory ran out.
        if (sending.size() > (16u << 20)) {
            c.Failure("Connection ended: " + c.host + " doesn't take what is sent to it");
            return 1;
        }
        if (error) {
            c.Failure("Connection lost: " + SocketError(error));
            return 1;
        }
        if (ended) {
            c.Notice("Connection closed by " + c.host);
            return 0;
        }
    }
}

int Talk(const std::shared_ptr<Connection>& c) {
    int code = 1;
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
        Socket s;
        c->Notice("Connecting to " + c->host + " port " + std::to_string(c->port) + " (telnet is not encrypted)");
        if (Connect(*c, s)) {
            c->connected = true;
            code = Relay(*c, s.s);
        }
        c->connected = false;
        s.reset();
        WSACleanup();
    } else {
        c->Failure("Windows' networking couldn't be started.");
    }
    return code;
}

void Run(std::shared_ptr<Connection> c) {
    int code = 1;
    std::string why;
    if (!Guarded("A telnet session", [&] { code = Talk(c); }, &why)) {
        c->connected = false;
        Guarded("Telling about an error", [&] { c->Notice("The session ended because of an unexpected error: " + why); });
    }
    c->exitCode = code;
    c->alive = false;
    std::lock_guard<std::mutex> lock(c->callbackMutex);
    if (!c->closed && c->onExit) c->onExit(code);
}

// What the connection thread is given. Its module reference is released by FreeLibraryAndExitThread, after
// everything else of the thread has been destroyed, so that the DLL can't be unloaded under it.
struct ThreadStart {
    std::shared_ptr<Connection> c;
    HMODULE module = nullptr;
};

DWORD WINAPI ThreadMain(void* param) {
    HMODULE module = nullptr;
    {
        std::unique_ptr<ThreadStart> start(static_cast<ThreadStart*>(param));
        module = start->module;
        Run(std::move(start->c));
    }
    if (module) FreeLibraryAndExitThread(module, 0);
    return 0;
}

std::string LocalEcho(const std::string& data) {
    std::string out;
    for (char ch : data) {
        if (ch == '\r') out += "\r\n";
        else if (ch == 0x7F || ch == 0x08) out += "\b \b";
        else if (ch == 0x1B) break;  // keys such as arrows are not text
        else if (static_cast<unsigned char>(ch) >= 0x20) out += ch;
    }
    return out;
}

}  // namespace

struct TelnetConnection : Connection {};

TelnetClient::TelnetClient(const std::string& host, int port, std::function<void(const char*, size_t)> onData,
                           std::function<void(int)> onExit)
    : c_(std::make_shared<TelnetConnection>()) {
    c_->host = host;
    c_->port = port;
    c_->onData = std::move(onData);
    c_->onExit = std::move(onExit);
}

TelnetClient::~TelnetClient() { Close(); }

bool TelnetClient::Start(int cols, int rows) {
    c_->codec = TelnetCodec(cols, rows);
    auto* start = new ThreadStart{c_, nullptr};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&ThreadMain), &start->module);
    HANDLE thread = CreateThread(nullptr, 0, ThreadMain, start, 0, nullptr);
    if (!thread) {
        if (start->module) FreeLibrary(start->module);
        delete start;
        c_->alive = false;
        c_->exitCode = 1;
        return false;
    }
    CloseHandle(thread);
    return true;
}

void TelnetClient::Write(const std::string& data) {
    if (!c_->connected) return;
    bool echo = false;
    {
        std::lock_guard<std::mutex> lock(c_->mutex);
        c_->outgoing += c_->codec.Encode(data);
        echo = !c_->codec.remoteEcho();
    }
    SetEvent(c_->wake.h);
    if (echo) c_->Local(LocalEcho(data));
}

void TelnetClient::SetNoticeHandler(std::function<void(const char*, size_t)> onNotice) {
    std::lock_guard<std::mutex> lock(c_->callbackMutex);
    c_->onNotice = std::move(onNotice);
}

void TelnetClient::WriteRaw(const std::string& bytes) {
    if (!c_->connected) return;
    std::string out;
    out.reserve(bytes.size() + 16);
    for (char c : bytes) {
        out += c;
        if (static_cast<unsigned char>(c) == kIac) out += c;
        else if (c == '\r') out += '\0';  // a CR on its own, as telnet sends it outside binary mode
    }
    {
        std::lock_guard<std::mutex> lock(c_->mutex);
        c_->outgoing += out;
    }
    SetEvent(c_->wake.h);
}

void TelnetClient::Resize(int cols, int rows) {
    {
        std::lock_guard<std::mutex> lock(c_->mutex);
        c_->outgoing += c_->codec.Resize(cols, rows);
    }
    SetEvent(c_->wake.h);
}

void TelnetClient::Close() {
    {
        std::lock_guard<std::mutex> lock(c_->callbackMutex);
        c_->closed = true;
        c_->onData = nullptr;
        c_->onNotice = nullptr;
        c_->onExit = nullptr;
    }
    c_->alive = false;
    SetEvent(c_->close.h);
}

bool TelnetClient::alive() const { return c_->alive; }
int TelnetClient::exitCode() const { return c_->exitCode; }

#endif  // _WIN32

}  // namespace tn
