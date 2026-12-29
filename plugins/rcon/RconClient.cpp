#include "RconClient.h"
#include "Utf.h"
#include "ErrorLog.h"
#include "Win32Common.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <cstdio>

#pragma comment(lib, "ws2_32.lib")

namespace tn::rcon {

namespace {

std::string NormalizeCrlf(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 16);
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '\n' && (i == 0 || in[i - 1] != '\r')) out.push_back('\r');
        out.push_back(in[i]);
    }
    return out;
}

constexpr int kConnectSeconds = 10;  // for each of the host's addresses
constexpr int kSignInSeconds = 15;

// connect() with a time limit, given up early when the pane is closed. The socket is blocking again afterwards.
// `error` gets Windows' reason if it can't.
bool ConnectWithin(SOCKET s, const sockaddr* addr, int len, int seconds, const std::atomic<bool>& stopping, int& error) {
    u_long nonBlocking = 1;
    error = WSAETIMEDOUT;
    if (ioctlsocket(s, FIONBIO, &nonBlocking) != 0) return false;
    bool ok = connect(s, addr, len) == 0;
    if (!ok && WSAGetLastError() != WSAEWOULDBLOCK) {
        error = WSAGetLastError();
    } else if (!ok) {
        for (int slice = 0; slice < seconds * 4 && !stopping; ++slice) {
            fd_set writable, failed;
            FD_ZERO(&writable);
            FD_ZERO(&failed);
            FD_SET(s, &writable);
            FD_SET(s, &failed);
            timeval tv{0, 250000};
            const int n = select(0, nullptr, &writable, &failed, &tv);
            if (n < 0 || FD_ISSET(s, &failed)) {
                int size = sizeof(error);
                getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size);
                break;
            }
            if (n > 0 && FD_ISSET(s, &writable)) {
                ok = true;
                break;
            }
        }
    }
    nonBlocking = 0;
    ioctlsocket(s, FIONBIO, &nonBlocking);
    return ok && !stopping;
}

std::string StripBrackets(const std::string& h) {
    if (h.size() >= 2 && h.front() == '[' && h.back() == ']') return h.substr(1, h.size() - 2);
    return h;
}

}  // namespace

RconClient::RconClient(RconServer server, std::string password, OnOutput onOutput, OnExit onExit)
    : server_(std::move(server)),
      password_(std::move(password)),
      onOutput_(std::move(onOutput)),
      onExit_(std::move(onExit)) {}

RconClient::~RconClient() { Close(); }

void RconClient::Start() {
    thread_ = std::thread([this] {
        std::string why;
        if (Guarded("An RCON session", [&] { Run(); }, &why) || stopping_) return;
        CloseSocket();
        Guarded("Telling about an error", [&] { EmitError("The session ended because of an unexpected error: " + why); });
        if (onExit_) onExit_(1);
    });
}

void RconClient::CloseSocket() {
    std::lock_guard<std::mutex> lock(sendLock_);
    if (sock_ != static_cast<uintptr_t>(INVALID_SOCKET)) {
        SOCKET s = static_cast<SOCKET>(sock_);
        sock_ = static_cast<uintptr_t>(INVALID_SOCKET);
        shutdown(s, SD_BOTH);
        closesocket(s);
    }
}

void RconClient::Disconnect() {
    std::lock_guard<std::mutex> lock(sendLock_);
    if (sock_ == static_cast<uintptr_t>(INVALID_SOCKET)) return;
    shutdown(static_cast<SOCKET>(sock_), SD_BOTH);
    CancelIoEx(reinterpret_cast<HANDLE>(sock_), nullptr);
}

void RconClient::Close() {
    stopping_ = true;
    Disconnect();
    if (thread_.joinable()) thread_.join();
    if (!password_.empty()) {
        SecureZeroMemory(password_.data(), password_.size());
        password_.clear();
    }
}

void RconClient::Emit(const std::string& text) {
    if (!stopping_ && onOutput_ && !text.empty()) onOutput_(text.data(), text.size());
}

void RconClient::EmitError(const std::string& text) {
    if (stopping_) return;  // closed here meanwhile: not an error
    LogError("RCON to " + server_.name + " (" + server_.host + ":" + std::to_string(server_.port) + ")", text);
    Emit("\x1b[91m" + text + "\x1b[0m\r\n");
}

void RconClient::EmitPrompt() {
    Emit("\x1b[1;32mrcon(" + server_.name + ")>\x1b[0m ");
}

bool RconClient::SendRaw(const std::string& bytes) {
    std::lock_guard<std::mutex> lock(sendLock_);
    if (sock_ == static_cast<uintptr_t>(INVALID_SOCKET)) return false;
    SOCKET s = static_cast<SOCKET>(sock_);
    size_t sent = 0;
    while (sent < bytes.size()) {
        const int n = send(s, bytes.data() + sent, static_cast<int>(bytes.size() - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

void RconClient::SendCommand(const std::string& cmd) {
    if (!authed_) return;
    if (cmd == "exit" || cmd == "quit") {
        Emit("Closing RCON session.\r\n");
        Disconnect();
        return;
    }
    const int32_t id = nextId_.fetch_add(1);
    const std::string pkt = EncodePacket(id, kExecCommand, cmd);
    if (!SendRaw(pkt)) {
        EmitError("Failed to send command (connection closed).");
    }
}

void RconClient::Write(const char* data, size_t size) {
    if (!data || size == 0 || stopping_ || !authed_) return;
    std::lock_guard<std::mutex> lock(lineLock_);
    for (size_t i = 0; i < size; ++i) {
        const char ch = data[i];
        // Handle arrow-key escape sequences for command history (Up: ESC [ A, Down: ESC [ B).
        // Other keys' sequences (Home, Delete, F5, Ctrl+Left...) are read to their end and dropped, so none of their
        // bytes lands in the command line.
        if (!escBuf_.empty()) {
            escBuf_.push_back(ch);
            if (escBuf_.size() == 2) {
                if (ch != '[' && ch != 'O') escBuf_.clear();
                continue;
            }
            const bool finalByte = ch >= 0x40 && ch <= 0x7E;
            const bool ss3 = escBuf_[1] == 'O';
            if (!finalByte && !ss3) {
                if (escBuf_.size() > 32) escBuf_.clear();
                continue;
            }
            {
                const char dir = escBuf_.size() == 3 ? escBuf_[2] : 0;
                escBuf_.clear();
                if ((dir == 'A' || dir == 'B') && !history_.empty()) {
                    const int n = static_cast<int>(history_.size());
                    if (dir == 'A') historyPos_ = (historyPos_ < 0) ? n - 1 : std::max(0, historyPos_ - 1);
                    else historyPos_ = (historyPos_ < 0 || historyPos_ + 1 >= n) ? -1 : historyPos_ + 1;
                    // Erase current line on screen and replace with history item.
                    std::string clearSeq = "\r\x1b[2K";
                    Emit(clearSeq);
                    EmitPrompt();
                    line_ = historyPos_ >= 0 ? history_[static_cast<size_t>(historyPos_)] : std::string();
                    Emit(line_);
                }
            }
            continue;
        }
        if (ch == '\x1b') {
            escBuf_ = "\x1b";
            continue;
        }
        if (ch == '\r' || ch == '\n') {
            Emit("\r\n");
            const std::string cmd = line_;
            line_.clear();
            historyPos_ = -1;
            if (!cmd.empty()) {
                if (history_.empty() || history_.back() != cmd) history_.push_back(cmd);
                if (history_.size() > 200) history_.erase(history_.begin());
                SendCommand(cmd);
            } else {
                EmitPrompt();
            }
            // Swallow LF immediately following CR.
            if (ch == '\r' && i + 1 < size && data[i + 1] == '\n') ++i;
            continue;
        }
        if (ch == '\x03') {  // Ctrl+C: clear current line
            line_.clear();
            historyPos_ = -1;
            Emit("^C\r\n");
            EmitPrompt();
            continue;
        }
        if (ch == '\x04') {  // Ctrl+D: disconnect
            Emit("\r\nClosing RCON session.\r\n");
            Disconnect();
            return;
        }
        if (ch == '\x7f' || ch == '\b') {  // Backspace
            if (!line_.empty()) {
                line_.pop_back();
                Emit("\b \b");
            }
            continue;
        }
        if (static_cast<unsigned char>(ch) >= 0x20) {
            line_.push_back(ch);
            Emit(std::string(1, ch));
        }
    }
}

void RconClient::Run() {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        EmitError("Windows' networking couldn't be started.");
        if (!stopping_ && onExit_) onExit_(1);
        return;
    }

    Emit("Connecting to RCON " + server_.host + ":" + std::to_string(server_.port) + "...\r\n");
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* list = nullptr;
    const std::string host = StripBrackets(server_.host);
    const std::string portStr = std::to_string(server_.port);
    const int rc = getaddrinfo(host.c_str(), portStr.c_str(), &hints, &list);
    if (rc != 0 || !list) {
        EmitError("Could not resolve host \"" + server_.host + "\". Check its spelling, and this computer's connection.");
        WSACleanup();
        if (!stopping_ && onExit_) onExit_(1);
        return;
    }

    SOCKET s = INVALID_SOCKET;
    int error = 0;
    for (addrinfo* a = list; a && !stopping_; a = a->ai_next) {
        s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        if (ConnectWithin(s, a->ai_addr, static_cast<int>(a->ai_addrlen), kConnectSeconds, stopping_, error)) break;
        closesocket(s);
        s = INVALID_SOCKET;
    }
    freeaddrinfo(list);

    if (s == INVALID_SOCKET || stopping_) {
        if (s != INVALID_SOCKET) closesocket(s);
        EmitError("Could not connect to " + server_.host + ":" + portStr + ": " +
                  WideToUtf8(LastErrorMessage(static_cast<DWORD>(error))));
        WSACleanup();
        if (!stopping_ && onExit_) onExit_(1);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(sendLock_);
        sock_ = static_cast<uintptr_t>(s);
    }

    // Authenticate (id = 1, type = SERVERDATA_AUTH).
    std::string authPkt = EncodePacket(1, kAuth, password_);
    if (!password_.empty()) {
        SecureZeroMemory(password_.data(), password_.size());
        password_.clear();
    }
    const bool sent = SendRaw(authPkt);
    SecureZeroMemory(authPkt.data(), authPkt.size());
    if (!sent) {
        EmitError("Failed to send RCON authentication: the server closed the connection.");
        CloseSocket();
        WSACleanup();
        if (!stopping_ && onExit_) onExit_(1);
        return;
    }

    // A server that takes the connection but never answers the sign-in would leave the pane waiting for good.
    DWORD signInLimit = kSignInSeconds * 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&signInLimit), sizeof(signInLimit));

    PacketDecoder decoder;
    char buf[4096];
    int exitCode = 0;
    bool refused = false;
    while (!stopping_ && !refused) {
        const int n = recv(s, buf, sizeof(buf), 0);
        if (n < 0 && !authed_ && !stopping_ && WSAGetLastError() == WSAETIMEDOUT) {
            EmitError("The server didn't answer the sign-in within " + std::to_string(kSignInSeconds) +
                      " seconds. Check that the port is the RCON port.");
            exitCode = 1;
            break;
        }
        if (n <= 0) break;
        std::vector<Packet> packets;
        if (!decoder.Feed(buf, static_cast<size_t>(n), packets)) {
            EmitError(decoder.error());
            exitCode = 1;
            break;
        }
        for (const Packet& p : packets) {
            if (!authed_) {
                if (p.id == -1) {
                    EmitError("RCON authentication failed (wrong password).");
                    exitCode = 1;
                    refused = true;
                    break;
                }
                // Some servers send an empty RESPONSE_VALUE (0) before AUTH_RESPONSE (2), which answers our id, 1.
                if (p.type != kAuthResponse || p.id != 1) continue;
                authed_ = true;
                DWORD noLimit = 0;  // a command's answer may take as long as it takes
                setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&noLimit), sizeof(noLimit));
                Emit("\x1b[92mAuthenticated to " + server_.name + ".\x1b[0m Type commands or 'quit' to close.\r\n");
                EmitPrompt();
            } else {
                if (!p.body.empty()) {
                    const std::string rendered = server_.colorCodes ? TranslateGameColors(p.body) : p.body;
                    std::string out = NormalizeCrlf(rendered);
                    if (!out.empty() && out.back() != '\n') out += "\r\n";
                    Emit(out);
                }
                EmitPrompt();
            }
        }
    }

    CloseSocket();
    WSACleanup();
    if (!stopping_) {
        Emit("\r\nDisconnected.\r\n");
        if (onExit_) onExit_(exitCode);
    }
}

}  // namespace tn::rcon
