#include "AuditLog.h"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <mutex>

#include "Json.h"
#include "Secrets.h"
#include "Utf.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#endif

namespace tn {

namespace {

std::mutex g_auditMutex;

std::string SanitizeSlug(const std::string& name) {
    std::string out;
    out.reserve(std::min<size_t>(name.size(), 40));
    bool lastDash = true;
    for (unsigned char c : name) {
        if (std::isalnum(c)) {
            out.push_back(static_cast<char>(std::tolower(c)));
            lastDash = false;
        } else if (!lastDash && out.size() < 40) {
            out.push_back('-');
            lastDash = true;
        }
        if (out.size() >= 40) break;
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out.empty() ? "session" : out;
}

}  // namespace

std::string FormatAuditTimestamp(std::time_t now) {
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

std::string FormatAuditLine(const AuditEvent& ev) {
    Json j = Json::MakeObject();
    j.set("ts", ev.timestamp.empty() ? FormatAuditTimestamp(std::time(nullptr)) : ev.timestamp);
    j.set("event", ev.type);
    j.set("session", static_cast<double>(ev.sessionId));
    if (!ev.profile.empty()) j.set("profile", ev.profile);
    if (!ev.kind.empty()) j.set("kind", ev.kind);
    if (!ev.cwd.empty()) j.set("cwd", ev.cwd);
    if (ev.elevated) j.set("elevated", true);
    if (!ev.detail.empty()) {
        std::string detail = ev.detail;
        if (ev.type == "command") detail = RedactSecrets(detail);
        j.set(ev.type == "command" ? "command" : "path", std::move(detail));
    }
    if (ev.hasExitCode) j.set("exitCode", ev.exitCode);
    return j.Dump(0);
}

std::wstring ResolveLogsDirectory(const std::string& logDir) {
    if (!logDir.empty()) return Utf8ToWide(logDir);
#ifdef _WIN32
    PWSTR docs = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs))) {
        std::wstring dir = std::wstring(docs) + L"\\Termi-nous Logs";
        CoTaskMemFree(docs);
        return dir;
    }
#endif
    return L".\\logs";
}

bool AsksForSecret(const std::string& line) {
    std::string s;
    for (char c : line) s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    while (!s.empty() && s.back() == ' ') s.pop_back();
    // It ends in a colon (or the wide one Chinese and Japanese use), as a shell's prompt doesn't.
    if (s.empty() || (s.back() != ':' && !(s.size() >= 3 && s.compare(s.size() - 3, 3, "\xEF\xBC\x9A") == 0))) return false;
    for (const char* word : {"password", "passphrase", "passcode", "passwort", "kennwort", "mot de passe", "contrase", "senha", "wachtwoord",
                             "has\xC5\x82o", "\xD0\xBF\xD0\xB0\xD1\x80\xD0\xBE\xD0\xBB\xD1\x8C", "\xE5\xAF\x86\xE7\xA0\x81",
                             "\xE3\x83\x91\xE3\x82\xB9\xE3\x83\xAF\xE3\x83\xBC\xE3\x83\x89", "verification code", "one-time code", "pin",
                             "token", "secret"}) {
        const size_t at = s.rfind(word);
        if (at == std::string::npos) continue;
        // A whole word: "shipping:" doesn't ask for a PIN.
        const auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
        if (std::string(word) == "pin" && ((at > 0 && letter(s[at - 1])) || (at + 3 < s.size() && letter(s[at + 3])))) continue;
        return true;
    }
    return false;
}

std::wstring ResolveAuditLogPath(const std::string& logDir) {
    const std::filesystem::path dir(ResolveLogsDirectory(logDir));
    return (dir / L"audit.jsonl").wstring();
}

std::wstring MakeRecordingPath(const std::string& logDir, uint64_t sessionId, const std::string& profileName,
                               std::time_t now) {
    if (now == 0) now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    char ts[32];
    std::strftime(ts, sizeof(ts), "%Y%m%d-%H%M%S", &tm);
    const std::filesystem::path dir(ResolveLogsDirectory(logDir));
    const std::wstring base = L"session-" + std::to_wstring(sessionId) + L"-" + Utf8ToWide(SanitizeSlug(profileName)) +
                              L"-" + Utf8ToWide(ts);
    std::error_code ec;
    std::filesystem::path candidate = dir / (base + L".cast");
    for (int n = 2; n < 100 && std::filesystem::exists(candidate, ec); ++n) {
        candidate = dir / (base + L"-" + std::to_wstring(n) + L".cast");
    }
    return candidate.wstring();
}

bool AppendAuditLine(const std::wstring& filePath, const AuditEvent& ev, std::string* error) {
    if (filePath.empty()) {
        if (error) *error = "No audit log path.";
        return false;
    }
    const std::string line = FormatAuditLine(ev);
    std::lock_guard<std::mutex> lock(g_auditMutex);
    std::error_code ec;
    const std::filesystem::path p(filePath);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::app);
    if (!out) {
        if (error) *error = "Couldn't open audit log file.";
        return false;
    }
    out.write(line.data(), static_cast<std::streamsize>(line.size()));
    out.put('\n');
    out.flush();
    if (!out.good()) {
        if (error) *error = "Couldn't write audit log entry.";
        return false;
    }
    return true;
}

bool AppendAuditEvent(const std::string& logDir, const AuditEvent& ev, std::string* error) {
    return AppendAuditLine(ResolveAuditLogPath(logDir), ev, error);
}

}  // namespace tn
