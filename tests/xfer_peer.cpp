// A telnet server on loopback for the file transfer live tests: it takes one connection and sends files to it, or
// receives them, with the same protocols, or just sends some text.
//
//   xfer_peer <port> send-z|send-y|send-x <file>...    send them (sz, sb, sx)
//   xfer_peer <port> recv-z|recv-y <folder>            receive into the folder (rz, rb)
//   xfer_peer <port> text <text>                       send the text, then wait
//   xfer_peer <port> echo -                            send back what comes, for two minutes
//
// It prints how the transfer ended, and exits with 0 if it worked.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "../plugins/transfer/FileTransfer.h"

#pragma comment(lib, "ws2_32.lib")

using namespace tn;

namespace {

uint64_t Now() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Telnet's framing, as the client in Termi-nous sends it: IAC doubled, CR followed by NUL, and option commands.
class Unframe {
public:
    std::string operator()(const char* p, size_t n) {
        std::string out;
        for (size_t i = 0; i < n; ++i) {
            const unsigned char c = static_cast<unsigned char>(p[i]);
            switch (state_) {
                case 0:
                    if (c == 255) state_ = 1;
                    else if (!(c == 0 && cr_)) out += static_cast<char>(c);
                    cr_ = c == '\r';
                    break;
                case 1:
                    if (c == 255) { out += static_cast<char>(c); state_ = 0; }
                    else if (c == 250) state_ = 3;
                    else if (c >= 251) state_ = 2;
                    else state_ = 0;
                    break;
                case 2: state_ = 0; break;
                case 3: if (c == 255) state_ = 4; break;
                case 4: state_ = c == 240 ? 0 : 3; break;
            }
        }
        return out;
    }

private:
    int state_ = 0;
    bool cr_ = false;
};

std::string Frame(const std::string& s) {
    std::string out;
    for (char c : s) {
        out += c;
        if (static_cast<unsigned char>(c) == 255) out += c;
        else if (c == '\r') out += '\0';
    }
    return out;
}

bool SendAll(SOCKET s, const std::string& data) {
    size_t at = 0;
    while (at < data.size()) {
        const int n = send(s, data.data() + at, static_cast<int>(std::min<size_t>(data.size() - at, 65536)), 0);
        if (n <= 0) return false;
        at += static_cast<size_t>(n);
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::printf("usage: xfer_peer <port> <mode> <args>\n");
        return 2;
    }
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(std::atoi(argv[1])));
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(listener, 1) != 0) {
        std::printf("can't listen\n");
        return 2;
    }
    std::printf("listening\n");
    std::fflush(stdout);
    SOCKET s = accept(listener, nullptr, nullptr);
    closesocket(listener);
    const std::string mode = argv[2];
    SendAll(s, Frame("Test peer: " + mode + "\r\n"));
    if (mode == "echo") {
        Unframe unframe;
        const uint64_t until = Now() + 120000;
        while (Now() < until) {
            fd_set read;
            FD_ZERO(&read);
            FD_SET(s, &read);
            timeval tv{0, 100000};
            if (select(0, &read, nullptr, nullptr, &tv) <= 0) continue;
            char buf[4096];
            const int n = recv(s, buf, sizeof(buf), 0);
            if (n <= 0) break;
            const std::string data = unframe(buf, static_cast<size_t>(n));
            if (!data.empty() && !SendAll(s, Frame(data))) break;
        }
        closesocket(s);
        return 0;
    }
    if (mode == "text") {
        std::this_thread::sleep_for(std::chrono::seconds(6));
        SendAll(s, Frame(argv[3]));
        std::this_thread::sleep_for(std::chrono::seconds(120));
        closesocket(s);
        return 0;
    }
    std::unique_ptr<xfer::Transfer> t;
    const xfer::Protocol p = mode.back() == 'z' ? xfer::Protocol::ZModem : mode.back() == 'y' ? xfer::Protocol::YModem
                                                                                               : xfer::Protocol::XModem1K;
    if (mode.rfind("send", 0) == 0) {
        std::vector<std::filesystem::path> files;
        for (int i = 3; i < argc; ++i) files.emplace_back(argv[i]);
        t = xfer::MakeSender(p, files);
    } else {
        xfer::ReceiveOptions o;
        o.folder = argv[3];
        t = xfer::MakeReceiver(p, o);
    }
    Unframe unframe;
    t->Start(Now());
    const uint64_t give_up = Now() + 120000;
    while (!t->status().finished && Now() < give_up) {
        const std::string out = t->TakeOutgoing();
        if (!out.empty() && !SendAll(s, Frame(out))) break;
        fd_set read;
        FD_ZERO(&read);
        FD_SET(s, &read);
        timeval tv{0, 50000};
        if (select(0, &read, nullptr, nullptr, &tv) > 0) {
            char buf[65536];
            const int n = recv(s, buf, sizeof(buf), 0);
            if (n <= 0) break;
            const std::string data = unframe(buf, static_cast<size_t>(n));
            if (!data.empty()) t->Received(data.data(), data.size(), Now());
        }
        t->Tick(Now());
    }
    SendAll(s, Frame(t->TakeOutgoing()));
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    std::printf("%s: %s\n", t->status().ok ? "ok" : "failed", t->status().message.c_str());
    closesocket(s);
    return t->status().ok ? 0 : 1;
}
