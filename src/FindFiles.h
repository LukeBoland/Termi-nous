// The Find Files window (Ctrl+Shift+J): files and folders by name, through a plugin's search when one answers (such as
// Everything's), or else Windows Search and a scan of the active session's folder; then the path typed into the
// terminal, cd'd to, a session opened there, the file opened or shown in Explorer, copied, or uploaded to the SSH
// session's remote files sidebar.
#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "Win32Common.h"

namespace tn {

struct FindFilesHost {
    HWND owner = nullptr;
    HMONITOR monitor = nullptr;
    // The session in use when the window opened: how paths are typed into it, and the folder the scan looks in.
    bool haveSession = false;
    std::string kind, commandLine, workingDirectory;
    std::function<bool(const std::string& text, bool pressEnter)> typeIntoActive;
    std::function<void(const std::string& folder)> openShellIn;
    // Local paths, one a line, to the SSH plugin's remote files sidebar. False with why.
    std::function<bool(const std::string& paths, std::string& error)> uploadToSsh;
    // A plugin's search (API 6): true with its matches and name when one answered.
    std::function<bool(const std::string& query, unsigned maxResults, std::vector<std::pair<std::string, bool>>& matches,
                       std::string& provider)>
        pluginSearch;
    // Active plugin file-search provider name (e.g. "Everything"), or empty for built-in Windows Search.
    std::function<std::string()> activeSearchProvider;
};

// Opens the window, or brings it back with the session in use now.
void ShowFindFiles(FindFilesHost host);
void CloseFindFiles();
// The window while it is open, for the message loop's dialog keys; else null.
HWND FindFilesWindow();

}  // namespace tn
