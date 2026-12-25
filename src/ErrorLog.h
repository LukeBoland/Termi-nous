// The error log, %APPDATA%\Termi-nous\errors.log: a line for each thing that went wrong, from Termi-nous and its
// plugins alike, and guards that turn an exception into such a line instead of the end of the program.
//
// A line is the time (UTC), what wrote it ("Termi-nous", or a plugin such as "ssh"), its process, what was being done
// and why it failed. What looks like a secret is left out (RedactSecrets). The same error is written once in ten
// minutes, with how often it came. At 1 MB the file becomes errors.old.log and a new one starts.
#pragma once

#include <exception>
#include <string>
#include <utility>

namespace tn {

// errors.log, or the file that the TN_ERROR_LOG environment variable names (the tests').
std::wstring ErrorLogPath();

// The line's text: `doing` and `why`, on one line, without secrets, and not too long.
std::string ErrorLogText(const std::string& doing, const std::string& why);

// Writes a line. False if it wasn't written: the same as one in the last ten minutes, or the file can't be written.
// For any thread. Never throws.
bool LogError(const std::string& doing, const std::string& why) noexcept;

// What the exception being handled says: only in a catch block.
std::string CurrentExceptionText() noexcept;

// Runs `work`. An exception out of it is logged as `doing`, with its reason in `why`, and false is returned.
template <typename Work>
bool Guarded(const char* doing, Work&& work, std::string* why = nullptr) noexcept {
    try {
        std::forward<Work>(work)();
        return true;
    } catch (...) {
        const std::string text = CurrentExceptionText();
        LogError(doing, text);
        if (why) *why = text;
        return false;
    }
}

// From here on, what ends the program (a crash, or an exception nothing handles) is written to the log first.
void LogCrashes();

}  // namespace tn
