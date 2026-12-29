#include "PrSync.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>

#include "Json.h"

namespace tn::prsync {

namespace {

std::string Trim(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n'))
        s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
        s.pop_back();
    return s;
}

std::string ToLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

PrFileStatus StatusFromString(const std::string& raw) {
    const std::string s = ToLowerAscii(raw);
    if (s == "added" || s == "a") return PrFileStatus::Added;
    if (s == "modified" || s == "changed" || s == "m" || s == "t") return PrFileStatus::Modified;
    if (s == "removed" || s == "deleted" || s == "d") return PrFileStatus::Deleted;
    if (s == "renamed" || s == "copied" || (!s.empty() && (s[0] == 'r' || s[0] == 'c'))) return PrFileStatus::Renamed;
    return PrFileStatus::Modified;
}

void DeduplicateEntries(std::vector<PrFileEntry>& entries) {
    std::vector<PrFileEntry> unique;
    unique.reserve(entries.size());
    std::map<std::string, size_t> indexByPath;
    for (PrFileEntry& e : entries) {
        if (e.path.empty()) continue;
        auto it = indexByPath.find(e.path);
        if (it == indexByPath.end()) {
            indexByPath[e.path] = unique.size();
            unique.push_back(std::move(e));
        } else {
            // Later status wins (e.g. modified after added).
            unique[it->second].status = e.status;
        }
    }
    entries = std::move(unique);
}

// --- Portable FIPS 180-4 SHA-256 ---
class Sha256 {
public:
    Sha256() { Reset(); }

    void Reset() {
        state_ = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                  0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
        bitLen_ = 0;
        bufLen_ = 0;
    }

    void Update(const uint8_t* data, size_t len) {
        for (size_t i = 0; i < len; ++i) {
            buf_[bufLen_++] = data[i];
            if (bufLen_ == 64) {
                Transform(buf_.data());
                bitLen_ += 512;
                bufLen_ = 0;
            }
        }
    }

    std::string FinalHex() {
        bitLen_ += static_cast<uint64_t>(bufLen_) * 8;
        buf_[bufLen_++] = 0x80;
        if (bufLen_ > 56) {
            while (bufLen_ < 64) buf_[bufLen_++] = 0;
            Transform(buf_.data());
            bufLen_ = 0;
        }
        while (bufLen_ < 56) buf_[bufLen_++] = 0;
        for (int i = 7; i >= 0; --i) buf_[bufLen_++] = static_cast<uint8_t>((bitLen_ >> (i * 8)) & 0xFFu);
        Transform(buf_.data());

        static constexpr char kHex[] = "0123456789abcdef";
        std::string out(64, '0');
        for (size_t i = 0; i < 8; ++i) {
            const uint32_t v = state_[i];
            out[i * 8 + 0] = kHex[(v >> 28) & 0xFu];
            out[i * 8 + 1] = kHex[(v >> 24) & 0xFu];
            out[i * 8 + 2] = kHex[(v >> 20) & 0xFu];
            out[i * 8 + 3] = kHex[(v >> 16) & 0xFu];
            out[i * 8 + 4] = kHex[(v >> 12) & 0xFu];
            out[i * 8 + 5] = kHex[(v >> 8) & 0xFu];
            out[i * 8 + 6] = kHex[(v >> 4) & 0xFu];
            out[i * 8 + 7] = kHex[v & 0xFu];
        }
        return out;
    }

private:
    static uint32_t RotR(uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); }

    void Transform(const uint8_t block[64]) {
        static constexpr uint32_t k[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

        uint32_t w[64]{};
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) | (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 8) | static_cast<uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = RotR(w[i - 15], 7) ^ RotR(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = RotR(w[i - 2], 17) ^ RotR(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
        uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = RotR(e, 6) ^ RotR(e, 11) ^ RotR(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = h + S1 + ch + k[i] + w[i];
            const uint32_t S0 = RotR(a, 2) ^ RotR(a, 13) ^ RotR(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = S0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::array<uint32_t, 8> state_{};
    std::array<uint8_t, 64> buf_{};
    uint64_t bitLen_ = 0;
    size_t bufLen_ = 0;
};

bool IsHex64(const std::string& s) {
    if (s.size() != 64) return false;
    for (unsigned char c : s) {
        if (!std::isxdigit(c)) return false;
    }
    return true;
}

}  // namespace

const char* PrStatusLabel(PrFileStatus status) {
    switch (status) {
        case PrFileStatus::Added: return "Added";
        case PrFileStatus::Modified: return "Modified";
        case PrFileStatus::Deleted: return "Deleted";
        case PrFileStatus::Renamed: return "Renamed";
        case PrFileStatus::Unknown: return "File";
    }
    return "File";
}

const char* SyncStateLabel(SyncState state) {
    switch (state) {
        case SyncState::NewOnRemote: return "New";
        case SyncState::Changed: return "Changed";
        case SyncState::Unchanged: return "Unchanged";
        case SyncState::DeletedInPr: return "Deleted in PR";
        case SyncState::MissingLocal: return "Missing locally";
    }
    return "Unknown";
}

std::string NormalizeRelativePath(const std::string& raw) {
    std::string s = Trim(raw);
    if (s.empty()) return {};
    // Unquote if wrapped in double quotes (e.g. git quoted paths or pasted paths).
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    if (s.empty()) return {};

    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F) return {};
    }
    // Reject absolute POSIX paths, UNC paths, and Windows drive paths (e.g. C:\foo).
    if (s.front() == '/' || s.front() == '\\') return {};
    if (s.size() >= 2 && std::isalpha(static_cast<unsigned char>(s[0])) && s[1] == ':') return {};

    for (char& c : s) {
        if (c == '\\') c = '/';
    }

    std::vector<std::string> parts;
    size_t pos = 0;
    while (pos <= s.size()) {
        const size_t slash = s.find('/', pos);
        const std::string seg = s.substr(pos, slash == std::string::npos ? std::string::npos : slash - pos);
        if (seg == "..") return {};  // reject path traversal
        if (!seg.empty() && seg != ".") parts.push_back(seg);
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    if (parts.empty()) return {};

    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) out.push_back('/');
        out += parts[i];
    }
    return out;
}

std::string ValidatePrSource(const std::string& raw) {
    const std::string s = Trim(raw);
    if (s.empty()) return "Enter a pull request number/URL or a Git base branch.";
    if (s.front() == '-') return "The PR or Git reference cannot start with '-'.";
    for (unsigned char c : s) {
        if (c <= 0x20 || c == 0x7F) return "The PR or Git reference cannot contain spaces or control characters.";
        if (c == ';' || c == '|' || c == '&' || c == '$' || c == '`' || c == '<' || c == '>' || c == '"' || c == '\'')
            return "The PR or Git reference contains an unsupported character.";
    }
    return {};
}

std::vector<PrFileEntry> ParseGhPrFilesJson(const std::string& jsonText, std::string* error) {
    std::vector<PrFileEntry> out;
    Json root;
    std::string parseErr;
    if (!Json::Parse(jsonText, root, &parseErr)) {
        if (error) *error = "Invalid JSON in PR file list: " + parseErr;
        return out;
    }

    const Json* filesArr = nullptr;
    if (root.isArray()) {
        filesArr = &root;
    } else if (root.isObject() && root["files"].isArray()) {
        filesArr = &root["files"];
    } else {
        if (error) *error = "Expected a JSON array or an object with a \"files\" array.";
        return out;
    }

    for (size_t i = 0; i < filesArr->size(); ++i) {
        const Json& item = filesArr->at(i);
        if (!item.isObject()) continue;
        std::string rawPath = item["path"].asString();
        if (rawPath.empty()) rawPath = item["filename"].asString();
        const std::string norm = NormalizeRelativePath(rawPath);
        if (norm.empty()) continue;

        PrFileEntry entry;
        entry.path = norm;
        const std::string st = item["status"].asString();
        if (!st.empty()) {
            entry.status = StatusFromString(st);
        } else {
            // `gh pr view --json files` provides path/additions/deletions without status on some versions.
            entry.status = PrFileStatus::Modified;
        }
        out.push_back(std::move(entry));
    }
    DeduplicateEntries(out);
    return out;
}

std::vector<PrFileEntry> ParseGitNameStatus(const std::string& text) {
    std::vector<PrFileEntry> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty()) continue;
        const size_t sep = line.find_first_of("\t ");
        if (sep == std::string::npos) continue;
        const std::string code = line.substr(0, sep);
        std::string rest = Trim(line.substr(sep + 1));
        if (code.empty() || rest.empty()) continue;

        const char lead = static_cast<char>(std::toupper(static_cast<unsigned char>(code[0])));
        if (!(lead == 'A' || lead == 'M' || lead == 'D' || lead == 'R' || lead == 'C' || lead == 'T' || lead == 'U'))
            continue;

        std::string target = rest;
        if (lead == 'R' || lead == 'C') {
            // Format: R100\told_path\tnew_path
            const size_t tab = rest.find('\t');
            if (tab != std::string::npos) target = Trim(rest.substr(tab + 1));
        }
        const std::string norm = NormalizeRelativePath(target);
        if (norm.empty()) continue;
        out.push_back({norm, StatusFromString(code)});
    }
    DeduplicateEntries(out);
    return out;
}

std::vector<PrFileEntry> ParsePlainFileList(const std::string& text) {
    std::vector<PrFileEntry> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty() || line.front() == '#') continue;
        const std::string norm = NormalizeRelativePath(line);
        if (!norm.empty()) out.push_back({norm, PrFileStatus::Modified});
    }
    DeduplicateEntries(out);
    return out;
}

std::vector<PrFileEntry> ParsePrFileList(const std::string& text, std::string* error) {
    const std::string trimmed = Trim(text);
    if (trimmed.empty()) return {};
    if (trimmed.front() == '{' || trimmed.front() == '[') return ParseGhPrFilesJson(trimmed, error);

    // Heuristic: if non-empty lines match git --name-status (`<status>\t<path>`), parse as git name-status.
    bool looksLikeGit = false;
    {
        std::istringstream in(trimmed);
        std::string line;
        while (std::getline(in, line)) {
            line = Trim(line);
            if (line.empty()) continue;
            const size_t tab = line.find('\t');
            if (tab >= 1 && tab <= 4) {
                const char lead = static_cast<char>(std::toupper(static_cast<unsigned char>(line[0])));
                if (lead == 'A' || lead == 'M' || lead == 'D' || lead == 'R' || lead == 'C' || lead == 'T')
                    looksLikeGit = true;
            }
            break;
        }
    }
    if (looksLikeGit) return ParseGitNameStatus(trimmed);
    return ParsePlainFileList(trimmed);
}

std::string ComputeSha256Hex(const void* data, size_t size) {
    Sha256 hasher;
    if (data && size > 0) hasher.Update(static_cast<const uint8_t*>(data), size);
    return hasher.FinalHex();
}

bool ComputeFileSha256Hex(const std::filesystem::path& file, std::string& hexOut, std::string* error) {
    hexOut.clear();
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        if (error) *error = "Could not open local file for hashing.";
        return false;
    }
    Sha256 hasher;
    std::array<uint8_t, 65536> buf{};
    while (in) {
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        const std::streamsize got = in.gcount();
        if (got > 0) hasher.Update(buf.data(), static_cast<size_t>(got));
    }
    if (!in.eof()) {
        if (error) *error = "Failed reading local file for hashing.";
        return false;
    }
    hexOut = hasher.FinalHex();
    return true;
}

std::map<std::string, std::string> ParseSha256SumOutput(const std::string& output, const std::string& remoteBase) {
    std::map<std::string, std::string> out;
    std::string prefix = remoteBase;
    while (prefix.size() > 1 && prefix.back() == '/') prefix.pop_back();
    if (!prefix.empty() && prefix != "/") prefix.push_back('/');

    std::istringstream in(output);
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.size() < 67) continue;
        // GNU sha256sum may prepend '\' if filename had escapes; skip leading '\'.
        size_t start = (line[0] == '\\') ? 1 : 0;
        if (line.size() < start + 66) continue;
        const std::string hash = ToLowerAscii(line.substr(start, 64));
        if (!IsHex64(hash)) continue;
        if (line[start + 64] != ' ') continue;
        size_t pathStart = start + 65;
        if (pathStart < line.size() && (line[pathStart] == ' ' || line[pathStart] == '*')) ++pathStart;
        std::string p = line.substr(pathStart);
        if (!prefix.empty() && p.rfind(prefix, 0) == 0) p = p.substr(prefix.size());
        const std::string norm = NormalizeRelativePath(p);
        if (!norm.empty()) out[norm] = hash;
    }
    return out;
}

bool PlainRemotePath(const std::string& path) {
    return !path.empty() && std::all_of(path.begin(), path.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) && static_cast<unsigned char>(c) < 0x80 ||
               std::string("/._-+@~ ").find(c) != std::string::npos;
    });
}

std::string JoinRemotePath(const std::string& remoteBase, const std::string& relPath) {
    const std::string norm = NormalizeRelativePath(relPath);
    if (norm.empty()) return {};
    std::string base = Trim(remoteBase);
    if (base.empty() || base == ".") return norm;
    while (base.size() > 1 && base.back() == '/') base.pop_back();
    if (base == "/") return "/" + norm;
    return base + "/" + norm;
}

std::vector<std::string> RemoteParentDirs(const std::string& remoteBase, const std::string& relPath) {
    std::vector<std::string> dirs;
    const std::string norm = NormalizeRelativePath(relPath);
    if (norm.empty()) return dirs;
    size_t pos = 0;
    while (true) {
        const size_t slash = norm.find('/', pos);
        if (slash == std::string::npos) break;
        const std::string sub = norm.substr(0, slash);
        dirs.push_back(JoinRemotePath(remoteBase, sub));
        pos = slash + 1;
    }
    return dirs;
}

std::vector<PrDiffRow> ComputePrSshDiff(const std::vector<PrFileEntry>& prFiles,
                                        const std::map<std::string, LocalFileInfo>& localFiles,
                                        const std::map<std::string, RemoteFileInfo>& remoteFiles) {
    std::vector<PrDiffRow> rows;
    rows.reserve(prFiles.size());
    for (const PrFileEntry& entry : prFiles) {
        if (entry.path.empty()) continue;
        PrDiffRow row;
        row.path = entry.path;
        row.prStatus = entry.status;

        auto lit = localFiles.find(entry.path);
        if (lit != localFiles.end()) row.local = lit->second;
        auto rit = remoteFiles.find(entry.path);
        if (rit != remoteFiles.end()) row.remote = rit->second;

        if (entry.status == PrFileStatus::Deleted) {
            row.state = SyncState::DeletedInPr;
            row.selected = false;
            row.detail = row.remote.exists ? "Deleted in PR (still present on remote; skipped)"
                                           : "Deleted in PR (absent on remote)";
        } else if (!row.local.exists) {
            row.state = SyncState::MissingLocal;
            row.selected = false;
            row.detail = "Not found in local repository folder";
        } else if (!row.remote.exists) {
            row.state = SyncState::NewOnRemote;
            row.selected = true;
            row.detail = "Missing on remote SSH host";
        } else if (!row.local.sha256.empty() && !row.remote.sha256.empty()) {
            if (ToLowerAscii(row.local.sha256) == ToLowerAscii(row.remote.sha256)) {
                row.state = SyncState::Unchanged;
                row.selected = false;
                row.detail = "Identical (SHA-256 match)";
            } else {
                row.state = SyncState::Changed;
                row.selected = true;
                row.detail = "Content differs (SHA-256)";
            }
        } else if (row.local.size != row.remote.size) {
            row.state = SyncState::Changed;
            row.selected = true;
            row.detail = "Size differs (" + std::to_string(row.local.size) + " vs " +
                         std::to_string(row.remote.size) + " B)";
        } else if (row.local.mtime > static_cast<int64_t>(row.remote.mtime) + 2) {
            row.state = SyncState::Changed;
            row.selected = true;
            row.detail = "Local file is newer than remote";
        } else {
            row.state = SyncState::Unchanged;
            row.selected = false;
            row.detail = "Same size & up to date";
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<std::string> SelectFilesToUpload(const std::vector<PrDiffRow>& rows) {
    std::vector<std::string> out;
    for (const PrDiffRow& r : rows) {
        if (r.selected && (r.state == SyncState::NewOnRemote || r.state == SyncState::Changed))
            out.push_back(r.path);
    }
    return out;
}

}  // namespace tn::prsync
