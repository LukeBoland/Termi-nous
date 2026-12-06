// Termi-nous in Windows' shell: what its command line can ask for (a new session in a folder, or of a profile), and
// "Open in Termi-nous" in Explorer's menu for folders, a folder's background and drives (under HKCU, so no
// administrator rights are needed; Windows 11 shows it under "Show more options").
#pragma once

#include <string>
#include <vector>

namespace tn {

// A new session asked for on the command line: --dir <folder> and/or --profile <name or guid>.
struct LaunchRequest {
    std::string dir;      // UTF-8; empty for the profile's own
    std::string profile;  // empty for the default profile
    bool empty() const { return dir.empty() && profile.empty(); }
};

// From the command line's words, the program's own first (UTF-8). Unknown words are left alone, so that the
// program's other modes (such as --at-login) aren't taken for requests. A folder given in quotes with a trailing
// backslash (Explorer passes "C:\" for a drive) is taken as it is meant.
LaunchRequest ParseLaunchArgs(const std::vector<std::string>& args);

// What WM_COPYDATA carries to the copy already running: its dwData, and the request as text.
constexpr unsigned long kLaunchCopyDataId = 0x544E4C31;  // "TNL1"
std::string EncodeLaunchRequest(const LaunchRequest& request);
LaunchRequest DecodeLaunchRequest(const std::string& text);

// Explorer's menu. `verb` is the registry key's name, which tests change so as not to touch the real one.
bool ExplorerMenuInstalled(const wchar_t* verb = L"TermiNous");
bool SetExplorerMenu(bool on, std::string* error = nullptr, const wchar_t* verb = L"TermiNous");
// If it is there but names a program that has gone (moved), it is pointed at this copy.
void RefreshExplorerMenu(const wchar_t* verb = L"TermiNous");
// The command it runs for a folder: this program, --dir and Explorer's %V.
std::wstring ExplorerMenuCommand();

}  // namespace tn
