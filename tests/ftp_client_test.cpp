// Tests of the FTP plugin's client against a real server (tests\ftp_test_server.py, run by tests\ftp_client_test.py):
// logging in, the certificate check, listing, uploads and downloads of files and folders, renaming, deleting,
// cancelling and stopping a transfer, and carrying on afterwards.
//
//   ftp_client_test PORT tls|plain SERVER_ROOT WORK_FOLDER
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "FtpClient.h"

using namespace tn::ftp;
namespace fs = std::filesystem;

static int g_failures = 0, g_checks = 0;

static void Check(bool ok, const std::string& what, std::string problem = std::string()) {
    ++g_checks;
    if (!ok) ++g_failures;
    std::printf("%s %s%s\n", ok ? "ok    " : "FAILED", what.c_str(), ok || problem.empty() ? "" : (" (" + problem + ")").c_str());
    std::fflush(stdout);
}

// Each check's error starts empty, so that one left from before isn't shown.
#define CHECK_E(cond, what) do { error.clear(); const bool ok_ = (cond); Check(ok_, what, error); } while (0)

static std::string ReadAll(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

static void WriteAll(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(data.data(), static_cast<std::streamsize>(data.size()));
}

static std::string RandomBytes(size_t n, unsigned seed) {
    std::mt19937 gen(seed);
    std::string s(n, '\0');
    for (char& c : s) c = static_cast<char>(gen());
    return s;
}

static const Entry* Find(const std::vector<Entry>& entries, const std::string& name) {
    for (const Entry& e : entries)
        if (e.name == name) return &e;
    return nullptr;
}

int main(int argc, char** argv) {
    if (argc != 5) {
        std::printf("usage: ftp_client_test PORT tls|plain SERVER_ROOT WORK_FOLDER\n");
        return 2;
    }
    const bool tls = std::string(argv[2]) == "tls";
    const fs::path root = argv[3], work = argv[4];
    const std::string mode = tls ? "TLS: " : "plain: ";
    Site site;
    site.name = "test";
    site.host = "127.0.0.1";
    site.port = std::atoi(argv[1]);
    site.user = "tester";
    site.security = tls ? Security::kExplicitTls : Security::kNone;
    std::string error;

    // The files the server starts with.
    const std::string big = RandomBytes(5 * 1024 * 1024 + 123, 1);
    WriteAll(root / "big.bin", big);
    WriteAll(root / "hello.txt", "hello\r\n");
    WriteAll(root / "folder with space" / "inner.txt", "inner");

    Client client;
    if (tls) {
        // A server without TLS that says so and closes the connection, so that QUIT finds it gone.
        WSADATA wsa;
        Check(WSAStartup(MAKEWORD(2, 2), &wsa) == 0, mode + "networking started");
        const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int size = sizeof(at);
        const bool up = bind(listener, reinterpret_cast<sockaddr*>(&at), size) == 0 && listen(listener, 1) == 0 &&
                        getsockname(listener, reinterpret_cast<sockaddr*>(&at), &size) == 0;
        Check(up, mode + "a server without TLS started");
        std::thread refuses([listener] {
            const SOCKET s = accept(listener, nullptr, nullptr);
            char buf[64];
            send(s, "220 ready\r\n", 11, 0);
            recv(s, buf, sizeof(buf), 0);
            send(s, "500 no\r\n", 8, 0);
            closesocket(s);
        });
        Site none = site;
        none.port = ntohs(at.sin_port);
        CHECK_E(!client.Connect(none, "tn-ftp-pass", error) && error.find("doesn't offer TLS") != std::string::npos,
                mode + "a server that refuses TLS and hangs up: said, and no crash");
        refuses.join();
        // A server whose first reply has no end: given up, not kept until memory runs out.
        std::thread endless([listener] {
            const SOCKET s = accept(listener, nullptr, nullptr);
            std::string lines = "220-hello\r\n";
            while (lines.size() < 60000) lines += "220-and more\r\n";
            for (int i = 0; i < 2000 && send(s, lines.data(), static_cast<int>(lines.size()), 0) > 0; ++i) {
            }
            closesocket(s);
        });
        CHECK_E(!client.Connect(none, "tn-ftp-pass", error) && error.find("too long") != std::string::npos,
                mode + "a server whose reply never ends: given up");
        endless.join();
        closesocket(listener);
        // A certificate Windows doesn't trust (made for the test), then trusted by its fingerprint.
        CHECK_E(!client.Connect(site, "tn-ftp-pass", error) && client.failure() == Failure::kUntrustedCertificate &&
                  client.fingerprint().size() == 95, mode + "an untrusted certificate stops it, with its fingerprint");
        site.certificate = client.fingerprint();
    }
    CHECK_E(!client.Connect(site, "wrong", error) && client.failure() == Failure::kLogin, mode + "a wrong password: refused");
    CHECK_E(client.Connect(site, "tn-ftp-pass", error) && client.connected(), mode + "logged in");
    Check(client.home() == "/", mode + "the home folder read", client.home());
    if (tls) {
        Check(!client.windowsTrusted(), mode + "trusted by the fingerprint saved, not by Windows");
        Site other = site;
        other.certificate = "00:11";
        Client c2;
        CHECK_E(!c2.Connect(other, "tn-ftp-pass", error) && c2.failure() == Failure::kUntrustedCertificate, mode + "another fingerprint saved: refused");
    }

    std::vector<Entry> entries;
    CHECK_E(client.List("/", entries, error) && entries.size() == 3 && entries[0].name == "folder with space" &&
              entries[0].folder, mode + "listed, folders first");
    const Entry* bigEntry = Find(entries, "big.bin");
    Check(bigEntry && bigEntry->hasSize && bigEntry->size == big.size() && bigEntry->modified > 0,
          mode + "with sizes and times");

    // Downloads.
    int calls = 0;
    uint64_t lastDone = 0, lastTotal = 0;
    Check(client.Download("/big.bin", work / "big.bin", big.size(),
                          [&](uint64_t done, uint64_t total) {
                              ++calls;
                              lastDone = done;
                              lastTotal = total;
                              return true;
                          },
                          error) &&
              ReadAll(work / "big.bin") == big,
          mode + "a 5 MB file downloaded whole", error);
    Check(calls > 1 && lastDone == big.size() && lastTotal == big.size(), mode + "with its progress");
    Check(!fs::exists(work / "big.bin.part"), mode + "and nothing left half-written");

    // Uploads, with a name that has a space and a quote.
    const std::string up = RandomBytes(1024 * 1024 + 7, 2);
    WriteAll(work / "up load's.bin", up);
    CHECK_E(client.Upload(work / "up load's.bin", "/up load's.bin", nullptr, error) && ReadAll(root / "up load's.bin") == up, mode + "a file uploaded whole, its name with a space and a quote");

    // Folders.
    WriteAll(work / "tree" / "a.txt", "a");
    WriteAll(work / "tree" / "sub" / "b.txt", "bb");
    fs::create_directories(work / "tree" / "empty");
    Client::TreeCount count;
    CHECK_E(client.UploadFolder(work / "tree", "/tree", nullptr, count, error) && ReadAll(root / "tree" / "sub" / "b.txt") == "bb" &&
              fs::is_directory(root / "tree" / "empty") && count.files == 2 && count.folders == 3, mode + "a folder uploaded, with one inside and an empty one");
    count = {};
    CHECK_E(client.DownloadFolder("/tree", work / "tree back", nullptr, count, error) &&
              ReadAll(work / "tree back" / "sub" / "b.txt") == "bb" && fs::is_directory(work / "tree back" / "empty") &&
              count.files == 2, mode + "and downloaded again");

    // Changes.
    CHECK_E(client.MakeFolder("/made", error) && fs::is_directory(root / "made"), mode + "a folder made");
    CHECK_E(client.Rename("/hello.txt", "/made/hi there.txt", error) && ReadAll(root / "made" / "hi there.txt") == "hello\r\n", mode + "a file renamed into it");
    CHECK_E(client.RemoveFile("/made/hi there.txt", error) && !fs::exists(root / "made" / "hi there.txt"), mode + "deleted");
    CHECK_E(client.RemoveFolder("/made", error) && !fs::exists(root / "made"), mode + "an empty folder deleted");
    CHECK_E(client.RemoveTree("/tree", error) && !fs::exists(root / "tree"), mode + "a folder deleted with all in it");
    CHECK_E(!client.RemoveFile("/not there", error) && error.find("550") != std::string::npos, mode + "deleting what isn't there: the server's answer");
    Check(!client.MakeFolder("/a\r\nDELE big.bin", error) && fs::exists(root / "big.bin"),
          mode + "a name with a line break isn't sent");

    // Cancelling a download part of the way, then carrying on on the same connection.
    Check(!client.Download("/big.bin", work / "cancelled.bin", big.size(),
                           [](uint64_t done, uint64_t) { return done < 512 * 1024; }, error) &&
              !fs::exists(work / "cancelled.bin") && !fs::exists(work / "cancelled.bin.part"),
          mode + "a download cancelled, leaving no file", error);
    entries.clear();
    CHECK_E(client.List("/", entries, error) && Find(entries, "big.bin"), mode + "and the connection still works");
    Check(!client.Upload(work / "up load's.bin", "/cancelled up.bin", [](uint64_t done, uint64_t) { return done < 256 * 1024; },
                         error),
          mode + "an upload cancelled", error);
    Check(!fs::exists(root / "cancelled up.bin"), mode + "and not left half there on the server");
    entries.clear();
    CHECK_E(client.List("/", entries, error), mode + "and the connection still works");

    // Stopped from another thread, as the window's Cancel and closing do: it fails, and connecting again works.
    std::atomic<bool> started{false};
    std::thread stopper([&] {
        for (int i = 0; i < 2000 && !started; ++i) Sleep(5);
        client.Abort();
    });
    const bool stopped = !client.Download("/big.bin", work / "aborted.bin", big.size(),
                                          [&](uint64_t, uint64_t) {
                                              started = true;
                                              Sleep(2);
                                              return true;
                                          },
                                          error);
    stopper.join();
    CHECK_E(stopped && !client.connected() && !fs::exists(work / "aborted.bin"), mode + "stopped from another thread");
    CHECK_E(client.Connect(site, "tn-ftp-pass", error) && client.List("/", entries, error), mode + "and connected again");
    client.Quit();
    Check(!client.connected(), mode + "logged out");

    // Anonymous.
    Site anon = site;
    anon.user.clear();
    Client c3;
    CHECK_E(c3.Connect(anon, "", error) && c3.List("/", entries, error), mode + "anonymous");

    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
