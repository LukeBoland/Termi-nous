#include "ShellPaths.h"

#include <algorithm>
#include <cctype>

namespace tn::everything {

namespace {

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return s;
}

bool HasDrive(const std::string& p) {
    return p.size() >= 2 && std::isalpha(static_cast<unsigned char>(p[0])) && p[1] == ':';
}

// C:\a\b -> <prefix>c/a/b, such as /mnt/c/a/b.
std::string PosixPath(const std::string& windowsPath, const std::string& prefix) {
    std::string p = windowsPath;
    std::replace(p.begin(), p.end(), '\\', '/');
    if (!HasDrive(p)) return p;  // such as \\server\share, which stays as it is
    std::string out = prefix + static_cast<char>(std::tolower(static_cast<unsigned char>(p[0])));
    std::string rest = p.substr(2);
    if (rest.empty()) rest = "/";
    return out + rest;
}

// Single quotes for POSIX shells and PowerShell, with the quote itself escaped as each wants.
std::string SingleQuoted(const std::string& s, bool powerShell) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += powerShell ? "''" : "'\\''";
        else out += c;
    }
    return out + "'";
}

}  // namespace

ShellKind ShellOf(const std::string& kind, const std::string& commandLine) {
    const std::string cmd = Lower(commandLine);
    if (kind == "wsl" || cmd.rfind("wsl", 0) == 0 || cmd.find("wsl.exe") != std::string::npos) return ShellKind::Wsl;
    if (cmd.find("bash.exe") != std::string::npos) return ShellKind::GitBash;
    if (cmd.find("powershell") != std::string::npos || cmd.find("pwsh") != std::string::npos) return ShellKind::PowerShell;
    if (cmd.find("cmd.exe") != std::string::npos || cmd == "cmd") return ShellKind::Cmd;
    if (kind == "local" && cmd.empty()) return ShellKind::PowerShell;  // the default shell
    return ShellKind::Other;
}

std::string PathForShell(const std::string& windowsPath, ShellKind shell) {
    switch (shell) {
        case ShellKind::Wsl:
        case ShellKind::GitBash: {
            const std::string p = PosixPath(windowsPath, shell == ShellKind::Wsl ? "/mnt/" : "/");
            const bool plain = std::all_of(p.begin(), p.end(), [](char c) {
                return std::isalnum(static_cast<unsigned char>(c)) || std::string("/._-+:@%").find(c) != std::string::npos;
            });
            return plain ? p : SingleQuoted(p, false);
        }
        case ShellKind::PowerShell: {
            const bool plain = std::all_of(windowsPath.begin(), windowsPath.end(), [](char c) {
                return std::isalnum(static_cast<unsigned char>(c)) || std::string("\\/._-:").find(c) != std::string::npos;
            });
            return plain ? windowsPath : SingleQuoted(windowsPath, true);
        }
        default: {
            // cmd, and anything else: double quotes when there is a space or something cmd would act on.
            const bool plain = windowsPath.find_first_of(" &()[]{}^=;!'+,`~%") == std::string::npos;
            return plain ? windowsPath : "\"" + windowsPath + "\"";
        }
    }
}

std::string CdCommand(const std::string& windowsFolder, ShellKind shell) {
    return (shell == ShellKind::Cmd ? "cd /d " : "cd ") + PathForShell(windowsFolder, shell);
}

}  // namespace tn::everything
