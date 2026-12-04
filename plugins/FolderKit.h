// Folders for plugins: where a terminal says it is, as a Windows folder, and lists of recent folders.
#pragma once

#include <string>
#include <vector>

namespace tn::folders {

// The folder a terminal says it is in (OSC 7's path, or OSC 9;9's Windows path), as a Windows folder a program can
// start in: "C:\work", "/C:/work" and "/mnt/c/work" become "C:\work"; other Linux paths are found through
// \\wsl.localhost when the session is in a WSL distribution (`distro`). Percent escapes are decoded. Empty if it
// can't be made one.
std::string WindowsFolder(const std::string& terminalPath, const std::string& distro);

// The WSL distribution in a command line such as "wsl.exe -d Ubuntu --cd ~", or "".
std::string DistroOf(const std::string& commandLine);

// `folder` first in a list of recent folders, without repeats, at most `max` long.
std::vector<std::string> Remember(std::vector<std::string> recent, const std::string& folder, size_t max = 8);

}  // namespace tn::folders
