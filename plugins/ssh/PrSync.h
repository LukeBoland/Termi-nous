// PR file list vs remote SSH file list diffing and selective changed-file upload planning.
// Portable core logic: parses GitHub PR JSON (`gh pr view --json files` or GitHub REST `/pulls/<n>/files`),
// `git diff --name-status`, or plain newline file lists; normalizes and validates relative paths against traversal;
// computes portable SHA-256 digests; compares local vs remote file metadata/hashes; and selects only changed/new files.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace tn::prsync {

enum class PrFileStatus {
    Added,
    Modified,
    Deleted,
    Renamed,
    Unknown,
};

struct PrFileEntry {
    std::string path;  // normalized POSIX relative path (never starts with '/' or contains '..')
    PrFileStatus status = PrFileStatus::Modified;

    bool operator==(const PrFileEntry&) const = default;
};

struct LocalFileInfo {
    bool exists = false;
    uint64_t size = 0;
    int64_t mtime = 0;    // seconds since Unix epoch
    std::string sha256;   // lowercase 64-char hex, optional
};

struct RemoteFileInfo {
    bool exists = false;
    uint64_t size = 0;
    uint32_t mtime = 0;   // seconds since Unix epoch
    std::string sha256;   // lowercase 64-char hex, optional
};

enum class SyncState {
    NewOnRemote,
    Changed,
    Unchanged,
    DeletedInPr,
    MissingLocal,
};

struct PrDiffRow {
    std::string path;
    PrFileStatus prStatus = PrFileStatus::Modified;
    SyncState state = SyncState::Unchanged;
    LocalFileInfo local;
    RemoteFileInfo remote;
    bool selected = false;  // true by default only for NewOnRemote and Changed
    std::string detail;
};

const char* PrStatusLabel(PrFileStatus status);
const char* SyncStateLabel(SyncState state);

// Normalizes a relative repository path to POSIX '/' form. Returns empty string if the path is empty, absolute,
// has a Windows drive letter, contains control characters, or attempts '..' traversal.
std::string NormalizeRelativePath(const std::string& raw);

// Validates a PR number/URL or git base ref before passing to `gh` or `git`. Returns empty string if safe.
std::string ValidatePrSource(const std::string& ref);

// Parses `gh pr view <n> --json files` (object with "files": [...]) or GitHub REST API `/pulls/<n>/files` (array).
std::vector<PrFileEntry> ParseGhPrFilesJson(const std::string& jsonText, std::string* error = nullptr);

// Parses `git diff --name-status` output (A/M/D/R/C/T lines).
std::vector<PrFileEntry> ParseGitNameStatus(const std::string& text);

// Parses a plain newline-separated list of relative file paths (skipping blank lines and '#' comments).
std::vector<PrFileEntry> ParsePlainFileList(const std::string& text);

// Auto-detects JSON, git --name-status, or plain file list and returns deduplicated normalized entries.
std::vector<PrFileEntry> ParsePrFileList(const std::string& text, std::string* error = nullptr);

// Portable FIPS 180-4 SHA-256 returning lowercase 64-char hex.
std::string ComputeSha256Hex(const void* data, size_t size);
bool ComputeFileSha256Hex(const std::filesystem::path& file, std::string& hexOut, std::string* error = nullptr);

// Parses standard `sha256sum` / `shasum -a 256` output into map<normalizedRelPath, lowercaseSha256>.
// If `remoteBase` is non-empty and a line's path starts with `remoteBase/`, strips the prefix first.
std::map<std::string, std::string> ParseSha256SumOutput(const std::string& output, const std::string& remoteBase = {});

// Safely joins a remote base folder and a normalized relative path using POSIX '/'.
// Whether a remote path means only itself to any server's shell. The quoting is a POSIX shell's, but a Windows server's
// shell is cmd or PowerShell: a path with anything else in it isn't put on a command line.
bool PlainRemotePath(const std::string& path);

std::string JoinRemotePath(const std::string& remoteBase, const std::string& relPath);

// Returns all intermediate remote parent directories (shallowest first) needed for `relPath` under `remoteBase`.
std::vector<std::string> RemoteParentDirs(const std::string& remoteBase, const std::string& relPath);

// Computes the diff rows between PR files, local working tree metadata, and remote SSH metadata/hashes.
// Automatically marks only NewOnRemote and Changed files as selected for upload.
std::vector<PrDiffRow> ComputePrSshDiff(const std::vector<PrFileEntry>& prFiles,
                                        const std::map<std::string, LocalFileInfo>& localFiles,
                                        const std::map<std::string, RemoteFileInfo>& remoteFiles);

// Returns the normalized relative paths of rows currently selected and eligible for upload.
std::vector<std::string> SelectFilesToUpload(const std::vector<PrDiffRow>& rows);

}  // namespace tn::prsync
