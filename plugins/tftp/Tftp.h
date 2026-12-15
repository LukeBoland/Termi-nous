// A TFTP server (RFC 1350, with the option extensions of RFCs 2347, 2348, 2349 and 7440) for loading firmware and
// configurations onto network devices and saving them back.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace tn {

namespace tftp {

enum Opcode : uint16_t { kRrq = 1, kWrq = 2, kData = 3, kAck = 4, kError = 5, kOack = 6 };
enum ErrorCode : uint16_t {
    kUndefined = 0, kNotFound = 1, kAccessViolation = 2, kDiskFull = 3, kIllegalOperation = 4, kUnknownTid = 5,
    kFileExists = 6, kNoSuchUser = 7, kOptionsRefused = 8,
};

struct Request {
    Opcode op = kRrq;
    std::string file;
    std::string mode;  // lower case: "octet" or "netascii"
    std::vector<std::pair<std::string, std::string>> options;  // names in lower case
};

// A read or write request, or false if it isn't one.
bool ParseRequest(const char* data, size_t size, Request& out);
std::string MakeRequest(const Request& r);  // for tests and clients
std::string MakeData(uint16_t block, const char* data, size_t size);
std::string MakeAck(uint16_t block);
std::string MakeError(uint16_t code, const std::string& message);
std::string MakeOack(const std::vector<std::pair<std::string, std::string>>& options);
uint16_t OpcodeOf(const char* data, size_t size);
uint16_t Block(const char* data, size_t size);  // of DATA and ACK
std::string ErrorMessage(const char* data, size_t size);

// What was agreed for a transfer, from the options the client asked for. Unknown or unusable options are left out,
// as the RFCs ask, and `reply` holds what to put in the OACK (empty if nothing was agreed).
struct Agreed {
    uint32_t blockSize = 512;
    uint32_t timeoutSeconds = 3;
    uint32_t window = 1;
    bool sizeKnown = false;  // the client said how big its upload is, or asked how big the download is
    uint64_t size = 0;
    std::vector<std::pair<std::string, std::string>> reply;
};
// `fileSize` is the size of the file to send, for a read.
Agreed Negotiate(const Request& r, uint64_t fileSize);

// The local file a requested name stands for, inside `root`. Leading slashes are dropped, and "/" or "\" separate
// folders. Fails with a reason for names that would leave the folder ("..", drive letters, links leading out) or
// that Windows can't use.
bool ResolvePath(const std::filesystem::path& root, const std::string& requested, std::filesystem::path& out,
                 std::string& why);

// Netascii, for text: CR LF ends lines and a lone CR is CR NUL.
std::string ToNetascii(const std::string& text);
std::string FromNetascii(const std::string& wire);

// Windows Firewall: the rule letting devices reach the server, for this program only, on UDP `port` only (the replies
// to a transfer's own port are let in by the firewall as answers), on private and work (domain) networks only.
// Named by the port, so that a rule for another port isn't taken for it. netsh's arguments to add and delete it.
std::wstring FirewallRuleName(int port);
std::wstring FirewallAddArguments(int port, const std::wstring& program);
std::wstring FirewallDeleteArguments(const std::wstring& ruleName);
// The rule earlier versions added: UDP on any port, for the whole program. Replaced when a rule is added or removed.
inline constexpr const wchar_t* kOldFirewallRule = L"Termi-nous TFTP server";

}  // namespace tftp

struct TftpSettings {
    std::wstring folder;
    std::string address = "0.0.0.0";  // or one of this computer's IPv4 addresses
    int port = 69;
    bool allowUploads = true;
    bool allowOverwrite = false;
};

struct TftpTransfer {
    uint64_t id = 0;
    std::string peer;  // "10.0.0.2:50123"
    std::string file;  // as asked for
    bool upload = false;  // from the device to this computer
    uint64_t done = 0;
    uint64_t total = 0;  // 0 if unknown
    enum State { Running, Done, Failed } state = Running;
    std::string message;  // why it failed
    int64_t started = 0;  // seconds since 1970
};

#ifdef _WIN32

class TftpServer {
public:
    // `wake` is called from other threads when a transfer starts, moves on or ends.
    explicit TftpServer(std::function<void()> wake);
    ~TftpServer();
    TftpServer(const TftpServer&) = delete;
    TftpServer& operator=(const TftpServer&) = delete;

    // Listens, serving `settings.folder`. Fails with a reason, such as the port being in use.
    bool Start(const TftpSettings& settings, std::string& error);
    // Stops listening and ends transfers in progress.
    void Stop();
    bool running() const;
    int port() const;  // as listening, which may differ from the setting's 0
    const TftpSettings& settings() const;

    // The transfers so far, newest last, up to the last 200.
    std::vector<TftpTransfer> Transfers() const;
    void ClearFinished();

    // How long to wait for a reply before sending again, and how often, unless the client agreed a timeout.
    static constexpr int kRetries = 5;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

#endif  // _WIN32

}  // namespace tn
