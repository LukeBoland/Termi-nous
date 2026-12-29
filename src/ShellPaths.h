// Windows paths as the shell in a session wants them typed: translated for WSL and Git Bash, and quoted when needed.
#pragma once

#include <string>

namespace tn::filesearch {

enum class ShellKind { Cmd, PowerShell, Wsl, GitBash, Other };

// Which kind of shell a session runs, from its profile's kind and command line.
ShellKind ShellOf(const std::string& kind, const std::string& commandLine);

// `windowsPath` (such as C:\My Files\a.txt) as that shell takes it: /mnt/c/My Files/a.txt in WSL, /c/... in Git
// Bash, and quoted if it has spaces or characters the shell would act on.
std::string PathForShell(const std::string& windowsPath, ShellKind shell);

// The same for a file dropped on the session, which cmd and anything unknown get in double quotes whatever its name.
std::string DroppedPath(const std::string& windowsPath, ShellKind shell);

// The command that changes to `windowsFolder` in that shell.
std::string CdCommand(const std::string& windowsFolder, ShellKind shell);

// The file or folder on this computer that a file: link names ("file:///C:/a%20b"), or "" for any other: one on another
// computer (a share, however it is written), a device, or anything but a full path.
std::string LocalPathFromFileUri(const std::string& uri);

}  // namespace tn::filesearch
