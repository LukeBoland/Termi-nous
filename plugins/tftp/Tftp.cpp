#include "Tftp.h"
#include "ErrorLog.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cwctype>
#include <iterator>

#include "FileNames.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)  // stop a closed port's ICMP reply ending the transfer
#endif

#include <atomic>
#include <chrono>
#include <ctime>
#include <fstream>
#include <mutex>
#include <thread>

#pragma comment(lib, "ws2_32.lib")
#endif

namespace tn {

namespace tftp {

namespace {

void PutU16(std::string& s, uint16_t v) {
    s.push_back(static_cast<char>(v >> 8));
    s.push_back(static_cast<char>(v & 0xFF));
}

uint16_t GetU16(const char* p) {
    return static_cast<uint16_t>((static_cast<uint8_t>(p[0]) << 8) | static_cast<uint8_t>(p[1]));
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A whole decimal number, or false.
bool Number(const std::string& s, uint64_t& out) {
    if (s.empty() || s.size() > 19) return false;
    out = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        out = out * 10 + static_cast<uint64_t>(c - '0');
    }
    return true;
}

}  // namespace

bool ParseRequest(const char* data, size_t size, Request& out) {
    if (size < 4) return false;
    const uint16_t op = GetU16(data);
    if (op != kRrq && op != kWrq) return false;
    // Then strings, each ending in a NUL: the file, the mode, and pairs of option names and values.
    std::vector<std::string> fields;
    size_t start = 2;
    for (size_t i = 2; i < size; ++i) {
        if (data[i] != '\0') continue;
        fields.emplace_back(data + start, i - start);
        start = i + 1;
    }
    if (fields.size() < 2 || fields[0].empty()) return false;
    out = Request{};
    out.op = static_cast<Opcode>(op);
    out.file = fields[0];
    out.mode = Lower(fields[1]);
    for (size_t i = 2; i + 1 < fields.size(); i += 2) out.options.push_back({Lower(fields[i]), fields[i + 1]});
    return true;
}

std::string MakeRequest(const Request& r) {
    std::string s;
    PutU16(s, r.op);
    s += r.file;
    s.push_back('\0');
    s += r.mode;
    s.push_back('\0');
    for (const auto& [name, value] : r.options) {
        s += name;
        s.push_back('\0');
        s += value;
        s.push_back('\0');
    }
    return s;
}

std::string MakeData(uint16_t block, const char* data, size_t size) {
    std::string s;
    PutU16(s, kData);
    PutU16(s, block);
    s.append(data, size);
    return s;
}

std::string MakeAck(uint16_t block) {
    std::string s;
    PutU16(s, kAck);
    PutU16(s, block);
    return s;
}

std::string MakeError(uint16_t code, const std::string& message) {
    std::string s;
    PutU16(s, kError);
    PutU16(s, code);
    s += message;
    s.push_back('\0');
    return s;
}

std::string MakeOack(const std::vector<std::pair<std::string, std::string>>& options) {
    std::string s;
    PutU16(s, kOack);
    for (const auto& [name, value] : options) {
        s += name;
        s.push_back('\0');
        s += value;
        s.push_back('\0');
    }
    return s;
}

uint16_t OpcodeOf(const char* data, size_t size) { return size >= 2 ? GetU16(data) : 0; }
uint16_t Block(const char* data, size_t size) { return size >= 4 ? GetU16(data + 2) : 0; }

std::string ErrorMessage(const char* data, size_t size) {
    if (size < 4) return {};
    std::string text(data + 4, size - 4);
    const size_t nul = text.find('\0');
    if (nul != std::string::npos) text.resize(nul);
    return text;
}

Agreed Negotiate(const Request& r, uint64_t fileSize) {
    Agreed a;
    for (const auto& [name, value] : r.options) {
        uint64_t v = 0;
        if (!Number(value, v)) continue;
        if (name == "blksize" && v >= 8) {
            a.blockSize = static_cast<uint32_t>(std::min<uint64_t>(v, 65464));
            a.reply.push_back({name, std::to_string(a.blockSize)});
        } else if (name == "timeout" && v >= 1 && v <= 255) {
            a.timeoutSeconds = static_cast<uint32_t>(v);
            a.reply.push_back({name, value});
        } else if (name == "tsize") {
            a.sizeKnown = true;
            a.size = r.op == kRrq ? fileSize : v;
            a.reply.push_back({name, std::to_string(a.size)});
        } else if (name == "windowsize" && v >= 1 && v <= 65535) {
            a.window = static_cast<uint32_t>(std::min<uint64_t>(v, 64));  // more gains little, and floods slow devices
            a.reply.push_back({name, std::to_string(a.window)});
        }
    }
    return a;
}

bool ResolvePath(const std::filesystem::path& root, const std::string& requested, std::filesystem::path& out,
                 std::string& why) {
    std::string name = requested;
    std::replace(name.begin(), name.end(), '\\', '/');
    std::vector<std::string> parts;
    for (size_t start = 0; start <= name.size();) {
        size_t slash = name.find('/', start);
        if (slash == std::string::npos) slash = name.size();
        if (slash > start) parts.push_back(name.substr(start, slash - start));
        start = slash + 1;
    }
    if (parts.empty()) {
        why = "No file name was given.";
        return false;
    }
    std::filesystem::path path = root;
    for (const std::string& part : parts) {
        if (part == "." || part == "..") {
            why = "Only files in the TFTP folder can be used.";
            return false;
        }
        // Drive letters ("c:"), streams ("file:hidden"), devices ("con") and the like.
        if (WindowsFileName(part) != part) {
            why = "\"" + part + "\" isn't a name Windows can use.";
            return false;
        }
        // A name that isn't UTF-8 can't be turned into one, and is refused rather than let throw.
        try {
            path /= std::filesystem::path(std::u8string(part.begin(), part.end()));
        } catch (const std::exception&) {
            why = "The file name isn't text Windows can use (it must be UTF-8).";
            return false;
        }
    }
    // Links inside the folder mustn't lead out of it.
    std::error_code ec, rootError;
    const std::filesystem::path realRoot = std::filesystem::weakly_canonical(root, rootError);
    const std::filesystem::path real = std::filesystem::weakly_canonical(path, ec);
    auto key = [](const std::filesystem::path& p) {
        std::wstring s = p.wstring();
        for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
        if (!s.empty() && s.back() != L'\\' && s.back() != L'/') s.push_back(std::filesystem::path::preferred_separator);
        return s;
    };
    if (ec || rootError || key(real).rfind(key(realRoot), 0) != 0) {
        why = "Only files in the TFTP folder can be used.";
        return false;
    }
    out = path;
    return true;
}

std::string ToNetascii(const std::string& text) {
    std::string out;
    out.reserve(text.size() + text.size() / 16);
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
            out += "\r\n";  // already a Windows line end
            ++i;
        } else if (c == '\r') {
            out += std::string("\r\0", 2);
        } else if (c == '\n') {
            out += "\r\n";
        } else {
            out += c;
        }
    }
    return out;
}

std::string FromNetascii(const std::string& wire) {
    // Lines keep their CR LF, which is how Windows ends them; a CR NUL is a lone CR.
    std::string out;
    out.reserve(wire.size());
    for (size_t i = 0; i < wire.size(); ++i) {
        out += wire[i];
        if (wire[i] == '\r' && i + 1 < wire.size() && wire[i + 1] == '\0') ++i;
    }
    return out;
}

std::wstring FirewallRuleName(int port) { return L"Termi-nous TFTP server (UDP " + std::to_wstring(port) + L")"; }

std::wstring FirewallAddArguments(int port, const std::wstring& program) {
    return L"advfirewall firewall add rule name=\"" + FirewallRuleName(port) +
           L"\" dir=in action=allow protocol=UDP localport=" + std::to_wstring(port) +
           L" profile=private,domain enable=yes program=\"" + program + L"\"";
}

std::wstring FirewallDeleteArguments(const std::wstring& ruleName) {
    return L"advfirewall firewall delete rule name=\"" + ruleName + L"\"";
}

}  // namespace tftp

#ifdef _WIN32

namespace {

std::string PeerName(const sockaddr_in& a) {
    char ip[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &a.sin_addr, ip, sizeof(ip));
    return std::string(ip) + ":" + std::to_string(ntohs(a.sin_port));
}

constexpr size_t kMaxTransfers = 200;    // kept in the list
constexpr int kMaxActive = 64;           // at once
constexpr uint64_t kLeaveFree = 256ull << 20, kCheckRoomEvery = 16ull << 20;  // uploads don't fill the disk
constexpr uint64_t kMaxNetascii = 64ull << 20;  // text transfers are held in memory

}  // namespace

struct TftpServer::Impl {
    std::function<void()> wake;
    mutable std::mutex mutex;
    std::vector<TftpTransfer> transfers;
    uint64_t nextId = 1;
    TftpSettings settings;
    int port = 0;
    SOCKET listener = INVALID_SOCKET;
    std::thread listenThread;
    struct Worker {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> finished;
    };
    std::vector<Worker> workers;
    std::atomic<bool> stopping{false};
    std::atomic<int> active{0};
    bool running = false;
    bool wsa = false;

    void Listen();
    void Abandon(const tftp::Request& r, const sockaddr_in& peer, const std::string& why);
    void Serve(tftp::Request request, sockaddr_in peer);

    uint64_t Add(const TftpTransfer& t) {
        std::lock_guard<std::mutex> lock(mutex);
        TftpTransfer copy = t;
        copy.id = nextId++;
        transfers.push_back(copy);
        if (transfers.size() > kMaxTransfers) {
            // Let go of the oldest finished ones.
            auto it = std::find_if(transfers.begin(), transfers.end(),
                                   [](const TftpTransfer& x) { return x.state != TftpTransfer::Running; });
            if (it != transfers.end()) transfers.erase(it);
        }
        return copy.id;
    }
    template <typename F>
    void Change(uint64_t id, F change) {
        std::lock_guard<std::mutex> lock(mutex);
        for (auto& t : transfers)
            if (t.id == id) change(t);
    }
};

TftpServer::TftpServer(std::function<void()> wake) : impl_(std::make_unique<Impl>()) {
    impl_->wake = std::move(wake);
    WSADATA data;
    impl_->wsa = WSAStartup(MAKEWORD(2, 2), &data) == 0;
}

TftpServer::~TftpServer() {
    Stop();
    if (impl_->wsa) WSACleanup();
}

bool TftpServer::running() const { return impl_->running; }
int TftpServer::port() const { return impl_->port; }
const TftpSettings& TftpServer::settings() const { return impl_->settings; }

std::vector<TftpTransfer> TftpServer::Transfers() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->transfers;
}

void TftpServer::ClearFinished() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto& t = impl_->transfers;
    t.erase(std::remove_if(t.begin(), t.end(), [](const TftpTransfer& x) { return x.state != TftpTransfer::Running; }),
            t.end());
}

bool TftpServer::Start(const TftpSettings& settings, std::string& error) {
    Stop();
    Impl& m = *impl_;
    std::error_code ec;
    if (settings.folder.empty() || !std::filesystem::is_directory(settings.folder, ec)) {
        error = "The folder to serve doesn't exist. Choose one that does.";
        return false;
    }
    if (settings.port < 0 || settings.port > 65535) {
        error = "The port must be between 1 and 65535.";
        return false;
    }
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(static_cast<u_short>(settings.port));
    if (inet_pton(AF_INET, settings.address.c_str(), &at.sin_addr) != 1) {
        error = settings.address + " isn't an IPv4 address.";
        return false;
    }
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        error = "Couldn't make a network socket.";
        return false;
    }
    // Only this program may listen on the port while it does.
    BOOL exclusive = TRUE;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
    if (bind(s, reinterpret_cast<sockaddr*>(&at), sizeof(at)) != 0) {
        const int err = WSAGetLastError();
        closesocket(s);
        const std::string port = std::to_string(settings.port);
        if (err == WSAEADDRINUSE || err == WSAEACCES)
            error = "Port " + port + " is already in use, probably by another TFTP server. Stop that one, or use "
                    "another port.";
        else if (err == WSAEADDRNOTAVAIL)
            error = "This computer doesn't have the address " + settings.address + ".";
        else
            error = "Couldn't listen on port " + port + " (error " + std::to_string(err) + ").";
        return false;
    }
    sockaddr_in bound{};
    int len = sizeof(bound);
    getsockname(s, reinterpret_cast<sockaddr*>(&bound), &len);
    m.listener = s;
    m.port = ntohs(bound.sin_port);
    m.settings = settings;
    m.stopping = false;
    m.running = true;
    m.listenThread = std::thread([&m] {
        while (!m.stopping && !Guarded("The TFTP server", [&m] { m.Listen(); })) Sleep(200);  // it goes on listening
    });
    if (m.wake) m.wake();
    return true;
}

void TftpServer::Stop() {
    Impl& m = *impl_;
    if (!m.running) return;
    m.stopping = true;
    if (m.listenThread.joinable()) m.listenThread.join();  // it sees `stopping` within a fifth of a second
    closesocket(m.listener);
    m.listener = INVALID_SOCKET;
    for (auto& w : m.workers)
        if (w.thread.joinable()) w.thread.join();  // each checks `stopping` several times a second
    m.workers.clear();
    m.running = false;
    {
        std::lock_guard<std::mutex> lock(m.mutex);
        for (auto& t : m.transfers) {
            if (t.state != TftpTransfer::Running) continue;
            t.state = TftpTransfer::Failed;
            t.message = "The server was stopped.";
        }
    }
    if (m.wake) m.wake();
}

void TftpServer::Impl::Listen() {
    std::vector<char> buf(4096);
    for (;;) {
        // Waits a fifth of a second at a time, so that Stop can join this thread before closing the socket: closed
        // under it, the socket's value could be another's by the time a reply is sent on it.
        fd_set ready;
        FD_ZERO(&ready);
        FD_SET(listener, &ready);
        timeval wait{0, 200000};
        const int waited = select(0, &ready, nullptr, nullptr, &wait);
        if (stopping) return;
        if (waited == 0) continue;
        if (waited == SOCKET_ERROR) {
            LogError("The TFTP server", "waiting for requests failed (error " + std::to_string(WSAGetLastError()) + ")");
            Sleep(200);
            continue;
        }
        sockaddr_in peer{};
        int peerLen = sizeof(peer);
        const int n = recvfrom(listener, buf.data(), static_cast<int>(buf.size()), 0, reinterpret_cast<sockaddr*>(&peer),
                               &peerLen);
        if (stopping) return;
        if (n == SOCKET_ERROR) {
            const int error = WSAGetLastError();
            // An earlier reply's port was closed, or a packet too big to be a request. One bad packet, or the network
            // going away for a moment, doesn't end the server.
            if (error == WSAECONNRESET || error == WSAEMSGSIZE) continue;
            LogError("The TFTP server", "receiving a request failed (error " + std::to_string(error) + ")");
            Sleep(200);
            continue;
        }
        tftp::Request request;
        if (!tftp::ParseRequest(buf.data(), static_cast<size_t>(n), request)) {
            const std::string e = tftp::MakeError(tftp::kIllegalOperation, "Expected a read or write request");
            sendto(listener, e.data(), static_cast<int>(e.size()), 0, reinterpret_cast<sockaddr*>(&peer), peerLen);
            continue;
        }
        // Let go of the threads of finished transfers.
        workers.erase(std::remove_if(workers.begin(), workers.end(),
                                     [](Worker& w) {
                                         if (!*w.finished) return false;
                                         w.thread.join();
                                         return true;
                                     }),
                      workers.end());
        if (active >= kMaxActive) {
            const std::string e = tftp::MakeError(tftp::kUndefined, "Too many transfers at once; try again soon");
            sendto(listener, e.data(), static_cast<int>(e.size()), 0, reinterpret_cast<sockaddr*>(&peer), peerLen);
            continue;
        }
        auto finished = std::make_shared<std::atomic<bool>>(false);
        ++active;
        workers.push_back({std::thread([this, request, peer, finished] {
                               std::string why;
                               if (!Guarded("A TFTP transfer", [&] { Serve(request, peer); }, &why)) Abandon(request, peer, why);
                               --active;
                               *finished = true;
                           }),
                           finished});
    }
}

// One that an unexpected error ended isn't left as under way.
void TftpServer::Impl::Abandon(const tftp::Request& r, const sockaddr_in& peer, const std::string& why) {
    Guarded("Ending a TFTP transfer", [&] {
        const std::string name = PeerName(peer);
        std::lock_guard<std::mutex> lock(mutex);
        for (auto& t : transfers) {
            if (t.state != TftpTransfer::Running || t.peer != name || t.file != r.file) continue;
            t.state = TftpTransfer::Failed;
            t.message = "An unexpected error: " + why;
        }
    });
    if (wake) wake();
}

void TftpServer::Impl::Serve(tftp::Request r, sockaddr_in peer) {
    TftpTransfer record;
    record.peer = PeerName(peer);
    record.file = r.file;
    record.upload = r.op == tftp::kWrq;
    record.started = static_cast<int64_t>(std::time(nullptr));
    const uint64_t id = Add(record);
    if (wake) wake();

    // Each transfer has its own port, as TFTP asks, on the address the server listens on.
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    inet_pton(AF_INET, settings.address.c_str(), &local.sin_addr);
    BOOL off = FALSE;
    DWORD ignored = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &off, sizeof(off), nullptr, 0, &ignored, nullptr, nullptr);
    const bool ready = s != INVALID_SOCKET && bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local)) == 0 &&
                       connect(s, reinterpret_cast<sockaddr*>(&peer), sizeof(peer)) == 0;  // only from the device

    auto ticks = [] { return std::chrono::steady_clock::now(); };
    auto lastWake = ticks(), moved = ticks();
    auto progress = [&](uint64_t done, uint64_t total) {
        moved = ticks();
        Change(id, [&](TftpTransfer& t) {
            t.done = done;
            if (total) t.total = total;
        });
        if (wake && ticks() - lastWake > std::chrono::milliseconds(200)) {
            lastWake = ticks();
            wake();
        }
    };
    auto finish = [&](bool ok, const std::string& message) {
        Change(id, [&](TftpTransfer& t) {
            t.state = ok ? TftpTransfer::Done : TftpTransfer::Failed;
            t.message = message;
        });
        if (s != INVALID_SOCKET) closesocket(s);
        if (wake) wake();
    };
    auto send = [&](const std::string& packet) { ::send(s, packet.data(), static_cast<int>(packet.size()), 0); };
    auto fail = [&](uint16_t code, const std::string& message) {
        send(tftp::MakeError(code, message));
        finish(false, message);
    };
    // Waits for a packet from the device: its size, 0 if `ms` pass, or -1 if the server is stopping. Once nothing has
    // moved for as long as every try would take, it is 0 at once: packets that say nothing new mustn't keep a transfer.
    std::vector<char> in(65536 + 4);
    auto receive = [&](int ms) -> int {
        if (ticks() - moved > std::chrono::milliseconds(ms) * (kRetries + 1)) return 0;
        const auto until = ticks() + std::chrono::milliseconds(ms);
        while (!stopping) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - ticks()).count();
            if (left <= 0) return 0;
            fd_set read;
            FD_ZERO(&read);
            FD_SET(s, &read);
            timeval tv{0, static_cast<long>(std::min<long long>(left, 200)) * 1000};
            if (select(0, &read, nullptr, nullptr, &tv) <= 0) continue;
            const int n = recv(s, in.data(), static_cast<int>(in.size()), 0);
            if (n > 0) return n;
        }
        return -1;
    };
    if (!ready) return finish(false, "Couldn't open a port for the transfer.");
    if (r.mode != "octet" && r.mode != "netascii") return fail(tftp::kIllegalOperation, "Only octet and netascii modes are supported");
    const bool text = r.mode == "netascii";

    std::filesystem::path path;
    std::string why;
    if (!tftp::ResolvePath(settings.folder, r.file, path, why)) return fail(tftp::kAccessViolation, why);
    std::error_code ec;

    if (r.op == tftp::kRrq) {
        // Sending a file to the device.
        if (!std::filesystem::is_regular_file(path, ec)) return fail(tftp::kNotFound, "File not found");
        std::ifstream file(path, std::ios::binary);
        if (!file) return fail(tftp::kAccessViolation, "The file can't be read");
        uint64_t size = std::filesystem::file_size(path, ec);
        std::string converted;
        if (text) {
            if (size > kMaxNetascii) return fail(tftp::kIllegalOperation, "Too big to send as netascii; use octet");
            converted = tftp::ToNetascii(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
            size = converted.size();
        }
        const tftp::Agreed a = tftp::Negotiate(r, size);
        const int wait = static_cast<int>(a.timeoutSeconds) * 1000;
        progress(0, size);
        if (!a.reply.empty()) {
            // The client acknowledges the options with block 0.
            const std::string oack = tftp::MakeOack(a.reply);
            for (int tries = 0;; ++tries) {
                if (tries > kRetries) return finish(false, "The device stopped answering.");
                send(oack);
                const int n = receive(wait);
                if (n < 0) return finish(false, "The server was stopped.");
                if (n == 0) continue;
                if (tftp::OpcodeOf(in.data(), static_cast<size_t>(n)) == tftp::kError)
                    return finish(false, "The device refused: " + tftp::ErrorMessage(in.data(), static_cast<size_t>(n)));
                if (tftp::OpcodeOf(in.data(), static_cast<size_t>(n)) == tftp::kAck && tftp::Block(in.data(), static_cast<size_t>(n)) == 0)
                    break;
            }
        }
        const uint64_t block = a.blockSize, blocks = size / block + 1;  // the last is short, perhaps empty
        std::string chunk(block, '\0');
        auto dataFor = [&](uint64_t k) {
            const uint64_t offset = (k - 1) * block;
            const size_t len = static_cast<size_t>(offset >= size ? 0 : std::min<uint64_t>(block, size - offset));
            if (text) return tftp::MakeData(static_cast<uint16_t>(k), converted.data() + offset, len);
            file.clear();
            file.seekg(static_cast<std::streamoff>(offset));
            file.read(chunk.data(), static_cast<std::streamsize>(len));
            return tftp::MakeData(static_cast<uint16_t>(k), chunk.data(), static_cast<size_t>(file.gcount()));
        };
        uint64_t acked = 0;
        int tries = 0;
        while (acked < blocks) {
            const uint64_t last = std::min<uint64_t>(acked + a.window, blocks);
            for (uint64_t k = acked + 1; k <= last; ++k) send(dataFor(k));
            for (;;) {
                const int n = receive(wait);
                if (n < 0) return finish(false, "The server was stopped.");
                if (n == 0) {
                    if (++tries > kRetries) return finish(false, "The device stopped answering.");
                    break;  // send the window again
                }
                const uint16_t op = tftp::OpcodeOf(in.data(), static_cast<size_t>(n));
                if (op == tftp::kError)
                    return finish(false, "The device stopped it: " + tftp::ErrorMessage(in.data(), static_cast<size_t>(n)));
                if (op != tftp::kAck) continue;
                const uint16_t got = tftp::Block(in.data(), static_cast<size_t>(n));
                // Which block of this window that is: block numbers wrap round at 65536.
                uint64_t k = last;
                while (k > acked && static_cast<uint16_t>(k) != got) --k;
                if (k == acked) continue;  // an old acknowledgement
                acked = k;
                tries = 0;
                progress(std::min<uint64_t>(acked * block, size), size);
                break;
            }
        }
        return finish(true, {});
    }

    // Receiving a file from the device.
    if (!settings.allowUploads) return fail(tftp::kAccessViolation, "Uploads to this server are turned off");
    if (std::filesystem::exists(path, ec)) {
        if (!settings.allowOverwrite) return fail(tftp::kFileExists, "File already exists");
        if (!std::filesystem::is_regular_file(path, ec)) return fail(tftp::kAccessViolation, "That isn't a file");
    }
    if (!std::filesystem::is_directory(path.parent_path(), ec)) return fail(tftp::kNotFound, "No such folder");
    // Written next to it, and only put in its place once complete.
    std::filesystem::path part = path;
    part += L".tftp-" + std::to_wstring(id);
    std::ofstream file(part, std::ios::binary | std::ios::trunc);
    if (!file) return fail(tftp::kAccessViolation, "The file can't be written");
    auto abandon = [&](const std::string& message) {
        file.close();
        std::filesystem::remove(part, ec);
        finish(false, message);
    };
    const tftp::Agreed a = tftp::Negotiate(r, 0);
    const int wait = static_cast<int>(a.timeoutSeconds) * 1000;
    progress(0, a.sizeKnown ? a.size : 0);
    std::string received;  // netascii, converted at the end
    std::string reply = a.reply.empty() ? tftp::MakeAck(0) : tftp::MakeOack(a.reply);
    send(reply);
    uint64_t expected = 1, bytes = 0;
    uint32_t sinceAck = 0;
    int tries = 0;
    for (;;) {
        const int n = receive(wait);
        if (n < 0) return abandon("The server was stopped.");
        if (n == 0) {
            if (++tries > kRetries) return abandon("The device stopped sending.");
            send(reply);
            continue;
        }
        const uint16_t op = tftp::OpcodeOf(in.data(), static_cast<size_t>(n));
        if (op == tftp::kError)
            return abandon("The device stopped it: " + tftp::ErrorMessage(in.data(), static_cast<size_t>(n)));
        if (op != tftp::kData || n < 4) continue;
        if (tftp::Block(in.data(), static_cast<size_t>(n)) != static_cast<uint16_t>(expected)) {
            // Out of order or sent again: say what has arrived, so that it goes on from there.
            reply = tftp::MakeAck(static_cast<uint16_t>(expected - 1));
            send(reply);
            sinceAck = 0;
            continue;
        }
        const size_t len = static_cast<size_t>(n) - 4;
        if (len > a.blockSize) {
            send(tftp::MakeError(tftp::kIllegalOperation, "The block is bigger than agreed"));
            return abandon("The device sent a block bigger than agreed.");
        }
        if (bytes / kCheckRoomEvery != (bytes + len) / kCheckRoomEvery || bytes == 0) {
            const auto space = std::filesystem::space(path.parent_path(), ec);
            if (!ec && space.available < kLeaveFree) {
                send(tftp::MakeError(tftp::kDiskFull, "The disk is nearly full"));
                return abandon("The disk is nearly full.");
            }
        }
        if (text) {
            if (received.size() + len > kMaxNetascii) {
                send(tftp::MakeError(tftp::kDiskFull, "Too big to receive as netascii; use octet"));
                return abandon("Too big to receive as netascii.");
            }
            received.append(in.data() + 4, len);
        } else {
            file.write(in.data() + 4, static_cast<std::streamsize>(len));
            if (!file) {
                send(tftp::MakeError(tftp::kDiskFull, "Disk full or the file can't be written"));
                return abandon("The file couldn't be written; the disk may be full.");
            }
        }
        bytes += len;
        tries = 0;
        progress(bytes, a.sizeKnown ? a.size : 0);
        const bool last = len < a.blockSize;
        if (last || ++sinceAck >= a.window) {
            reply = tftp::MakeAck(static_cast<uint16_t>(expected));
            send(reply);
            sinceAck = 0;
        }
        ++expected;
        if (last) break;
    }
    if (text) {
        const std::string kept = tftp::FromNetascii(received);
        file.write(kept.data(), static_cast<std::streamsize>(kept.size()));
    }
    file.close();
    if (!file) return abandon("The file couldn't be written; the disk may be full.");
    // Another device may have sent a file of that name meanwhile.
    if (!MoveFileExW(part.c_str(), path.c_str(), settings.allowOverwrite ? MOVEFILE_REPLACE_EXISTING : 0)) {
        ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        return abandon("The file couldn't be put in place: " + ec.message());
    }
    Change(id, [](TftpTransfer& t) { t.state = TftpTransfer::Done; });
    if (wake) wake();
    // The last acknowledgement may be lost: answer the last block again if it comes back, for a little while.
    for (int n; (n = receive(std::min(wait, 2000))) > 0;)
        if (tftp::OpcodeOf(in.data(), static_cast<size_t>(n)) == tftp::kData) send(reply);
    closesocket(s);
}

#endif  // _WIN32

}  // namespace tn
