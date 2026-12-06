// An FTP client over Winsock, with TLS through Windows' own SChannel (FTPS, explicit or implicit): passive mode
// only, binary transfers. Synchronous: each call waits for the server, so it belongs on a worker thread.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "FtpCore.h"

namespace tn::ftp {

// Progress of a transfer: bytes done and the total, if known (0 if not). Returning false cancels it.
using Progress = std::function<bool(uint64_t done, uint64_t total)>;

// Why a connection failed, beyond its message.
enum class Failure {
    kNone,
    kOther,
    kUntrustedCertificate,  // the server's certificate isn't trusted by Windows; its fingerprint is in `fingerprint`
    kLogin,                 // the user name or password was refused
};

class Client {
public:
    Client();
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    // Connects and logs in. With TLS, the certificate must be one Windows trusts for the host, or have the
    // fingerprint the site saved. Fails with kUntrustedCertificate and the fingerprint when it is neither.
    bool Connect(const Site& site, const std::string& password, std::string& error);
    Failure failure() const { return failure_; }
    const std::string& fingerprint() const { return fingerprint_; }  // of the server's certificate, with TLS
    // Whether the certificate was trusted by Windows (true) or only by the fingerprint saved for the site (false).
    bool windowsTrusted() const { return windowsTrusted_; }
    bool connected() const;
    // Logs out and closes the connection.
    void Quit();
    // Ends whatever is under way, from another thread: its call fails, and the connection is closed.
    void Abort();

    const std::string& home() const { return home_; }  // the folder the login started in

    bool List(const std::string& folder, std::vector<Entry>& out, std::string& error);
    bool MakeFolder(const std::string& path, std::string& error);
    bool RemoveFile(const std::string& path, std::string& error);
    bool RemoveFolder(const std::string& path, std::string& error);
    // A folder with everything in it.
    bool RemoveTree(const std::string& path, std::string& error);
    bool Rename(const std::string& from, const std::string& to, std::string& error);
    // Copies a remote file to a local one, which is replaced. A cancelled or failed download leaves no local file.
    bool Download(const std::string& remote, const std::filesystem::path& local, uint64_t size, const Progress& progress,
                  std::string& error);
    // Copies a local file to a remote one, which is replaced.
    bool Upload(const std::filesystem::path& local, const std::string& remote, const Progress& progress, std::string& error);

    // Whole folders; links are skipped. Progress counts the bytes of every file, with the total once looked through.
    struct TreeCount {
        int files = 0, folders = 0, skipped = 0;
    };
    bool DownloadFolder(const std::string& remote, const std::filesystem::path& local, const Progress& progress,
                        TreeCount& count, std::string& error);
    bool UploadFolder(const std::filesystem::path& local, const std::string& remote, const Progress& progress,
                      TreeCount& count, std::string& error);

private:
    struct Channel;
    bool Command(const std::string& line, Reply& reply, std::string& error);
    bool ReadReply(Reply& reply, std::string& error);
    bool Expect(const std::string& line, int firstDigit, std::string& error, Reply* reply = nullptr);
    bool OpenData(std::unique_ptr<Channel>& data, std::string& error);
    // Sends a transfer command over a new data connection, waiting for the server's go-ahead (1xx).
    bool StartTransfer(const std::string& command, std::unique_ptr<Channel>& data, std::string& error);
    bool FinishTransfer(std::unique_ptr<Channel>& data, bool cancelled, std::string& error);
    bool Fail(const std::string& message, std::string& error);

    std::unique_ptr<Channel> control_;
    std::mutex abortLock_;  // guards the sockets Abort closes
    Channel* data_ = nullptr;  // the data connection under way, for Abort
    ReplyReader reader_;
    std::string pending_;  // what has been read of the control connection past the last line
    Site site_;
    bool tls_ = false;
    bool mlsd_ = false;
    std::string home_;
    Failure failure_ = Failure::kNone;
    std::string fingerprint_;
    bool windowsTrusted_ = false;
    std::atomic<bool> aborted_{false};
    void* credentials_ = nullptr;  // SChannel's, shared by the control and data connections so the session is reused
};

}  // namespace tn::ftp
