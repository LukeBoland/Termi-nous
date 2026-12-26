#include "Pythons.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <map>
#include <sstream>

namespace tn::python {
namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

// The folder a path is in, by its last \ or /.
std::string FolderOf(const std::string& path) {
    const size_t at = path.find_last_of("\\/");
    return at == std::string::npos ? std::string() : path.substr(0, at);
}

std::string MajorMinor(const std::string& version) {
    const size_t first = version.find('.');
    if (first == std::string::npos) return version;
    const size_t second = version.find('.', first + 1);
    return second == std::string::npos ? version : version.substr(0, second);
}

std::string Suffix(const Install& i) {
    std::vector<std::string> parts;
    switch (i.source) {
        case Source::PythonOrg: break;
        case Source::Store: parts.push_back("Microsoft Store"); break;
        case Source::Registered: parts.push_back(i.detail.empty() ? "registered" : i.detail); break;
        case Source::Conda: parts.push_back("conda: " + (i.detail.empty() ? std::string("base") : i.detail)); break;
        case Source::Pyenv: parts.push_back("pyenv"); break;
        case Source::Uv: parts.push_back("uv"); break;
        case Source::Manager: parts.push_back("Python install manager"); break;
        case Source::Scoop: parts.push_back("Scoop"); break;
        case Source::Path: parts.push_back("on PATH"); break;
        case Source::Wsl: parts.push_back("WSL: " + i.detail); break;
    }
    if (i.freeThreaded) parts.push_back("free-threaded");
    if (i.bits32) parts.push_back("32-bit");
    std::string s;
    for (const std::string& p : parts) s += (s.empty() ? "" : ", ") + p;
    return s.empty() ? s : " (" + s + ")";
}

// Characters that would change what a cmd.exe line does, even inside quotes.
bool CmdSafe(const std::string& s) { return s.find_first_of("\"%^&|<>!\r\n") == std::string::npos; }

}  // namespace

int CompareVersions(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        if (i >= a.size()) return -1;
        if (j >= b.size()) return 1;
        long long x = 0, y = 0;
        int nx = 0, ny = 0;
        while (i < a.size() && IsDigit(a[i]) && nx < 12) x = x * 10 + (a[i++] - '0'), ++nx;
        while (j < b.size() && IsDigit(b[j]) && ny < 12) y = y * 10 + (b[j++] - '0'), ++ny;
        if (x != y) return x < y ? -1 : 1;
        // Past the number: a dot goes on to the next part; anything else (such as "rc1") ends the comparison here.
        const bool da = i < a.size() && a[i] == '.', db = j < b.size() && b[j] == '.';
        if (!da || !db) {
            if (da != db) return da ? 1 : -1;
            return 0;
        }
        ++i, ++j;
    }
    return 0;
}

bool Is32BitExe(const unsigned char* head, size_t size) {
    if (!head || size < 64 || head[0] != 'M' || head[1] != 'Z') return false;
    const uint32_t pe = head[60] | (head[61] << 8) | (head[62] << 16) | (static_cast<uint32_t>(head[63]) << 24);
    if (pe > size - 6 || head[pe] != 'P' || head[pe + 1] != 'E') return false;
    return (head[pe + 4] | (head[pe + 5] << 8)) == 0x014C;
}

std::string VersionIn(const std::string& text) {
    for (size_t i = 0; i < text.size(); ++i) {
        if (!IsDigit(text[i]) || (i > 0 && (IsDigit(text[i - 1]) || text[i - 1] == '.'))) continue;
        size_t e = i;
        while (e < text.size() && (IsDigit(text[e]) || text[e] == '.')) ++e;
        while (e > i && text[e - 1] == '.') --e;
        const std::string v = text.substr(i, e - i);
        if (v.find('.') != std::string::npos && v.size() <= 20) return v;
    }
    return std::string();
}

std::string StoreFamily(const std::string& packageFolder) {
    const size_t publisher = packageFolder.rfind("__");
    const size_t first = packageFolder.find('_');
    if (publisher == std::string::npos || first == std::string::npos || first == 0 || first >= publisher) return std::string();
    const std::string name = packageFolder.substr(0, first), id = packageFolder.substr(publisher + 2);
    if (id.empty() || id.find_first_of("\\/_ ") != std::string::npos || name.find_first_of("\\/ ") != std::string::npos)
        return std::string();
    return name + "_" + id;
}

bool IsDistroName(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || IsDigit(c) || c == '.' || c == '_' || c == '-';
    });
}

bool IsWslPath(const std::string& path) {
    if (path.size() < 2 || path.size() > 200 || path[0] != '/' || path.find("..") != std::string::npos) return false;
    return std::all_of(path.begin(), path.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || IsDigit(c) || c == '/' || c == '.' || c == '_' ||
               c == '+' || c == '-';
    });
}

std::string WslProbeCommand() {
    // The versioned programs before python3, so that python3 (a link to one of them) is the one left out. WSL puts
    // Windows' PATH on its own, but only these folders are looked in, so a Windows Python isn't counted here.
    return "seen=\" \"; for f in /usr/bin/python3.[0-9]* /usr/local/bin/python3.[0-9]* /usr/bin/python3 /usr/local/bin/python3"
           " $HOME/.pyenv/versions/*/bin/python3 $HOME/.local/share/uv/python/*/bin/python3"
           " $HOME/miniconda3/bin/python3 $HOME/anaconda3/bin/python3 $HOME/miniforge3/bin/python3 /opt/conda/bin/python3;"
           " do case $f in *-config|*m|*-dbg|*.py) continue;; esac; [ -f $f ] && [ -x $f ] || continue;"
           " r=$(readlink -f $f); case \"$seen\" in *\" $r \"*) continue;; esac; seen=\"$seen$r \";"
           " v=$($f -V 2>&1) || continue; echo \"tn-python ${v#Python } $f\"; done";
}

std::vector<std::pair<std::string, std::string>> ParseWslProbe(const std::string& output) {
    std::vector<std::pair<std::string, std::string>> found;
    std::istringstream in(output);
    std::string line;
    while (std::getline(in, line) && found.size() < 64) {
        line = Trim(line);
        const size_t at = line.find("tn-python ");
        if (at == std::string::npos) continue;
        std::istringstream words(line.substr(at + 10));
        std::string version, path, extra;
        if (!(words >> version >> path) || (words >> extra)) continue;
        version = VersionIn(version);
        if (version.empty() || !IsWslPath(path)) continue;
        if (std::any_of(found.begin(), found.end(), [&](const auto& f) { return f.second == path; })) continue;
        found.emplace_back(version, path);
    }
    return found;
}

std::vector<std::string> ParseCondaEnvironments(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line) && out.size() < 500) {
        line = Trim(line);
        if (line.empty() || line[0] == '#' || line.size() > 1000) continue;
        if (std::find(out.begin(), out.end(), line) == out.end()) out.push_back(line);
    }
    return out;
}

std::string CondaCommandLine(const std::string& envRoot, const std::string& envName, const std::string& exe) {
    if (envRoot.empty() || !CmdSafe(envRoot) || !CmdSafe(envName) || !CmdSafe(exe)) return std::string();
    const std::string& r = envRoot;
    // The folders conda's activation puts first on the PATH, in its order.
    const std::string path = r + ";" + r + "\\Library\\mingw-w64\\bin;" + r + "\\Library\\usr\\bin;" + r + "\\Library\\bin;" +
                             r + "\\Scripts;" + r + "\\bin;%PATH%";
    return "cmd.exe /d /s /c \"set \"PATH=" + path + "\" && set \"CONDA_PREFIX=" + r + "\" && set \"CONDA_DEFAULT_ENV=" +
           (envName.empty() ? std::string("base") : envName) + "\" && \"" + exe + "\"\"";
}

std::string CommandLine(const Install& i) {
    if (i.source == Source::Wsl) {
        if (!IsDistroName(i.detail) || !IsWslPath(i.exe)) return std::string();
        return "wsl.exe -d " + i.detail + " --cd ~ -- " + i.exe;
    }
    if (i.exe.empty() || i.exe.find('"') != std::string::npos) return std::string();
    if (i.source == Source::Conda) {
        const std::string line = CondaCommandLine(i.envRoot, i.detail, i.exe);
        if (!line.empty()) return line;
    }
    return "\"" + i.exe + "\"";
}

std::string Hash(const std::string& text) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : text) {
        h ^= c;
        h *= 1099511628211ull;
    }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

void Finish(std::vector<Install>& installs) {
    // Ones that can't be started are left out.
    installs.erase(std::remove_if(installs.begin(), installs.end(), [](const Install& i) { return CommandLine(i).empty(); }),
                   installs.end());
    std::stable_sort(installs.begin(), installs.end(), [](const Install& a, const Install& b) {
        const bool wa = a.source == Source::Wsl, wb = b.source == Source::Wsl;
        if (wa != wb) return wb;  // Windows first
        if (wa && a.detail != b.detail) return a.detail < b.detail;
        const int c = CompareVersions(a.version, b.version);
        if (c != 0) return c > 0;  // newest first
        return static_cast<int>(a.source) < static_cast<int>(b.source);
    });
    std::map<std::string, int> names;
    for (Install& i : installs) {
        i.name = "Python" + (i.version.empty() ? std::string() : " " + i.version) + Suffix(i);
        ++names[i.name];
        i.sessionName = "Python" + (i.version.empty() ? std::string() : " " + MajorMinor(i.version)) +
                        (i.source == Source::Wsl ? " (" + i.detail + ")" : std::string());
        i.commandLine = CommandLine(i);
        i.id = (i.source == Source::Wsl ? "wsl-" + Hash(i.detail + ":" + i.exe) : "win-" + Hash(Lower(i.exe)));
    }
    // Alike names told apart by the folder each is in.
    for (Install& i : installs) {
        if (names[i.name] < 2) continue;
        const std::string where = FolderOf(i.exe);
        if (!where.empty()) i.name += " [" + where + "]";
    }
}

}  // namespace tn::python
