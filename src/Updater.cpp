#include "Updater.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <sstream>

#include "Json.h"

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <msi.h>
#include <shlobj.h>
#include <winhttp.h>

#include "Utf.h"
#include "Win32Common.h"

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "msi.lib")
#pragma comment(lib, "winhttp.lib")
#endif

namespace tn::update {

namespace {

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool StartsWithI(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() && Lower(s.substr(0, prefix.size())) == Lower(prefix);
}

bool EndsWithI(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && Lower(s.substr(s.size() - suffix.size())) == Lower(suffix);
}

bool IsHex(char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }

// The first run of exactly 64 hex digits in `text` from `from`, within `within` characters.
std::string FindSha256(const std::string& text, size_t from, size_t within) {
    const size_t end = std::min(text.size(), from + within);
    size_t i = from;
    while (i < end) {
        if (!IsHex(text[i])) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < text.size() && IsHex(text[j])) ++j;
        if (j - i == 64) return Lower(text.substr(i, 64));
        i = j;
    }
    return {};
}

}  // namespace

bool ParseVersion(const std::string& text, std::vector<int>& numbers, std::string& prerelease) {
    numbers.clear();
    prerelease.clear();
    size_t i = 0;
    while (i < text.size() && text[i] == ' ') ++i;
    if (i < text.size() && (text[i] == 'v' || text[i] == 'V')) ++i;
    for (;;) {
        if (i >= text.size() || !std::isdigit(static_cast<unsigned char>(text[i]))) return false;
        long value = 0;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
            value = value * 10 + (text[i] - '0');
            if (value > 1000000) return false;
            ++i;
        }
        numbers.push_back(static_cast<int>(value));
        if (i + 1 < text.size() && text[i] == '.' && std::isdigit(static_cast<unsigned char>(text[i + 1]))) {
            ++i;
            continue;
        }
        break;
    }
    // "-beta", " beta", "+build": a build's metadata doesn't count.
    std::string rest = text.substr(i);
    if (const size_t plus = rest.find('+'); plus != std::string::npos) rest.erase(plus);
    while (!rest.empty() && (rest.front() == '-' || rest.front() == ' ' || rest.front() == '.')) rest.erase(0, 1);
    while (!rest.empty() && rest.back() == ' ') rest.pop_back();
    prerelease = Lower(rest);
    return true;
}

int CompareVersions(const std::string& a, const std::string& b) {
    std::vector<int> na, nb;
    std::string pa, pb;
    const bool okA = ParseVersion(a, na, pa), okB = ParseVersion(b, nb, pb);
    if (!okA || !okB) return okA == okB ? 0 : (okA ? 1 : -1);
    for (size_t i = 0; i < std::max(na.size(), nb.size()); ++i) {
        const int x = i < na.size() ? na[i] : 0, y = i < nb.size() ? nb[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    if (pa == pb) return 0;
    if (pa.empty()) return 1;  // a release is newer than its prereleases
    if (pb.empty()) return -1;
    return pa < pb ? -1 : 1;
}

bool IsSha256Hex(const std::string& text) {
    return text.size() == 64 && std::all_of(text.begin(), text.end(), IsHex);
}

std::string FormatCheckTime(std::time_t when) {
    std::tm utc{};
#ifdef _WIN32
    if (gmtime_s(&utc, &when) != 0) return {};
#else
    if (!gmtime_r(&when, &utc)) return {};
#endif
    char text[32] = {};
    std::strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return text;
}

bool ParseCheckTime(const std::string& text, std::time_t& when) {
    // Exactly YYYY-MM-DDTHH:MM:SSZ.
    if (text.size() != 20 || text[4] != '-' || text[7] != '-' || text[10] != 'T' || text[13] != ':' ||
        text[16] != ':' || text[19] != 'Z')
        return false;
    for (size_t i : {0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15, 17, 18})
        if (!std::isdigit(static_cast<unsigned char>(text[i]))) return false;
    const auto num = [&](size_t at, size_t n) { return std::stoi(text.substr(at, n)); };
    std::tm utc{};
    utc.tm_year = num(0, 4) - 1900;
    utc.tm_mon = num(5, 2) - 1;
    utc.tm_mday = num(8, 2);
    utc.tm_hour = num(11, 2);
    utc.tm_min = num(14, 2);
    utc.tm_sec = num(17, 2);
    if (utc.tm_year < 70 || utc.tm_mon > 11 || utc.tm_mday < 1 || utc.tm_mday > 31 || utc.tm_hour > 23 ||
        utc.tm_min > 59 || utc.tm_sec > 60)
        return false;
#ifdef _WIN32
    when = _mkgmtime(&utc);
#else
    when = timegm(&utc);
#endif
    // A date that doesn't exist (February 30th) comes back as another.
    return when != static_cast<std::time_t>(-1) && FormatCheckTime(when) == text;
}

bool CheckDue(const std::string& lastCheck, std::time_t now) {
    std::time_t last = 0;
    if (!ParseCheckTime(lastCheck, last)) return true;
    const long long since = static_cast<long long>(now) - static_cast<long long>(last);
    return since >= kCheckIntervalSeconds || since < -kCheckIntervalSeconds;
}

bool TrustedDownloadUrl(const std::string& url) {
    const std::string prefix = std::string("https://github.com/") + kOwner + "/" + kRepo + "/releases/download/";
    if (url.compare(0, prefix.size(), prefix) != 0 || url.size() == prefix.size()) return false;
    if (url.find("..") != std::string::npos) return false;
    return std::none_of(url.begin() + static_cast<std::ptrdiff_t>(prefix.size()), url.end(), [](char c) {
        return static_cast<unsigned char>(c) <= ' ' || c == '?' || c == '#' || c == '\\' || c == '"' || c == '%';
    });
}

bool ParseLatestRelease(const std::string& json, Release& out, std::string& error) {
    out = {};
    Json root;
    if (!Json::Parse(json, root) || !root.isObject()) {
        error = "GitHub's answer couldn't be read.";
        return false;
    }
    if (root["draft"].asBool(false) || root["prerelease"].asBool(false)) {
        error = "The newest release is a draft or a prerelease.";
        return false;
    }
    out.tag = root["tag_name"].asString();
    std::vector<int> numbers;
    std::string prerelease;
    if (!ParseVersion(out.tag, numbers, prerelease)) {
        error = "The newest release's version (\"" + out.tag + "\") couldn't be read.";
        return false;
    }
    out.version = out.tag;
    if (!out.version.empty() && (out.version[0] == 'v' || out.version[0] == 'V')) out.version.erase(0, 1);
    out.name = root["name"].asString(out.tag);
    if (out.name.empty()) out.name = out.tag;
    out.notes = root["body"].asString();
    out.page = root["html_url"].asString();
    const Json& assets = root["assets"];
    for (size_t i = 0; assets.isArray() && i < assets.size(); ++i) {
        const Json& a = assets.at(i);
        const std::string name = a["name"].asString();
        if (!StartsWithI(name, "Termi-nous-") || !EndsWithI(name, "-win64.msi")) continue;
        // It becomes the downloaded file's name.
        if (name.size() > 100 || name.find_first_of("/\\:*?\"<>|%") != std::string::npos ||
            std::any_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < ' '; }))
            continue;
        out.assetName = name;
        out.assetUrl = a["browser_download_url"].asString();
        const double size = a["size"].asNumber(0);
        out.assetSize = size > 0 ? static_cast<uint64_t>(size) : 0;
        const std::string digest = a["digest"].asString();
        if (StartsWithI(digest, "sha256:") && IsSha256Hex(digest.substr(7))) out.sha256 = Lower(digest.substr(7));
        break;
    }
    if (out.assetName.empty()) {
        error = "The newest release (" + out.tag + ") has no Windows installer.";
        return false;
    }
    if (!TrustedDownloadUrl(out.assetUrl)) {
        error = "The installer's download isn't from this project's releases on GitHub.";
        return false;
    }
    if (out.assetSize == 0 || out.assetSize > kMaxInstallerBytes) {
        error = "The installer's size (" + std::to_string(out.assetSize) + " bytes) isn't believable.";
        return false;
    }
    if (out.sha256.empty()) {  // the notes give it, as "SHA-256: `...`"
        const std::string lowered = Lower(out.notes);
        for (size_t at = lowered.find("sha-256"); at != std::string::npos && out.sha256.empty();
             at = lowered.find("sha-256", at + 1))
            out.sha256 = FindSha256(out.notes, at + 7, 120);
    }
    if (out.sha256.empty()) {
        error = "The newest release doesn't give its installer's SHA-256, so the download couldn't be checked.";
        return false;
    }
    return true;
}

std::string NotesSummary(const std::string& markdown, size_t maxChars) {
    std::istringstream in(markdown);
    std::string line, out;
    bool blank = true;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t start = 0;
        while (start < line.size() && line[start] == '#') ++start;
        const bool heading = start > 0;
        while (start < line.size() && line[start] == ' ') ++start;
        std::string text;
        for (size_t i = start; i < line.size(); ++i) {
            if (line[i] == '`' || (line[i] == '*' && i + 1 < line.size() && line[i + 1] == '*')) {
                if (line[i] == '*') ++i;
                continue;
            }
            text += line[i];
        }
        if (heading && Lower(text) == "installer") break;  // its download details, not news
        if (text.empty()) {
            if (!blank && !out.empty()) out += "\n";
            blank = true;
            continue;
        }
        if (heading && !out.empty() && !blank) out += "\n";
        out += text + "\n";
        blank = false;
    }
    while (!out.empty() && out.back() == '\n') out.pop_back();
    if (out.size() > maxChars) {
        size_t cut = out.rfind('\n', maxChars);
        if (cut == std::string::npos || cut < maxChars / 2) cut = maxChars;
        // Not in the middle of a UTF-8 character.
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
        out = out.substr(0, cut) + "\n...";
    }
    return out;
}

#ifdef _WIN32

namespace {

struct Net {
    HINTERNET h = nullptr;
    Net() = default;
    Net(const Net&) = delete;
    Net& operator=(const Net&) = delete;
    ~Net() {
        if (h) WinHttpCloseHandle(h);
    }
};

std::string NetError(DWORD code) {
    switch (code) {
        case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "GitHub wasn't found (is the computer online?).";
        case ERROR_WINHTTP_CANNOT_CONNECT: return "GitHub couldn't be reached.";
        case ERROR_WINHTTP_TIMEOUT: return "GitHub took too long to answer.";
        case ERROR_WINHTTP_SECURE_FAILURE: return "The secure connection to GitHub failed.";
        case ERROR_WINHTTP_CONNECTION_ERROR: return "The connection to GitHub was lost.";
        case ERROR_WINHTTP_REDIRECT_FAILED: return "GitHub sent the download somewhere it couldn't be followed.";
        default: return "The request failed (WinHTTP error " + std::to_string(code) + ").";
    }
}

// An HTTPS GET of `url`, the answer's body given to `sink` a piece at a time (false from it stops). Redirects are
// followed, but never from HTTPS to HTTP.
bool HttpsGet(const std::string& url, const std::wstring& headers, const std::function<bool(const char*, size_t)>& sink,
              uint64_t& length, const std::atomic<bool>* cancel, std::string& error) {
    length = 0;
    const std::wstring wide = Utf8ToWide(url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t host[256] = {};
    std::wstring path(wide.size() + 1, L'\0');
    parts.lpszHostName = host;
    parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
    parts.lpszUrlPath = path.data();
    parts.dwUrlPathLength = static_cast<DWORD>(path.size());
    if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
        error = "Not an HTTPS address: " + url;
        return false;
    }
    path.resize(parts.dwUrlPathLength);
    Net session, connection, request;
    session.h = WinHttpOpen(L"Termi-nous-Updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        error = NetError(GetLastError());
        return false;
    }
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    if (!WinHttpSetOption(session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
        protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;  // before Windows 11, no TLS 1.3 here
        WinHttpSetOption(session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
    }
    WinHttpSetTimeouts(session.h, 15000, 15000, 15000, 60000);
    connection.h = WinHttpConnect(session.h, host, parts.nPort, 0);
    if (!connection.h) {
        error = NetError(GetLastError());
        return false;
    }
    request.h = WinHttpOpenRequest(connection.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                   WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!request.h) {
        error = NetError(GetLastError());
        return false;
    }
    // A revoked certificate is refused; one whose authority can't be asked just now isn't.
    DWORD revocation = WINHTTP_ENABLE_SSL_REVOCATION;
    BOOL ignoreOffline = TRUE;
    if (WinHttpSetOption(request.h, WINHTTP_OPTION_IGNORE_CERT_REVOCATION_OFFLINE, &ignoreOffline, sizeof(ignoreOffline)))
        WinHttpSetOption(request.h, WINHTTP_OPTION_ENABLE_FEATURE, &revocation, sizeof(revocation));
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    if (!WinHttpSendRequest(request.h, headers.c_str(), static_cast<DWORD>(headers.size()), WINHTTP_NO_REQUEST_DATA, 0, 0,
                            0) ||
        !WinHttpReceiveResponse(request.h, nullptr)) {
        error = NetError(GetLastError());
        return false;
    }
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
        if (status == 403 || status == 429) error = "GitHub is limiting requests from this network; try again later.";
        else if (status == 404) error = "GitHub has no release to offer.";
        else error = "GitHub answered with HTTP " + std::to_string(status) + ".";
        return false;
    }
    wchar_t lengthText[32] = {};
    size = sizeof(lengthText);
    if (WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lengthText, &size,
                            WINHTTP_NO_HEADER_INDEX))
        length = _wcstoui64(lengthText, nullptr, 10);
    std::vector<char> buffer(64 * 1024);
    for (;;) {
        if (cancel && *cancel) {
            error = "Stopped.";
            return false;
        }
        DWORD got = 0;
        if (!WinHttpReadData(request.h, buffer.data(), static_cast<DWORD>(buffer.size()), &got)) {
            error = NetError(GetLastError());
            return false;
        }
        if (got == 0) return true;
        if (!sink(buffer.data(), got)) return false;
    }
}

class Sha256 {
public:
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) alg_ = nullptr;
        else if (BCryptCreateHash(alg_, &hash_, nullptr, 0, nullptr, 0, 0) < 0) hash_ = nullptr;
    }
    ~Sha256() {
        if (hash_) BCryptDestroyHash(hash_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    }
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;
    bool ok() const { return hash_ != nullptr; }
    bool Add(const void* data, size_t size) {
        return hash_ && BCryptHashData(hash_, static_cast<PUCHAR>(const_cast<void*>(data)), static_cast<ULONG>(size), 0) >= 0;
    }
    std::string Hex() {
        unsigned char digest[32] = {};
        if (!hash_ || BCryptFinishHash(hash_, digest, sizeof(digest), 0) < 0) return {};
        static const char kDigits[] = "0123456789abcdef";
        std::string out;
        for (unsigned char b : digest) {
            out += kDigits[b >> 4];
            out += kDigits[b & 15];
        }
        return out;
    }

private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
};

std::wstring ModuleFolder() {
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    return std::filesystem::path(self).parent_path().wstring();
}

bool SameFolder(const std::wstring& a, const std::wstring& b) {
    if (a.empty() || b.empty()) return false;
    std::error_code ec;
    return std::filesystem::equivalent(a, b, ec) && !ec;
}

}  // namespace

namespace {
std::string& TestReleaseCheckUrl() {
    static std::string url;
    return url;
}
}  // namespace

std::string ReleaseCheckUrl() {
    if (!TestReleaseCheckUrl().empty()) return TestReleaseCheckUrl();
    return std::string("https://api.github.com/repos/") + kOwner + "/" + kRepo + "/releases/latest";
}

void SetReleaseCheckUrlForTests(const std::string& url) { TestReleaseCheckUrl() = url; }

bool FetchLatestRelease(Release& out, std::string& error) {
    const std::string url = ReleaseCheckUrl();
    std::string body;
    uint64_t length = 0;
    const bool ok = HttpsGet(
        url, L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n",
        [&](const char* data, size_t size) {
            if (body.size() + size > 4 * 1024 * 1024) return false;  // far more than any release's description
            body.append(data, size);
            return true;
        },
        length, nullptr, error);
    if (!ok) {
        if (error.empty()) error = "GitHub's answer was too long.";
        return false;
    }
    return ParseLatestRelease(body, out, error);
}

bool FileSha256(const std::wstring& path, std::string& hexLower, std::string& error) {
    hexLower.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "The installer couldn't be opened: " + WideToUtf8(LastErrorMessage(GetLastError()));
        return false;
    }
    Sha256 hash;
    std::vector<char> buffer(256 * 1024);
    bool ok = hash.ok();
    for (DWORD got = 0; ok;) {
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &got, nullptr)) ok = false;
        else if (got == 0) break;
        else ok = hash.Add(buffer.data(), got);
    }
    CloseHandle(file);
    if (ok) hexLower = hash.Hex();
    if (hexLower.empty()) {
        error = "The installer couldn't be read.";
        return false;
    }
    return true;
}

bool DownloadInstaller(const Release& release, const std::wstring& path,
                       const std::function<void(uint64_t, uint64_t)>& progress, const std::atomic<bool>& cancel,
                       std::string& error) {
    if (!TrustedDownloadUrl(release.assetUrl) || !IsSha256Hex(release.sha256) || release.assetSize == 0 ||
        release.assetSize > kMaxInstallerBytes) {
        error = "The release's installer can't be checked, so it isn't downloaded.";
        return false;
    }
    if (!std::filesystem::path(path).is_absolute()) {
        error = "Windows' folder for temporary files wasn't found, so there is nowhere to download to.";
        return false;
    }
    const std::wstring partial = path + L".part";
    HANDLE file = CreateFileW(partial.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "The download couldn't be saved: " + WideToUtf8(LastErrorMessage(GetLastError()));
        return false;
    }
    Sha256 hash;
    uint64_t done = 0, length = 0;
    bool writeFailed = false, tooLong = false;
    bool ok = hash.ok() && HttpsGet(
        release.assetUrl, L"Accept: application/octet-stream\r\n",
        [&](const char* data, size_t size) {
            if (done + size > release.assetSize) {
                tooLong = true;
                return false;
            }
            DWORD wrote = 0;
            if (!WriteFile(file, data, static_cast<DWORD>(size), &wrote, nullptr) || wrote != size) {
                writeFailed = true;
                return false;
            }
            hash.Add(data, size);
            done += size;
            if (progress) progress(done, release.assetSize);
            return true;
        },
        length, &cancel, error);
    CloseHandle(file);
    if (ok && done != release.assetSize) {
        ok = false;
        error = "The download ended early (" + std::to_string(done) + " of " + std::to_string(release.assetSize) +
                " bytes).";
    }
    if (ok && hash.Hex() != release.sha256) {
        ok = false;
        error = "The download's SHA-256 isn't the one GitHub gives for it, so it wasn't kept.";
    }
    if (!ok) {
        if (tooLong) error = "The download was larger than GitHub said, so it wasn't kept.";
        else if (writeFailed) error = "The download couldn't be saved (is the disk full?).";
        else if (error.empty()) error = "The download failed.";
        DeleteFileW(partial.c_str());
        return false;
    }
    if (!MoveFileExW(partial.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        error = "The download couldn't be saved: " + WideToUtf8(LastErrorMessage(GetLastError()));
        DeleteFileW(partial.c_str());
        return false;
    }
    return true;
}

std::wstring DownloadFolder() {
    wchar_t temp[MAX_PATH + 1] = {};
    const DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    if (n == 0 || n > MAX_PATH) return {};  // the download then fails, rather than going to whatever folder this is
    std::wstring folder = std::wstring(temp, n) + L"Termi-nous Update";
    CreateDirectoryW(folder.c_str(), nullptr);
    return folder;
}

bool InstalledByInstaller() {
    const std::wstring here = ModuleFolder();
    std::wstring programFiles;
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &known))) programFiles = known;
    CoTaskMemFree(known);
    wchar_t product[39] = {};
    for (DWORD i = 0; MsiEnumRelatedProductsW(kUpgradeCode, 0, i, product) == ERROR_SUCCESS; ++i) {
        wchar_t location[MAX_PATH * 2] = {};
        DWORD size = static_cast<DWORD>(std::size(location));
        std::wstring where;
        if (MsiGetProductInfoW(product, INSTALLPROPERTY_INSTALLLOCATION, location, &size) == ERROR_SUCCESS)
            where = location;
        // The installer doesn't always record where it put the program: then its usual folder.
        if (where.empty() && !programFiles.empty()) where = programFiles + L"\\Termi-nous";
        if (SameFolder(where, here)) return true;
    }
    return false;
}

bool StartInstaller(const std::wstring& msi, const std::wstring& relaunch, void* held, std::string& error) {
    // Through cmd.exe, which waits for the installer and then starts Termi-nous again. Nothing in these paths may
    // mean something to it.
    for (const std::wstring* p : {&msi, &relaunch})
        if (p->empty() || p->find_first_of(L"\"%\r\n") != std::wstring::npos) {
            error = "The installer's or Termi-nous's path has characters that can't be passed on.";
            return false;
        }
    wchar_t system[MAX_PATH] = {};
    if (!GetSystemDirectoryW(system, MAX_PATH)) {
        error = "Windows' system folder wasn't found.";
        return false;
    }
    const std::wstring sys = system;
    const std::wstring log = msi + L".log";
    std::wstring command = L"\"" + sys + L"\\cmd.exe\" /d /c start \"\" /wait \"" + sys + L"\\msiexec.exe\" /i \"" + msi +
                           L"\" /passive /norestart /log \"" + log + L"\" & start \"\" \"" + relaunch + L"\"";
    const std::wstring folder = std::filesystem::path(relaunch).parent_path().wstring();
    // It inherits that one handle and no other.
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> list(size);
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(list.data());
    HANDLE inherit = held;
    if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size) ||
        !UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &inherit, sizeof(inherit), nullptr,
                                   nullptr)) {
        error = "The installer couldn't be started: " + WideToUtf8(LastErrorMessage(GetLastError()));
        return false;
    }
    PROCESS_INFORMATION pi{};
    const BOOL started =
        CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                       CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                       folder.empty() ? nullptr : folder.c_str(), &si.StartupInfo, &pi);
    const DWORD failed = GetLastError();
    DeleteProcThreadAttributeList(si.lpAttributeList);
    SetLastError(failed);
    if (!started) {
        error = "The installer couldn't be started: " + WideToUtf8(LastErrorMessage(GetLastError()));
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

#endif

}  // namespace tn::update
