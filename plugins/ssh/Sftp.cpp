#include "Sftp.h"
#include "ErrorLog.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <system_error>

#include "SshCommon.h"  // ClassifySshLine, for ssh's error messages

#ifdef _WIN32
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "Utf.h"
#include "Win32Common.h"
#endif

namespace tn {

namespace sftp {

Writer& Writer::U32(uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) buf_.push_back(static_cast<char>((v >> shift) & 0xFF));
    return *this;
}

Writer& Writer::U64(uint64_t v) {
    U32(static_cast<uint32_t>(v >> 32));
    return U32(static_cast<uint32_t>(v));
}

Writer& Writer::Str(const std::string& s) { return Bytes(s.data(), s.size()); }

Writer& Writer::Bytes(const char* data, size_t size) {
    U32(static_cast<uint32_t>(size));
    buf_.append(data, size);
    return *this;
}

Writer& Writer::Attrs(const SftpAttrs& a) {
    const uint32_t flags = a.flags & (SftpAttrs::kSize | SftpAttrs::kPermissions | SftpAttrs::kTimes);
    U32(flags);
    if (flags & SftpAttrs::kSize) U64(a.size);
    if (flags & SftpAttrs::kPermissions) U32(a.permissions);
    if (flags & SftpAttrs::kTimes) U32(a.mtime).U32(a.mtime);
    return *this;
}

std::string Writer::Finish() {
    const uint32_t length = static_cast<uint32_t>(buf_.size() - 4);
    for (int i = 0; i < 4; ++i) buf_[static_cast<size_t>(i)] = static_cast<char>((length >> (24 - 8 * i)) & 0xFF);
    return buf_;
}

bool Reader::Need(size_t n) {
    if (!ok_ || left() < n) {
        ok_ = false;
        p_ = end_;
        return false;
    }
    return true;
}

uint8_t Reader::Byte() { return Need(1) ? static_cast<uint8_t>(*p_++) : 0; }

uint32_t Reader::U32() {
    if (!Need(4)) return 0;
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v = (v << 8) | static_cast<uint8_t>(*p_++);
    return v;
}

uint64_t Reader::U64() {
    const uint64_t high = U32();
    return (high << 32) | U32();
}

std::string Reader::Str() {
    const uint32_t n = U32();
    if (!Need(n)) return {};
    std::string s(p_, n);
    p_ += n;
    return s;
}

SftpAttrs Reader::Attrs() {
    SftpAttrs a;
    a.flags = U32();
    if (a.flags & SftpAttrs::kSize) a.size = U64();
    if (a.flags & SftpAttrs::kUidGid) U32(), U32();
    if (a.flags & SftpAttrs::kPermissions) a.permissions = U32();
    if (a.flags & SftpAttrs::kTimes) U32(), a.mtime = U32();
    if (a.flags & SftpAttrs::kExtended) {
        for (uint32_t n = U32(); n > 0 && ok(); --n) Str(), Str();
    }
    return a;
}

}  // namespace sftp

namespace {

// Puts the request id in a packet, just after its type.
std::string WithId(std::string packet, uint32_t id) {
    std::string bytes(4, '\0');
    for (int i = 0; i < 4; ++i) bytes[static_cast<size_t>(i)] = static_cast<char>((id >> (24 - 8 * i)) & 0xFF);
    packet.insert(5, bytes);
    const uint32_t length = static_cast<uint32_t>(packet.size() - 4);
    for (int i = 0; i < 4; ++i) packet[static_cast<size_t>(i)] = static_cast<char>((length >> (24 - 8 * i)) & 0xFF);
    return packet;
}

constexpr int kMaxListed = 1000000;  // files in one folder
constexpr uint32_t kMaxPacket = 4 * 1024 * 1024;  // well above the largest reply asked for

const char* kClosed = "The connection closed.";

std::string FileName(const std::filesystem::path& p) {
    const auto name = p.filename().u8string();
    return std::string(name.begin(), name.end());
}

}  // namespace

uint32_t SftpClient::Send(sftp::Writer& w) {
    if (broken_) return 0;
    const uint32_t id = nextId_++;
    if (nextId_ == 0) nextId_ = 1;
    if (!t_.Write(WithId(w.Finish(), id))) {
        broken_ = true;
        return 0;
    }
    return id;
}

bool SftpClient::Receive(Reply& r, std::string& error) {
    if (broken_) {
        error = kClosed;
        return false;
    }
    char header[4];
    if (!t_.Read(header, 4)) {
        broken_ = true;
        error = kClosed;
        return false;
    }
    sftp::Reader h(header, 4);
    const uint32_t length = h.U32();
    if (length < 1 || length > kMaxPacket) {
        broken_ = true;
        error = "The server sent something that isn't SFTP.";
        return false;
    }
    std::string body(length, '\0');
    if (!t_.Read(body.data(), length)) {
        broken_ = true;
        error = kClosed;
        return false;
    }
    r.type = static_cast<uint8_t>(body[0]);
    if (r.type == sftp::kVersion) {
        r.id = 0;
        r.body = body.substr(1);
        return true;
    }
    if (length < 5) {
        broken_ = true;
        error = "The server sent something that isn't SFTP.";
        return false;
    }
    sftp::Reader idReader(body.data() + 1, 4);
    r.id = idReader.U32();
    r.body = body.substr(5);
    return true;
}

bool SftpClient::Call(sftp::Writer& w, Reply& r, std::string& error) {
    const uint32_t id = Send(w);
    if (!id) {
        error = kClosed;
        return false;
    }
    for (int others = 0; others < 1000; ++others) {  // only answers to abandoned requests could come first
        if (!Receive(r, error)) return false;
        if (r.id == id) return true;
    }
    broken_ = true;
    error = "The server sent something that isn't SFTP.";
    return false;
}

std::string SftpClient::StatusError(const Reply& r, const std::string& what) {
    if (r.type != sftp::kStatus) return what + ": the server gave an unexpected answer.";
    sftp::Reader in(r.body.data(), r.body.size());
    const uint32_t code = in.U32();
    const std::string message = in.Str();
    switch (code) {
        case sftp::kOk: return {};
        case sftp::kNoSuchFile: return what + ": there is no such file or folder.";
        case sftp::kPermissionDenied: return what + ": permission denied.";
        default: return what + ": " + (message.empty() ? std::string("failed.") : message);
    }
}

bool SftpClient::ExpectOk(sftp::Writer& w, const std::string& what, std::string& error) {
    Reply r;
    if (!Call(w, r, error)) return false;
    error = StatusError(r, what);
    return error.empty();
}

bool SftpClient::OpenHandle(sftp::Writer& w, const std::string& what, std::string& handle, std::string& error) {
    Reply r;
    if (!Call(w, r, error)) return false;
    if (r.type != sftp::kHandle) {
        error = StatusError(r, what);
        if (error.empty()) error = what + ": the server gave an unexpected answer.";
        return false;
    }
    sftp::Reader in(r.body.data(), r.body.size());
    handle = in.Str();
    return in.ok();
}

void SftpClient::CloseRemote(const std::string& handle) {
    sftp::Writer w(sftp::kClose);
    w.Str(handle);
    Reply r;
    std::string ignored;
    Call(w, r, ignored);
}

bool SftpClient::Init(std::string& error) {
    sftp::Writer w(sftp::kInit);
    w.U32(3);
    if (!t_.Write(w.Finish())) {
        broken_ = true;
        error = kClosed;
        return false;
    }
    Reply r;
    if (!Receive(r, error)) return false;
    if (r.type != sftp::kVersion) {
        broken_ = true;
        error = "The server didn't start SFTP.";
        return false;
    }
    return true;
}

bool SftpClient::RealPath(const std::string& path, std::string& out, std::string& error) {
    sftp::Writer w(sftp::kRealpath);
    w.Str(path);
    Reply r;
    if (!Call(w, r, error)) return false;
    if (r.type != sftp::kName) {
        error = StatusError(r, path);
        return false;
    }
    sftp::Reader in(r.body.data(), r.body.size());
    if (in.U32() < 1) {
        error = path + ": the server gave no answer.";
        return false;
    }
    out = in.Str();
    return in.ok();
}

bool SftpClient::Stat(const std::string& path, SftpAttrs& out, std::string& error) {
    sftp::Writer w(sftp::kStat);
    w.Str(path);
    Reply r;
    if (!Call(w, r, error)) return false;
    if (r.type != sftp::kAttrs) {
        error = StatusError(r, path);
        return false;
    }
    sftp::Reader in(r.body.data(), r.body.size());
    out = in.Attrs();
    return in.ok();
}

bool SftpClient::List(const std::string& path, std::vector<SftpEntry>& out, std::string& error) {
    out.clear();
    sftp::Writer open(sftp::kOpendir);
    open.Str(path);
    std::string handle;
    if (!OpenHandle(open, path, handle, error)) return false;
    bool ok = true;
    for (int replies = 0;; ++replies) {
        if (replies > kMaxListed || out.size() > static_cast<size_t>(kMaxListed)) {
            error = path + " has more than " + std::to_string(kMaxListed) + " files and folders.";
            ok = false;
            break;
        }
        sftp::Writer w(sftp::kReaddir);
        w.Str(handle);
        Reply r;
        if (!Call(w, r, error)) return false;
        if (r.type == sftp::kStatus) {
            sftp::Reader in(r.body.data(), r.body.size());
            if (in.U32() != sftp::kEof) {
                error = StatusError(r, path);
                ok = false;
            }
            break;
        }
        if (r.type != sftp::kName) {
            error = path + ": the server gave an unexpected answer.";
            ok = false;
            break;
        }
        sftp::Reader in(r.body.data(), r.body.size());
        for (uint32_t n = in.U32(); n > 0 && in.ok(); --n) {
            SftpEntry e;
            e.name = in.Str();
            e.longName = in.Str();
            e.attrs = in.Attrs();
            if (in.ok() && e.name != "." && e.name != "..") out.push_back(std::move(e));
        }
        if (!in.ok()) {
            error = path + ": the server's list couldn't be read.";
            ok = false;
            break;
        }
    }
    CloseRemote(handle);
    std::sort(out.begin(), out.end(), [](const SftpEntry& a, const SftpEntry& b) {
        if (a.attrs.isDirectory() != b.attrs.isDirectory()) return a.attrs.isDirectory();
        // By name, ignoring case, so that "Makefile" doesn't come before "a.txt".
        return std::lexicographical_compare(a.name.begin(), a.name.end(), b.name.begin(), b.name.end(), [](char x, char y) {
            return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y));
        });
    });
    return ok;
}

bool SftpClient::MakeFolder(const std::string& path, std::string& error) {
    sftp::Writer w(sftp::kMkdir);
    w.Str(path).Attrs(SftpAttrs{});
    return ExpectOk(w, path, error);
}

bool SftpClient::RemoveFile(const std::string& path, std::string& error) {
    sftp::Writer w(sftp::kRemove);
    w.Str(path);
    return ExpectOk(w, path, error);
}

bool SftpClient::RemoveFolder(const std::string& path, std::string& error) {
    sftp::Writer w(sftp::kRmdir);
    w.Str(path);
    return ExpectOk(w, path, error);
}

bool SftpClient::Rename(const std::string& from, const std::string& to, std::string& error) {
    sftp::Writer w(sftp::kRename);
    w.Str(from).Str(to);
    return ExpectOk(w, from, error);
}

bool SftpClient::Download(const std::string& remote, const std::filesystem::path& local, const SftpProgress& progress,
                          std::string& error) {
    sftp::Writer open(sftp::kOpen);
    open.Str(remote).U32(sftp::kReadFlag).Attrs(SftpAttrs{});
    std::string handle;
    if (!OpenHandle(open, remote, handle, error)) return false;
    uint64_t total = 0;
    {
        sftp::Writer w(sftp::kFstat);
        w.Str(handle);
        Reply r;
        if (!Call(w, r, error)) return false;
        if (r.type == sftp::kAttrs) {
            sftp::Reader in(r.body.data(), r.body.size());
            const SftpAttrs a = in.Attrs();
            if (a.flags & SftpAttrs::kSize) total = a.size;
        }
    }

    // Written next to the file and moved over it at the end, so a failure leaves any earlier copy alone.
    std::filesystem::path part = local;
    part += ".part";
    std::ofstream file(part, std::ios::binary | std::ios::trunc);
    if (!file) {
        CloseRemote(handle);
        error = "Couldn't write " + FileName(local) + " here.";
        return false;
    }

    // If the connection breaks, nothing more can be said on it: just remove what was written.
    auto broken = [&] {
        file.close();
        std::error_code ignored;
        std::filesystem::remove(part, ignored);
        error = kClosed;
        return false;
    };
    std::map<uint32_t, std::pair<uint64_t, uint32_t>> pending;  // request id: offset and length
    uint64_t next = 0, done = 0;
    bool eof = false, stop = false;
    auto request = [&](uint64_t offset, uint32_t length) {
        sftp::Writer w(sftp::kRead);
        w.Str(handle).U64(offset).U32(length);
        const uint32_t id = Send(w);
        if (id) pending[id] = {offset, length};
        return id != 0;
    };
    while (!pending.empty() || (!eof && !stop)) {
        while (!eof && !stop && pending.size() < static_cast<size_t>(kWindow)) {
            if (!request(next, kChunk)) return broken();
            next += kChunk;
        }
        if (pending.empty()) break;
        Reply r;
        if (!Receive(r, error)) return broken();
        auto it = pending.find(r.id);
        if (it == pending.end()) continue;
        const auto [offset, length] = it->second;
        pending.erase(it);
        if (r.type == sftp::kData) {
            sftp::Reader in(r.body.data(), r.body.size());
            const std::string data = in.Str();
            if (stop) continue;
            if (!in.ok() || data.size() > length) {  // not the end of the file, which it would look like
                error = remote + ": the server sent a damaged answer.";
                stop = true;
                continue;
            }
            file.seekp(static_cast<std::streamoff>(offset));
            file.write(data.data(), static_cast<std::streamsize>(data.size()));
            if (!file) {
                error = "Couldn't write " + FileName(local) + ": the disk may be full.";
                stop = true;
                continue;
            }
            done += data.size();
            if (data.size() < length && !data.empty())  // a short read: ask for the rest
                if (!request(offset + data.size(), static_cast<uint32_t>(length - data.size()))) return broken();
            if (data.empty()) eof = true;
            if (progress && !progress(done, total)) {
                stop = true;
                error = "Cancelled.";
            }
        } else if (r.type == sftp::kStatus) {
            sftp::Reader in(r.body.data(), r.body.size());
            if (in.U32() == sftp::kEof) {
                eof = true;
            } else if (!stop) {
                error = StatusError(r, remote);
                stop = true;
            }
        }
    }
    CloseRemote(handle);
    file.close();
    std::error_code ec;
    if (stop || !file) {
        if (error.empty()) error = "Couldn't write " + FileName(local) + ".";
        std::filesystem::remove(part, ec);
        return false;
    }
    std::filesystem::rename(part, local, ec);
    if (ec) {
        std::filesystem::remove(part, ec);
        error = "Couldn't save " + FileName(local) + ": it may be open in another program.";
        return false;
    }
    return true;
}

bool SftpClient::Upload(const std::filesystem::path& local, const std::string& remote, const SftpProgress& progress,
                        std::string& error) {
    std::ifstream file(local, std::ios::binary);
    if (!file) {
        error = "Couldn't read " + FileName(local) + ".";
        return false;
    }
    std::error_code ec;
    const uint64_t total = std::filesystem::file_size(local, ec);
    sftp::Writer open(sftp::kOpen);
    open.Str(remote).U32(sftp::kWriteFlag | sftp::kCreate | sftp::kTruncate).Attrs(SftpAttrs{});
    std::string handle;
    if (!OpenHandle(open, remote, handle, error)) return false;

    std::map<uint32_t, uint32_t> pending;  // request id: length
    uint64_t offset = 0, done = 0;
    bool more = true, stop = false;
    std::string chunk(kChunk, '\0');
    while (!pending.empty() || (more && !stop)) {
        while (more && !stop && pending.size() < static_cast<size_t>(kWindow)) {
            file.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
            const size_t got = static_cast<size_t>(file.gcount());
            if (got == 0) {
                more = false;
                if (file.bad()) {
                    error = "Couldn't read " + FileName(local) + ".";
                    stop = true;
                }
                break;
            }
            sftp::Writer w(sftp::kWrite);
            w.Str(handle).U64(offset).Bytes(chunk.data(), got);
            const uint32_t id = Send(w);
            if (!id) {
                error = kClosed;
                return false;
            }
            pending[id] = static_cast<uint32_t>(got);
            offset += got;
            if (got < chunk.size()) more = false;
        }
        if (pending.empty()) break;
        Reply r;
        if (!Receive(r, error)) return false;
        auto it = pending.find(r.id);
        if (it == pending.end()) continue;
        const uint32_t length = it->second;
        pending.erase(it);
        const std::string problem = StatusError(r, remote);
        if (!problem.empty()) {
            if (!stop) error = problem;
            stop = true;
            continue;
        }
        done += length;
        if (!stop && progress && !progress(done, total)) {
            stop = true;
            error = "Cancelled.";
        }
    }
    sftp::Writer close(sftp::kClose);
    close.Str(handle);
    std::string closeError;
    const bool closed = ExpectOk(close, remote, closeError);
    if (stop) return false;
    if (!closed) {
        error = closeError;
        return false;
    }
    return true;
}

namespace {

// A server's file name that isn't valid UTF-8 would make the conversion throw: its non-ASCII bytes become _.
std::filesystem::path PathFromUtf8(const std::string& s) {
    try {
        return std::filesystem::path(std::u8string(s.begin(), s.end()));
    } catch (const std::exception&) {
        std::string ascii = s;
        for (char& c : ascii)
            if (static_cast<unsigned char>(c) >= 0x80) c = '_';
        return std::filesystem::path(ascii);
    }
}

std::string Utf8FromPath(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

// Joins progress over several files into one count for the whole lot.
struct TreeProgress {
    const SftpProgress& outer;
    uint64_t before = 0, total = 0;
    SftpProgress ForFile() {
        return [this](uint64_t done, uint64_t) { return !outer || outer(before + done, total); };
    }
};

constexpr int kMaxTreeEntries = 200000;  // a folder bigger than this is more likely a mistake

}  // namespace

bool SftpClient::DownloadFolder(const std::string& remote, const std::filesystem::path& local,
                                const SftpProgress& progress, TreeCount& count, std::string& error) {
    count = TreeCount{};
    // First look through the whole folder, so that the total is known.
    struct File {
        std::string remote;
        std::filesystem::path local;
        uint64_t size;
    };
    std::vector<File> files;
    std::vector<std::filesystem::path> folders = {local};
    std::vector<std::pair<std::string, std::filesystem::path>> pending = {{remote, local}};
    uint64_t total = 0;
    int seen = 0;
    while (!pending.empty()) {
        auto [from, to] = pending.back();
        pending.pop_back();
        std::vector<SftpEntry> entries;
        if (!List(from, entries, error)) return false;
        for (const SftpEntry& e : entries) {
            if (++seen > kMaxTreeEntries) {
                error = remote + " has more than " + std::to_string(kMaxTreeEntries) + " files and folders.";
                return false;
            }
            const std::string path = SftpJoin(from, e.name);
            const std::filesystem::path target = to / PathFromUtf8(WindowsFileName(e.name));
            const uint32_t type = e.attrs.permissions & 0170000;
            if (e.attrs.isDirectory()) {
                folders.push_back(target);
                pending.push_back({path, target});
            } else if (!(e.attrs.flags & SftpAttrs::kPermissions) || type == 0100000) {
                files.push_back({path, target, e.attrs.size});
                total += e.attrs.size;
            } else {
                ++count.skipped;  // a link, a device, a socket...
            }
        }
    }
    if (progress && !progress(0, total)) {
        error = "Cancelled.";
        return false;
    }
    for (const auto& folder : folders) {
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        if (ec) {
            error = "Couldn't make the folder " + Utf8FromPath(folder) + ": " + ec.message();
            return false;
        }
        ++count.folders;
    }
    TreeProgress tree{progress, 0, total};
    for (const File& f : files) {
        if (!Download(f.remote, f.local, tree.ForFile(), error)) return false;
        tree.before += f.size;
        ++count.files;
    }
    return true;
}

bool SftpClient::UploadFolder(const std::filesystem::path& local, const std::string& remote,
                              const SftpProgress& progress, TreeCount& count, std::string& error) {
    count = TreeCount{};
    namespace fs = std::filesystem;
    std::vector<std::pair<fs::path, std::string>> files;  // local file, remote path
    std::vector<std::string> folders = {remote};
    uint64_t total = 0;
    int seen = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(local, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (++seen > kMaxTreeEntries) {
            error = Utf8FromPath(local.filename()) + " has more than " + std::to_string(kMaxTreeEntries) +
                    " files and folders.";
            return false;
        }
        const fs::file_status link = it->symlink_status(ec);
        bool isLink = fs::is_symlink(link);
#ifdef _WIN32
        isLink = isLink || link.type() == fs::file_type::junction;
#endif
        const auto generic = fs::relative(it->path(), local, ec).generic_u8string();  // with "/" between folders
        const std::string relative(generic.begin(), generic.end());
        const std::string target = SftpJoin(remote, relative);
        if (isLink) {
            ++count.skipped;
            it.disable_recursion_pending();
        } else if (it->is_directory(ec)) {
            folders.push_back(target);
        } else if (it->is_regular_file(ec)) {
            const uint64_t size = it->file_size(ec);
            files.push_back({it->path(), target});
            total += size;
        } else {
            ++count.skipped;
        }
    }
    if (ec) {
        error = "Couldn't look through " + Utf8FromPath(local.filename()) + ": " + ec.message();
        return false;
    }
    if (progress && !progress(0, total)) {
        error = "Cancelled.";
        return false;
    }
    for (const std::string& folder : folders) {
        // A folder that is already there is fine; anything else in the way isn't.
        std::string ignored;
        if (!MakeFolder(folder, ignored)) {
            if (broken_) {
                error = kClosed;
                return false;
            }
            SftpAttrs a;
            if (!Stat(folder, a, error) || !a.isDirectory()) {
                if (error.empty()) error = folder + ": something other than a folder is already there.";
                return false;
            }
        }
        ++count.folders;
    }
    TreeProgress tree{progress, 0, total};
    for (const auto& [from, to] : files) {
        if (!Upload(from, to, tree.ForFile(), error)) return false;
        tree.before += fs::file_size(from, ec);
        ++count.files;
    }
    return true;
}

std::string SftpJoin(const std::string& folder, const std::string& name) {
    if (folder.empty()) return name;
    return folder.back() == '/' ? folder + name : folder + "/" + name;
}

std::string SftpParent(const std::string& path) {
    std::string p = path;
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    const size_t slash = p.find_last_of('/');
    if (slash == std::string::npos) return ".";
    return slash == 0 ? "/" : p.substr(0, slash);
}

std::string SftpCommandLine(const std::string& sshCommandLine) {
    // Split into words, keeping quoted ones whole.
    std::vector<std::string> words;
    const std::string& s = sshCommandLine;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == ' ') {
            ++i;
            continue;
        }
        size_t end;
        if (s[i] == '"') {
            end = s.find('"', i + 1);
            if (end == std::string::npos) return {};
            ++end;
        } else {
            end = s.find(' ', i);
            if (end == std::string::npos) end = s.size();
        }
        words.push_back(s.substr(i, end - i));
        i = end;
    }
    if (words.empty()) return {};
    std::string program = words[0];
    if (program.front() == '"') program = program.substr(1, program.size() - 2);
    std::transform(program.begin(), program.end(), program.begin(),
                   [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    program = program.substr(program.find_last_of("\\/") == std::string::npos ? 0 : program.find_last_of("\\/") + 1);
    if (program != "ssh" && program != "ssh.exe") return {};

    // The host is the first word that isn't an option or an option's value; anything after it is a command to run
    // there, which would be run instead of SFTP.
    static const std::string kWithValue = "BbcDEeFIiJLlmOoPpQRSWw";
    size_t host = 0;
    for (size_t i = 1; i < words.size(); ++i) {
        const std::string& w = words[i];
        if (w == "--") {
            host = i + 1;
            break;
        }
        if (w.size() >= 2 && w[0] == '-') {
            if (w.size() == 2 && kWithValue.find(w[1]) != std::string::npos) ++i;  // its value is the next word
            continue;
        }
        host = i;
        break;
    }
    if (host == 0 || host >= words.size() || host + 1 != words.size()) return {};

    // Before the session's own options, as ssh keeps the first value it's given: a RemoteCommand or RequestTTY meant
    // for the terminal doesn't get in SFTP's way.
    std::string cmd = words[0] +
                      " -s -T -o ClearAllForwardings=yes -o ConnectTimeout=20 -o ServerAliveInterval=15"
                      " -o RemoteCommand=none -o RequestTTY=no";
    for (size_t i = 1; i < words.size(); ++i) cmd += " " + words[i];
    return cmd + " sftp";
}

std::string RemoteFolderFromTerminal(const std::string& cwd, const std::string& title, const std::string& home) {
    auto expand = [&](const std::string& path) -> std::string {
        if (path == "~") return home;
        if (path.rfind("~/", 0) == 0) return home.empty() ? std::string() : SftpJoin(home, path.substr(2));
        return path;
    };
    if (!cwd.empty() && cwd[0] == '/') {
        // From OSC 7, where unusual characters are escaped as %XX.
        std::string out;
        for (size_t i = 0; i < cwd.size(); ++i) {
            if (cwd[i] == '%' && i + 2 < cwd.size() && std::isxdigit(static_cast<unsigned char>(cwd[i + 1])) &&
                std::isxdigit(static_cast<unsigned char>(cwd[i + 2]))) {
                out += static_cast<char>(std::stoi(cwd.substr(i + 1, 2), nullptr, 16));
                i += 2;
            } else {
                out += cwd[i];
            }
        }
        return out;
    }
    // "user@host: ~/folder", as Debian's and Ubuntu's prompts set it, or "user@host:~/folder".
    const size_t at = title.find('@');
    const size_t colon = title.find(':', at == std::string::npos ? 0 : at);
    if (at == std::string::npos || at == 0 || colon == std::string::npos) return {};
    if (title.find(' ') < colon) return {};
    std::string path = title.substr(colon + 1);
    if (!path.empty() && path[0] == ' ') path.erase(0, 1);
    if (path.empty() || (path[0] != '/' && path[0] != '~')) return {};
    return expand(path);
}

#ifdef _WIN32

namespace {

// ssh's standard input and output.
class PipeTransport : public SftpTransport {
public:
    PipeTransport(HANDLE in, HANDLE out) : in_(in), out_(out) {}
    bool Write(const std::string& data) override {
        size_t sent = 0;
        while (sent < data.size()) {
            DWORD n = 0;
            if (!WriteFile(in_, data.data() + sent, static_cast<DWORD>(data.size() - sent), &n, nullptr) || n == 0)
                return false;
            sent += n;
        }
        return true;
    }
    bool Read(char* data, size_t size) override {
        size_t got = 0;
        while (got < size) {
            DWORD n = 0;
            if (!ReadFile(out_, data + got, static_cast<DWORD>(size - got), &n, nullptr) || n == 0) return false;
            got += n;
        }
        return true;
    }

private:
    HANDLE in_;
    HANDLE out_;
};

}  // namespace

struct SftpConnection::Impl {
    std::string commandLine;
    std::string purpose;  // for a password box
    std::string savedPassword;  // offered in it
    std::function<void()> wake;
    HANDLE process = nullptr, job = nullptr, toSsh = nullptr, fromSsh = nullptr, errors = nullptr;
    std::thread worker, errorReader;
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<std::pair<Job, Done>> queue;
    std::vector<std::pair<Done, std::pair<bool, std::string>>> finished;
    bool stopping = false;
    std::string sshError;  // what ssh said went wrong, as shown to the user

    bool Launch(std::string& error);
    std::string Failure(const std::string& fallback);
};

bool SftpConnection::Impl::Launch(std::string& error) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE inRead = nullptr, outWrite = nullptr, errWrite = nullptr;
    auto closeTheirs = [&] {
        for (HANDLE* theirs : {&inRead, &outWrite, &errWrite})
            if (*theirs) {
                CloseHandle(*theirs);
                *theirs = nullptr;
            }
    };
    if (!CreatePipe(&inRead, &toSsh, &sa, 1 << 16) || !CreatePipe(&fromSsh, &outWrite, &sa, 1 << 16) ||
        !CreatePipe(&errors, &errWrite, &sa, 0)) {
        error = "Couldn't start ssh: " + WideToUtf8(LastErrorMessage());
        closeTheirs();  // ours (toSsh, fromSsh, errors) are closed with the connection
        return false;
    }
    for (HANDLE ours : {toSsh, fromSsh, errors}) SetHandleInformation(ours, HANDLE_FLAG_INHERIT, 0);

    // Only these three handles are passed on: without the list, ssh would get every inheritable handle there is.
    HANDLE inherit[] = {inRead, outWrite, errWrite};
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<unsigned char> attrBuf(attrSize);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    if (attrBuf.empty() || !InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize)) {
        error = "Couldn't start ssh: " + WideToUtf8(LastErrorMessage());
        closeTheirs();
        return false;
    }
    if (!UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof(inherit), nullptr,
                                   nullptr)) {
        error = "Couldn't start ssh: " + WideToUtf8(LastErrorMessage());
        DeleteProcThreadAttributeList(attrs);
        closeTheirs();
        return false;
    }
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = inRead;
    si.StartupInfo.hStdOutput = outWrite;
    si.StartupInfo.hStdError = errWrite;
    si.lpAttributeList = attrs;
    std::wstring cmd = Utf8ToWide(commandLine);
    std::wstring env = AskPassEnvironment(purpose, savedPassword);
    AllowSetForegroundWindow(ASFW_ANY);  // so that a password box can come to the front
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(
        nullptr, cmd.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
        env.empty() ? nullptr : env.data(), nullptr, &si.StartupInfo, &pi);
    const DWORD err = GetLastError();
    DeleteProcThreadAttributeList(attrs);
    for (HANDLE theirs : {inRead, outWrite, errWrite}) CloseHandle(theirs);
    if (!ok) {
        error = err == ERROR_FILE_NOT_FOUND
                    ? "ssh.exe wasn't found. Install the OpenSSH client from Windows' optional features."
                    : "Couldn't start ssh: " + WideToUtf8(LastErrorMessage(err));
        return false;
    }
    HANDLE newJob = CreateJobObjectW(nullptr, nullptr);
    if (newJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(newJob, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        AssignProcessToJobObject(newJob, pi.hProcess);
    }
    {
        // The connection may be closing already: then its destructor, which ends ssh, may have looked before ssh was
        // there, and ssh ends here instead (or it would keep the worker, and the destructor's join, waiting on it).
        std::lock_guard<std::mutex> lock(mutex);
        job = newJob;
        process = pi.hProcess;
        if (stopping) TerminateProcess(pi.hProcess, 1);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    // ssh's messages, such as a refused login, say why the connection failed.
    errorReader = std::thread([this] {
        std::string pending;
        char buf[1024];
        DWORD n = 0;
        while (ReadFile(errors, buf, sizeof(buf), &n, nullptr) && n > 0) Guarded("Reading ssh's messages", [&] {
            pending.append(buf, n);
            for (size_t nl; (nl = pending.find('\n')) != std::string::npos; pending.erase(0, nl + 1)) {
                const SshLogLine l = ClassifySshLine(pending.substr(0, nl));
                if (l.kind == SshLogLine::Error || l.kind == SshLogLine::Fatal) {
                    std::lock_guard<std::mutex> lock(mutex);
                    sshError = l.message;
                }
            }
        });
    });
    return true;
}

// Why the connection stopped: what ssh said, once it has finished saying it, or else `fallback`.
std::string SftpConnection::Impl::Failure(const std::string& fallback) {
    if (process) WaitForSingleObject(process, 3000);
    if (errorReader.joinable() && process && WaitForSingleObject(process, 0) == WAIT_OBJECT_0) errorReader.join();
    std::lock_guard<std::mutex> lock(mutex);
    return sshError.empty() ? fallback : sshError;
}

SftpConnection::SftpConnection(std::string commandLine, std::function<void()> wake, std::string purpose,
                               std::string savedPassword)
    : impl_(std::make_unique<Impl>()) {
    impl_->purpose = std::move(purpose);
    impl_->savedPassword = std::move(savedPassword);
    impl_->commandLine = std::move(commandLine);
    impl_->wake = std::move(wake);
    impl_->worker = std::thread([this] {
        Impl& m = *impl_;
        std::string connectError;
        std::unique_ptr<PipeTransport> transport;
        std::unique_ptr<SftpClient> client;
        std::string why;
        const bool tried = Guarded("Connecting for files", [&] {
            if (!m.Launch(connectError)) return;
            transport = std::make_unique<PipeTransport>(m.toSsh, m.fromSsh);
            client = std::make_unique<SftpClient>(*transport);
            std::string home;
            if (client->Init(connectError) && client->RealPath(".", home, connectError)) {
                std::lock_guard<std::mutex> lock(m.mutex);
                m.finished.push_back({[this, home](bool, const std::string&) {
                                          home_ = home;
                                          connected_ = true;
                                      },
                                      {true, {}}});
            } else {
                connectError = m.Failure(connectError);
            }
        }, &why);
        if (!tried) connectError = "An unexpected error: " + why;
        if (!connectError.empty() && !m.stopping) LogError(m.purpose, connectError);
        if (m.wake) m.wake();
        for (;;) {
            std::pair<Job, Done> next;
            {
                std::unique_lock<std::mutex> lock(m.mutex);
                m.ready.wait(lock, [&] { return m.stopping || !m.queue.empty(); });
                if (m.stopping) return;
                next = std::move(m.queue.front());
                m.queue.pop_front();
            }
            cancel_ = false;
            busy_ = true;
            std::string error = connectError;
            bool ok = false;
            if (connectError.empty()) {
                if (!Guarded(m.purpose.c_str(), [&] { ok = next.first(*client, error); }, &why)) {
                    ok = false;
                    error = "It stopped because of an unexpected error: " + why;
                } else if (!ok && !cancel_ && !m.stopping && error.find("ancelled") == std::string::npos) {
                    LogError(m.purpose, error);
                }
                if (!ok && error == kClosed) {
                    connectError = m.Failure(kClosed);  // and so for every later job
                    error = connectError;
                }
            }
            busy_ = false;
            {
                std::lock_guard<std::mutex> lock(m.mutex);
                m.finished.push_back({std::move(next.second), {ok, error}});
            }
            if (m.wake) m.wake();
        }
    });
}

void SftpConnection::Abort() {
    Impl& m = *impl_;
    {
        // Under the lock that Launch publishes ssh with: either ssh is seen here, or Launch sees `stopping`.
        std::lock_guard<std::mutex> lock(m.mutex);
        m.stopping = true;
        // Ending ssh ends any read or write the worker is waiting in.
        if (m.job) TerminateJobObject(m.job, 1);
        if (m.process) TerminateProcess(m.process, 1);
    }
    cancel_ = true;
    m.ready.notify_all();
}

SftpConnection::~SftpConnection() {
    Abort();
    Impl& m = *impl_;
    if (m.worker.joinable()) m.worker.join();
    if (m.errorReader.joinable()) m.errorReader.join();
    for (HANDLE h : {m.process, m.job, m.toSsh, m.fromSsh, m.errors})
        if (h) ::CloseHandle(h);
}

void SftpConnection::Queue(Job job, Done done) {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->queue.push_back({std::move(job), std::move(done)});
    }
    impl_->ready.notify_one();
}

bool SftpConnection::RunAndWait(Job job, std::string& error, unsigned long timeoutMs) {
    struct Result {
        HANDLE finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        std::mutex mutex;
        bool ran = false, ok = false;
        std::string error;
        ~Result() { ::CloseHandle(finished); }
    };
    // Set when the job is let go, which it is whether it ran, was skipped because the connection failed, or the
    // connection closed first. So the wait always ends.
    struct Signal {
        std::shared_ptr<Result> result;
        ~Signal() { SetEvent(result->finished); }
    };
    auto result = std::make_shared<Result>();
    auto signal = std::make_shared<Signal>();  // not from a copy, whose end would set the event at once
    signal->result = result;
    Queue(
        [job = std::move(job), signal](SftpClient& client, std::string& e) {
            const bool ok = job(client, e);
            std::lock_guard<std::mutex> lock(signal->result->mutex);
            signal->result->ran = true;
            signal->result->ok = ok;
            signal->result->error = e;
            return ok;
        },
        nullptr);
    signal.reset();
    if (WaitForSingleObject(result->finished, timeoutMs) != WAIT_OBJECT_0) {
        error = "The connection is busy.";
        return false;
    }
    std::lock_guard<std::mutex> lock(result->mutex);
    if (!result->ran) {
        error = "The connection isn't open.";
        return false;
    }
    error = result->error;
    return result->ok;
}

void SftpConnection::Poll() {
    std::vector<std::pair<Done, std::pair<bool, std::string>>> finished;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        finished.swap(impl_->finished);
    }
    for (auto& [done, result] : finished)
        if (done) done(result.first, result.second);
}

#endif  // _WIN32

}  // namespace tn
