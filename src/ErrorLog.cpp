#include "ErrorLog.h"

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <mutex>

#include "AuditLog.h"
#include "Config.h"
#include "Secrets.h"
#include "Utf.h"

#ifdef _WIN32
#include "Win32Common.h"
#endif

namespace tn {

namespace {

constexpr size_t kMaxText = 2000;
constexpr long long kMaxFileBytes = 1024 * 1024;
constexpr std::time_t kRepeatSeconds = 600;
constexpr size_t kMaxRemembered = 200;

struct Seen {
    std::time_t written = 0;
    int since = 0;  // how often it has come since then
};

std::string OneLine(const std::string& text) {
    std::string out;
    for (char c : text) {
        const bool space = static_cast<unsigned char>(c) < 0x20 || c == ' ' || c == 0x7F;
        if (!space) out.push_back(c);
        else if (!out.empty() && out.back() != ' ') out.push_back(' ');
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

}  // namespace

std::string ErrorLogText(const std::string& doing, const std::string& why) {
    // Cut before it is searched for secrets, and again after: a [REDACTED] can be longer than what it replaces.
    const auto cut = [](std::string text) {
        if (text.size() <= kMaxText) return text;
        size_t end = kMaxText;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;  // not inside a character
        return text.substr(0, end) + "...";
    };
    return cut(OneLine(RedactSecrets(cut(doing + (why.empty() ? "" : ": " + why)))));
}

std::string CurrentExceptionText() noexcept {
    try {
        try {
            throw;
        } catch (const std::bad_alloc&) {
            return "There isn't enough memory.";
        } catch (const std::exception& e) {
            return e.what();
        } catch (...) {
            return "An error of an unknown kind.";
        }
    } catch (...) {
        return {};
    }
}

#ifdef _WIN32

std::wstring ErrorLogPath() {
    wchar_t path[1024];
    const DWORD n = GetEnvironmentVariableW(L"TN_ERROR_LOG", path, static_cast<DWORD>(std::size(path)));
    // A .log (or NUL) only: Open Error Log opens it, which must not be able to run a program.
    if (n > 0 && n < std::size(path) && ((n > 4 && _wcsicmp(path + n - 4, L".log") == 0) || _wcsicmp(path, L"NUL") == 0)) return path;
    return SettingsDirectory() + L"\\errors.log";
}

namespace {

// The program or plugin that this copy of the code is in: each plugin DLL has its own.
const std::string& SourceName() {
    static const std::string name = [] {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&ErrorLogPath), &self);
        std::wstring path(32768, L'\0');
        path.resize(GetModuleFileNameW(self, path.data(), static_cast<DWORD>(path.size())));
        path = path.substr(path.find_last_of(L'\\') + 1);
        return WideToUtf8(path.substr(0, path.find_last_of(L'.')));
    }();
    return name;
}

// One write at the end of the file, so that lines from several processes and plugins don't mix.
bool Append(const std::wstring& path, const char* text, size_t size) {
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    const BOOL ok = WriteFile(file, text, static_cast<DWORD>(size), &wrote, nullptr);
    CloseHandle(file);
    return ok && wrote == size;
}

void StartNewFileIfFull(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) return;
    if (((static_cast<long long>(info.nFileSizeHigh) << 32) | info.nFileSizeLow) < kMaxFileBytes) return;
    const size_t dot = path.find_last_of(L'.');
    const std::wstring old = path.substr(0, dot) + L".old" + (dot == std::wstring::npos ? L"" : path.substr(dot));
    MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
}

// For LogCrashes: made beforehand, as little can be relied on once the program is crashing.
std::wstring g_crashLog;
LPTOP_LEVEL_EXCEPTION_FILTER g_nextFilter = nullptr;

void WriteCrash(const char* what) {
    char line[1024], when[32] = "";
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
    if (gmtime_s(&utc, &now) == 0) std::strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%SZ", &utc);
    const int n = std::snprintf(line, sizeof(line), "%s [Termi-nous] pid %lu: Termi-nous ended unexpectedly: %s\r\n", when,
                                GetCurrentProcessId(), what);
    if (n > 0) Append(g_crashLog, line, std::min(static_cast<size_t>(n), sizeof(line) - 1));
}

LONG WINAPI OnCrash(EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD& r = *info->ExceptionRecord;
    // Where: the module and how far into it, which the program's symbols turn into a function.
    HMODULE module = nullptr;
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCSTR>(r.ExceptionAddress), &module))
        GetModuleFileNameA(module, name, MAX_PATH);
    const char* file = std::strrchr(name, '\\') ? std::strrchr(name, '\\') + 1 : name;
    char what[512];
    std::snprintf(what, sizeof(what), "%s (0x%08lX) at %s+0x%llX",
                  r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION  ? "access violation"
                  : r.ExceptionCode == EXCEPTION_STACK_OVERFLOW  ? "stack overflow"
                  : r.ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO ? "division by zero"
                                                                 : "crash",
                  r.ExceptionCode, file,
                  static_cast<unsigned long long>(static_cast<const char*>(r.ExceptionAddress) -
                                                  reinterpret_cast<const char*>(module)));
    WriteCrash(what);
    return g_nextFilter ? g_nextFilter(info) : EXCEPTION_CONTINUE_SEARCH;  // Windows' own crash report follows
}

}  // namespace

bool LogError(const std::string& doing, const std::string& why) noexcept {
    try {
        static std::mutex mutex;
        static std::map<std::string, Seen> seen;
        const std::string text = ErrorLogText(doing, why);
        const std::time_t now = std::time(nullptr);
        int repeats = 0;
        std::lock_guard<std::mutex> lock(mutex);
        if (const auto it = seen.find(text); it != seen.end()) {
            if (now - it->second.written < kRepeatSeconds) {
                ++it->second.since;
                return false;
            }
            repeats = it->second.since;
        } else if (seen.size() >= kMaxRemembered) {
            seen.clear();
        }
        seen[text] = {now, 0};
        const std::wstring path = ErrorLogPath();
        StartNewFileIfFull(path);
        const std::string line = FormatAuditTimestamp(now) + " [" + SourceName() + "] pid " +
                                 std::to_string(GetCurrentProcessId()) + ": " + text +
                                 (repeats ? " (and " + std::to_string(repeats) + " more times since it was last written)" : "") +
                                 "\r\n";
        return Append(path, line.data(), line.size());
    } catch (...) {
        return false;  // what was being logged matters more than the log
    }
}

void LogCrashes() {
    g_crashLog = ErrorLogPath();
    ULONG room = 32 * 1024;  // left for OnCrash when it is the stack that ran out (this thread only)
    SetThreadStackGuarantee(&room);
    g_nextFilter = SetUnhandledExceptionFilter(OnCrash);
    // An exception that nothing handles, on any thread and in any plugin, ends in abort().
    std::signal(SIGABRT, [](int) {
        if (std::current_exception()) WriteCrash(("an unhandled exception: " + CurrentExceptionText()).c_str());
        else WriteCrash("it stopped itself (abort)");
    });
}

#else

std::wstring ErrorLogPath() { return {}; }
bool LogError(const std::string&, const std::string&) noexcept { return false; }
void LogCrashes() {}

#endif

}  // namespace tn
