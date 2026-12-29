// SFTP (version 3, as OpenSSH speaks it) over an ssh process started with "-s ... sftp", for browsing and moving files
// on the host of an SSH session.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Config.h"
#include "FileNames.h"

namespace tn {

struct SftpAttrs {
    uint32_t flags = 0;  // which of the values below the server sent
    uint64_t size = 0;
    uint32_t permissions = 0;  // includes the file type, as in st_mode
    uint32_t mtime = 0;        // seconds since 1970

    static constexpr uint32_t kSize = 0x1, kUidGid = 0x2, kPermissions = 0x4, kTimes = 0x8, kExtended = 0x80000000u;
    bool isDirectory() const { return (flags & kPermissions) && (permissions & 0170000) == 0040000; }
    bool isLink() const { return (flags & kPermissions) && (permissions & 0170000) == 0120000; }
};

struct SftpEntry {
    std::string name;
    std::string longName;  // as ls -l shows it
    SftpAttrs attrs;
};

// Byte-level reading and writing of SFTP packets.
namespace sftp {

enum Type : uint8_t {
    kInit = 1, kVersion = 2, kOpen = 3, kClose = 4, kRead = 5, kWrite = 6, kLstat = 7, kFstat = 8, kSetstat = 9,
    kFsetstat = 10, kOpendir = 11, kReaddir = 12, kRemove = 13, kMkdir = 14, kRmdir = 15, kRealpath = 16, kStat = 17,
    kRename = 18, kReadlink = 19, kSymlink = 20,
    kStatus = 101, kHandle = 102, kData = 103, kName = 104, kAttrs = 105,
};
enum Status : uint32_t { kOk = 0, kEof = 1, kNoSuchFile = 2, kPermissionDenied = 3, kFailure = 4 };
enum OpenFlags : uint32_t { kReadFlag = 1, kWriteFlag = 2, kAppend = 4, kCreate = 8, kTruncate = 0x10, kExclusive = 0x20 };

// Builds one packet: the length is filled in by Finish.
class Writer {
public:
    explicit Writer(uint8_t type) { buf_.assign(4, '\0'); Byte(type); }
    Writer& Byte(uint8_t v) { buf_.push_back(static_cast<char>(v)); return *this; }
    Writer& U32(uint32_t v);
    Writer& U64(uint64_t v);
    Writer& Str(const std::string& s);
    Writer& Bytes(const char* data, size_t size);
    Writer& Attrs(const SftpAttrs& a);
    std::string Finish();

private:
    std::string buf_;
};

// Reads the fields of a packet's body. Reading past the end sets ok() to false and gives zeros.
class Reader {
public:
    Reader(const char* data, size_t size) : p_(data), end_(data + size) {}
    uint8_t Byte();
    uint32_t U32();
    uint64_t U64();
    std::string Str();
    SftpAttrs Attrs();
    bool ok() const { return ok_; }
    size_t left() const { return static_cast<size_t>(end_ - p_); }

private:
    bool Need(size_t n);
    const char* p_;
    const char* end_;
    bool ok_ = true;
};

}  // namespace sftp

// Where the client's packets go and come from: an ssh process's standard input and output, or a test's fake server.
class SftpTransport {
public:
    virtual ~SftpTransport() = default;
    virtual bool Write(const std::string& data) = 0;
    // Reads exactly `size` bytes, or fails.
    virtual bool Read(char* data, size_t size) = 0;
};

// Progress of a transfer: bytes done and the total, if known. Returning false cancels it.
using SftpProgress = std::function<bool(uint64_t done, uint64_t total)>;

// A synchronous SFTP client. Each call waits for the server's answer, so it belongs on a worker thread. Failures
// return false with a message for the user in `error`.
class SftpClient {
public:
    explicit SftpClient(SftpTransport& transport) : t_(transport) {}

    bool Init(std::string& error);
    bool RealPath(const std::string& path, std::string& out, std::string& error);
    bool Stat(const std::string& path, SftpAttrs& out, std::string& error);
    // A folder's entries, without "." and "..", folders first and then by name.
    bool List(const std::string& path, std::vector<SftpEntry>& out, std::string& error);
    bool MakeFolder(const std::string& path, std::string& error);
    bool RemoveFile(const std::string& path, std::string& error);
    bool RemoveFolder(const std::string& path, std::string& error);
    bool Rename(const std::string& from, const std::string& to, std::string& error);
    // Copies a remote file to a local one, which is replaced. A cancelled or failed download leaves no local file.
    bool Download(const std::string& remote, const std::filesystem::path& local, const SftpProgress& progress,
                  std::string& error);
    // Copies a local file to a remote one, which is replaced.
    bool Upload(const std::filesystem::path& local, const std::string& remote, const SftpProgress& progress,
                std::string& error);

    // Whole folders. Links are skipped rather than followed, so that one can't lead round in a circle. Progress counts
    // the bytes of every file; the total is known once the folder has been looked through.
    struct TreeCount {
        int files = 0;    // copied
        int folders = 0;  // made
        int skipped = 0;  // links, and other things that aren't files or folders
    };
    // Copies a remote folder to `local`, which is made if needed. Files already there are replaced.
    bool DownloadFolder(const std::string& remote, const std::filesystem::path& local, const SftpProgress& progress,
                        TreeCount& count, std::string& error);
    // Copies a local folder to `remote`, which is made if needed. Files already there are replaced.
    bool UploadFolder(const std::filesystem::path& local, const std::string& remote, const SftpProgress& progress,
                      TreeCount& count, std::string& error);

    // How many reads or writes are in flight at once, and how big each is.
    static constexpr int kWindow = 16;
    static constexpr uint32_t kChunk = 32768;

private:
    struct Reply {
        uint8_t type = 0;
        uint32_t id = 0;
        std::string body;  // after the id
    };
    uint32_t Send(sftp::Writer& w);  // fills in the request id; returns it, or 0 if sending failed
    bool Receive(Reply& r, std::string& error);
    bool Call(sftp::Writer& w, Reply& r, std::string& error);
    // A STATUS reply as an error message, or "" for OK.
    static std::string StatusError(const Reply& r, const std::string& what);
    bool ExpectOk(sftp::Writer& w, const std::string& what, std::string& error);
    bool OpenHandle(sftp::Writer& w, const std::string& what, std::string& handle, std::string& error);
    void CloseRemote(const std::string& handle);

    SftpTransport& t_;
    uint32_t nextId_ = 1;
    bool broken_ = false;  // the connection can't be used any more
};

// Joins a remote folder and a name with "/".
std::string SftpJoin(const std::string& folder, const std::string& name);
// The folder a remote path is in: "/home/me" for "/home/me/file", "/" for "/home".
std::string SftpParent(const std::string& path);
// The command that starts the SFTP subsystem through the same ssh command an SSH profile runs, without a terminal:
// anything it has to ask goes through the askpass program. Empty if the profile's command can't be used.
std::string SftpCommandLine(const std::string& sshCommandLine);
// The folder an SSH session's terminal says it is in: from OSC 7 (a file:// address), or from the usual
// "user@host: folder" title. `home` stands for "~". Empty if neither says.
std::string RemoteFolderFromTerminal(const std::string& osc7, const std::string& title, const std::string& home);

#ifdef _WIN32

// One SFTP connection: an ssh process and a worker thread that runs queued jobs on it, one at a time.
class SftpConnection {
public:
    // `wake` is called from the worker thread when a job has finished.
    // `purpose` names it if ssh has to ask for a password, such as "Files on Web".
    // `savedPassword` names the host's saved password, offered in that box.
    SftpConnection(std::string commandLine, std::function<void()> wake, std::string purpose = {},
                   std::string savedPassword = {});
    ~SftpConnection();
    SftpConnection(const SftpConnection&) = delete;
    SftpConnection& operator=(const SftpConnection&) = delete;

    // A job runs on the worker thread with the connected client, and its `done` runs on the window's thread from
    // Poll. If connecting failed, jobs aren't run and `done` gets the error.
    using Job = std::function<bool(SftpClient& client, std::string& error)>;
    using Done = std::function<void(bool ok, const std::string& error)>;
    void Queue(Job job, Done done);
    // Runs a job and waits up to `timeoutMs` for it, on any thread, without needing Poll. For things that can't wait
    // for a reply later, such as Explorer asking for a dragged file's contents. False with an error if it failed,
    // couldn't run, or took too long.
    bool RunAndWait(Job job, std::string& error, unsigned long timeoutMs);
    // Runs the `done` of finished jobs. Call it on the window's thread.
    void Poll();
    // Asks a running transfer to stop.
    void Cancel() { cancel_ = true; }
    // Ends ssh, and so whatever is being waited for: nothing more can be done with it.
    void Abort();
    bool cancelled() const { return cancel_; }
    bool busy() const { return busy_; }
    const std::string& home() const { return home_; }  // the folder the login starts in, once connected
    bool connected() const { return connected_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::atomic<bool> cancel_{false};
    std::atomic<bool> busy_{false};
    std::atomic<bool> connected_{false};
    std::string home_;
};

#endif  // _WIN32

}  // namespace tn
