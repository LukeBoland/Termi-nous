// Termi-nous in Windows' shell: what its command line can ask for (a new session in a folder, or of a profile), and
// "Open in Termi-nous" in Explorer's menu for folders, a folder's background and drives (under HKCU, so no
// administrator rights are needed; Windows 11 shows it under "Show more options").
#pragma once

#include <string>
#include <vector>

#include "Config.h"

namespace tn {

// A new session asked for on the command line: --dir <folder> and/or --profile <name or guid>; or a saved
// workspace's sessions, --workspace <name>.
struct LaunchRequest {
    std::string dir;        // UTF-8; empty for the profile's own
    std::string profile;    // empty for the default profile
    std::string workspace;  // a named workspace to open, instead of a session
    bool empty() const { return dir.empty() && profile.empty() && workspace.empty(); }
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

// The Jump List's tasks (right-clicking Termi-nous pinned to the taskbar or Start): a new session of a profile each.
struct JumpTask {
    std::string title;      // what the list shows
    std::string profile;    // passed as --profile
    std::string workspace;  // or this, as --workspace
};
// The profiles worth a task, in order, at most `limit`: not hidden, not asking for a port or folder first, not run
// as administrator, and with names that can go on a command line. Then the named workspaces, at most five.
std::vector<JumpTask> JumpListTasks(const std::vector<Profile>& profiles, size_t limit = 10,
                                    const std::vector<std::string>& workspaces = {});
// Replaces the tasks (none: the list is removed). COM must be initialised on the thread.
bool UpdateJumpList(const std::vector<JumpTask>& tasks, std::string* error = nullptr);

// What launchers outside Termi-nous (its PowerToys Run plugin) may open, as launchers.json holds it: this program's
// path, every profile the Jump List could offer (with its section, and "folder" when it can start in one), and every
// named workspace:
// {"version": 1, "exe": "...", "profiles": [{"name", "section", "folder"}], "workspaces": ["..."]}.
std::string LaunchIndexJson(const std::vector<Profile>& profiles, const std::vector<std::string>& workspaces,
                            const std::string& exe);
// Writes it to %APPDATA%\Termi-nous\launchers.json, unless it holds that already.
bool WriteLaunchIndex(const std::vector<Profile>& profiles, const std::vector<std::string>& workspaces,
                      std::string* error = nullptr);

}  // namespace tn
