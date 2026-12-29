// Timestamped session audit logging (audit.jsonl) and asciicast recording file paths, with secrets masked out of
// recorded commands before anything reaches disk.
#pragma once

#include <cstdint>
#include <ctime>
#include <string>

namespace tn {

struct AuditEvent {
    std::string timestamp;  // ISO-8601 UTC ("2026-12-06T12:34:56Z"); filled with current time when empty
    std::string type;       // "session_start", "session_end", "command", "recording_start", "recording_stop"
    uint64_t sessionId = 0;
    std::string profile;
    std::string kind;
    std::string cwd;
    bool elevated = false;
    std::string detail;     // command text (redacted) or recording file path
    int exitCode = 0;
    bool hasExitCode = false;
};

// Formats a Unix timestamp as ISO-8601 UTC ("YYYY-MM-DDTHH:MM:SSZ").
std::string FormatAuditTimestamp(std::time_t now);

// Serializes an audit event to a single JSON line; commands have secrets masked via RedactSecrets.
std::string FormatAuditLine(const AuditEvent& ev);

// Resolves `logDir` (or %USERPROFILE%\Documents\Termi-nous Logs when empty).
std::wstring ResolveLogsDirectory(const std::string& logDir);

// Whether a program is asking for a password, or something like it, at the end of `line`: what is typed there isn't
// written down.
bool AsksForSecret(const std::string& line);

// Path to audit.jsonl inside the resolved logs directory.
std::wstring ResolveAuditLogPath(const std::string& logDir);

// Builds a unique .cast recording file path inside `logDir` for `sessionId` and `profileName`.
std::wstring MakeRecordingPath(const std::string& logDir, uint64_t sessionId, const std::string& profileName,
                               std::time_t now = 0);

// Appends one JSONL audit event to `filePath` (creating parent directories if needed), thread-safely.
bool AppendAuditLine(const std::wstring& filePath, const AuditEvent& ev, std::string* error = nullptr);

// Convenience: appends to ResolveAuditLogPath(logDir).
bool AppendAuditEvent(const std::string& logDir, const AuditEvent& ev, std::string* error = nullptr);

}  // namespace tn
