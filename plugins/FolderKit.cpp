#include "FolderKit.h"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace tn::folders {

namespace {

std::string PercentDecode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out += static_cast<char>(std::stoi(s.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

bool IsDriveLetter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

std::string Backslashes(std::string s) {
    std::replace(s.begin(), s.end(), '/', '\\');
    return s;
}

}  // namespace

std::string WindowsFolder(const std::string& terminalPath, const std::string& distro) {
    const std::string p = PercentDecode(terminalPath);
    if (p.empty() || std::any_of(p.begin(), p.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; })) return {};
    // Already a Windows path: C:\work. Of the \\server\share kind only WSL's own: any program in the terminal (one on
    // another computer too) can say it is in a folder, and only looking at a share signs in to its server.
    if (p.size() >= 2 && IsDriveLetter(p[0]) && p[1] == ':') return Backslashes(p);
    if (p.rfind("\\\\wsl.localhost\\", 0) == 0 || p.rfind("\\\\wsl$\\", 0) == 0) return p;
    if (p[0] != '/') return {};
    // A Windows path in OSC 7's form: /C:/work.
    if (p.size() >= 3 && IsDriveLetter(p[1]) && p[2] == ':') return Backslashes(p.substr(1));
    // A Windows drive as WSL sees it: /mnt/c/work.
    if (p.rfind("/mnt/", 0) == 0 && p.size() >= 6 && IsDriveLetter(p[5]) && (p.size() == 6 || p[6] == '/')) {
        std::string folder(1, static_cast<char>(std::toupper(static_cast<unsigned char>(p[5]))));
        folder += ":\\";
        if (p.size() > 7) folder += Backslashes(p.substr(7));
        return folder;
    }
    // Inside a distribution.
    if (distro.empty()) return {};
    return "\\\\wsl.localhost\\" + distro + Backslashes(p);
}

std::string DistroOf(const std::string& commandLine) {
    std::istringstream in(commandLine);
    std::string word, previous;
    while (in >> word) {
        if (previous == "-d" || previous == "--distribution") {
            if (word.size() >= 2 && word.front() == '"' && word.back() == '"') word = word.substr(1, word.size() - 2);
            return word;
        }
        previous = word;
    }
    return {};
}

std::vector<std::string> Remember(std::vector<std::string> recent, const std::string& folder, size_t max) {
    if (folder.empty()) return recent;
    auto same = [&](const std::string& other) {
        if (other.size() != folder.size()) return false;
        for (size_t i = 0; i < other.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(other[i])) != std::tolower(static_cast<unsigned char>(folder[i])))
                return false;
        return true;
    };
    recent.erase(std::remove_if(recent.begin(), recent.end(), same), recent.end());
    recent.insert(recent.begin(), folder);
    if (recent.size() > max) recent.resize(max);
    return recent;
}

}  // namespace tn::folders
