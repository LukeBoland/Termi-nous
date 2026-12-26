// The Python plugin: a Python tab with Python's interactive prompt for each version installed, in Windows (python.org,
// the Microsoft Store, the Python install manager, conda, pyenv-win, uv, Scoop, the PATH) and, when asked, in WSL.
#include <algorithm>
#include <atomic>
#include <cwchar>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "Pythons.h"
#include "Utf.h"

#pragma comment(lib, "version.lib")

namespace {

using namespace tn;
using tn::python::Install;
using tn::python::Source;

const char* const kSection = "Python";
constexpr uint32_t kColor = 0x3776AB;  // Python's blue
constexpr WPARAM kScanDone = 1, kChanged = 2;

std::vector<Install> g_installs;
// What was found in WSL, by distribution: (version, path) pairs. Kept in settings.json under python.wsl.
std::map<std::string, std::vector<std::pair<std::string, std::string>>> g_wsl;
plugin::Mailbox g_mailbox;
std::thread g_scanner;
HANDLE g_scanJob = nullptr;
std::atomic<bool> g_scanning{false};
std::map<std::string, std::vector<std::pair<std::string, std::string>>> g_scanned;
std::vector<std::string> g_scanProblems;

// ---- Files and folders ----

std::wstring Env(const wchar_t* name) {
    wchar_t buf[32768];
    const DWORD n = GetEnvironmentVariableW(name, buf, 32768);
    return n > 0 && n < 32768 ? std::wstring(buf, n) : std::wstring();
}

std::wstring Expand(const std::wstring& s) {
    wchar_t buf[32768];
    const DWORD n = ExpandEnvironmentStringsW(s.c_str(), buf, 32768);
    return n > 0 && n <= 32768 ? std::wstring(buf) : std::wstring();
}

bool IsFile(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsFolder(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// The folders in a folder (not "." and ".."), at most 200.
std::vector<std::wstring> Folders(const std::wstring& in) {
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((in + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        out.push_back(name);
    } while (out.size() < 200 && FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

// The first file in a folder matching a pattern, or "".
std::wstring FirstFile(const std::wstring& folder, const wchar_t* pattern) {
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((folder + L"\\" + pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return std::wstring();
    std::wstring name;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) name = fd.cFileName;
    } while (name.empty() && FindNextFileW(h, &fd));
    FindClose(h);
    return name;
}

std::wstring FolderOf(const std::wstring& path) {
    const size_t at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? std::wstring() : path.substr(0, at);
}

std::wstring NameOf(const std::wstring& path) {
    const size_t at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? path : path.substr(at + 1);
}

std::wstring Lower(std::wstring s) {
    CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    return s;
}

std::wstring FullPath(const std::wstring& p) {
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH * 4, buf, nullptr);
    std::wstring out = n > 0 && n < MAX_PATH * 4 ? std::wstring(buf, n) : p;
    while (out.size() > 3 && (out.back() == L'\\' || out.back() == L'/')) out.pop_back();
    return out;
}

// The version python.exe says it is, from its version resource ("3.12.10"), or "".
std::string FileVersion(const std::wstring& exe) {
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(exe.c_str(), &ignored);
    if (size == 0 || size > 1 << 20) return std::string();
    std::vector<unsigned char> data(size);
    if (!GetFileVersionInfoW(exe.c_str(), 0, size, data.data())) return std::string();
    struct Lang { WORD language, codePage; }* langs = nullptr;
    UINT langBytes = 0;
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&langs), &langBytes) && langBytes >= sizeof(Lang)) {
        wchar_t key[64];
        swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\FileVersion", langs[0].language, langs[0].codePage);
        wchar_t* text = nullptr;
        UINT chars = 0;
        if (VerQueryValueW(data.data(), key, reinterpret_cast<void**>(&text), &chars) && text && chars > 0) {
            const std::string v = python::VersionIn(WideToUtf8(std::wstring(text, wcsnlen(text, chars))));
            if (!v.empty()) return v;
        }
    }
    return std::string();
}

// Whether a program is 32-bit x86, from its PE header.
bool Is32Bit(const std::wstring& exe) {
    HANDLE f = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    unsigned char head[1024] = {};
    DWORD got = 0;
    const bool read = ReadFile(f, head, sizeof(head), &got, nullptr);
    CloseHandle(f);
    if (!read || got < 64 || head[0] != 'M' || head[1] != 'Z') return false;
    const DWORD pe = head[60] | (head[61] << 8) | (head[62] << 16) | (static_cast<DWORD>(head[63]) << 24);
    if (pe + 6 > got || head[pe] != 'P' || head[pe + 1] != 'E') return false;
    return (head[pe + 4] | (head[pe + 5] << 8)) == 0x014C;
}

// The version from what is beside python.exe: python312.dll -> "3.12".
std::string VersionFromDll(const std::wstring& folder) {
    const std::wstring dll = FirstFile(folder, L"python3?*.dll");
    if (dll.size() < 12) return std::string();
    const std::wstring digits = dll.substr(6, dll.size() - 6 - 4);  // "312" from python312.dll
    if (digits.size() < 2 || digits.find_first_not_of(L"0123456789") != std::wstring::npos) return std::string();
    return WideToUtf8(digits.substr(0, 1) + L"." + digits.substr(1));
}

// An icon to show beside it: python.org's py.ico, or the Store package's picture.
std::string IconFor(const std::wstring& home) {
    for (const wchar_t* rel : {L"\\DLLs\\py.ico", L"\\_resources\\pythonx44.png", L"\\Lib\\idlelib\\Icons\\idle.ico"}) {
        if (IsFile(home + rel)) return WideToUtf8(home + rel);
    }
    return std::string();
}

// ---- Finding them ----

struct Finder {
    std::vector<Install> found;
    std::set<std::wstring> seen;  // python.exe paths, lower case

    // Adds python.exe in `home`, unless it isn't there or is listed already. True if added.
    bool Add(Source source, const std::wstring& exe, const std::wstring& home, std::string version = {}, std::string detail = {},
             const std::wstring& envRoot = {}) {
        const std::wstring full = FullPath(exe);
        if (!IsFile(full) || !seen.insert(Lower(full)).second) return false;
        Install i;
        i.source = source;
        i.exe = WideToUtf8(full);
        i.detail = std::move(detail);
        i.envRoot = envRoot.empty() ? std::string() : WideToUtf8(envRoot);
        if (version.empty()) version = FileVersion(full);
        if (version.empty()) version = VersionFromDll(home);
        i.version = version;
        i.bits32 = Is32Bit(full);
        const std::wstring name = Lower(NameOf(full));
        i.freeThreaded = name.size() > 5 && name.compare(name.size() - 5, 5, L"t.exe") == 0;
        i.icon = IconFor(home);
        found.push_back(std::move(i));
        return true;
    }
};

std::wstring RegString(HKEY key, const wchar_t* sub, const wchar_t* value) {
    wchar_t buf[2048] = {};
    DWORD size = sizeof(buf) - sizeof(wchar_t);
    if (RegGetValueW(key, sub, value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return std::wstring();
    return buf;
}

std::vector<std::wstring> SubKeys(HKEY key) {
    std::vector<std::wstring> out;
    wchar_t name[256];
    for (DWORD i = 0; out.size() < 200; ++i) {
        DWORD len = 256;
        if (RegEnumKeyExW(key, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        out.push_back(name);
    }
    return out;
}

// Pythons registered as PEP 514 says: Software\Python\<Company>\<Tag>\InstallPath, for this user and for everyone (in
// 64-bit and 32-bit views).
void FindRegistered(Finder& f) {
    struct Root { HKEY key; REGSAM view; };
    for (const Root& root : {Root{HKEY_CURRENT_USER, 0}, Root{HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY}, Root{HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY}}) {
        HKEY python = nullptr;
        if (RegOpenKeyExW(root.key, L"Software\\Python", 0, KEY_READ | root.view, &python) != ERROR_SUCCESS) continue;
        for (const std::wstring& company : SubKeys(python)) {
            if (company == L"PyLauncher") continue;  // the py launcher's own settings, not a Python
            HKEY companyKey = nullptr;
            if (RegOpenKeyExW(python, company.c_str(), 0, KEY_READ | root.view, &companyKey) != ERROR_SUCCESS) continue;
            const std::wstring companyName = RegString(companyKey, nullptr, L"DisplayName");
            for (const std::wstring& tag : SubKeys(companyKey)) {
                const std::wstring install = tag + L"\\InstallPath";
                std::wstring home = RegString(companyKey, install.c_str(), nullptr);
                std::wstring exe = RegString(companyKey, install.c_str(), L"ExecutablePath");
                if (home.empty() && exe.empty()) continue;
                while (!home.empty() && (home.back() == L'\\' || home.back() == L'/')) home.pop_back();
                if (exe.empty()) exe = home + L"\\python.exe";
                if (home.empty()) home = FolderOf(exe);
                const std::string version = WideToUtf8(RegString(companyKey, tag.c_str(), L"Version"));
                const bool core = company == L"PythonCore";
                // The Microsoft Store's: its files can't be run from Program Files\WindowsApps; its alias can.
                const std::wstring lowerHome = Lower(home);
                if (lowerHome.find(L"\\windowsapps\\") != std::wstring::npos) {
                    const std::string family = python::StoreFamily(WideToUtf8(NameOf(home)));
                    const std::wstring aliases = Expand(L"%LOCALAPPDATA%\\Microsoft\\WindowsApps");
                    std::wstring alias = family.empty() ? std::wstring() : aliases + L"\\" + Utf8ToWide(family) + L"\\" + NameOf(exe);
                    if (alias.empty() || !IsFile(alias)) alias = aliases + L"\\" + NameOf(exe);
                    if (f.Add(Source::Store, alias, home, version.empty() ? WideToUtf8(tag) : version))
                        f.seen.insert(Lower(FullPath(exe)));
                    continue;
                }
                std::string detail;
                if (!core) {
                    if (company == L"ContinuumAnalytics") detail = "Anaconda";
                    else if (company == L"Astral") detail = "uv";
                    else detail = WideToUtf8(companyName.empty() ? company : companyName);
                }
                f.Add(core ? Source::PythonOrg : Source::Registered, exe, home, version, detail);
            }
            RegCloseKey(companyKey);
        }
        RegCloseKey(python);
    }
}

// conda: the environments conda lists, the usual places it is installed in, and their envs folders. Each starts with
// its folders on the PATH, as `conda activate` puts them.
void FindConda(Finder& f) {
    std::vector<std::wstring> roots;
    const std::wstring home = Env(L"USERPROFILE");
    std::ifstream list(home + L"\\.conda\\environments.txt", std::ios::binary);
    if (list) {
        std::stringstream text;
        text << list.rdbuf();
        for (const std::string& line : python::ParseCondaEnvironments(text.str())) roots.push_back(Utf8ToWide(line));
    }
    const std::vector<std::wstring> places = {home, Env(L"LOCALAPPDATA"), Env(L"ProgramData"), L"C:"};
    for (const std::wstring& place : places) {
        if (place.empty()) continue;
        for (const wchar_t* name : {L"anaconda3", L"miniconda3", L"miniforge3", L"mambaforge", L"Anaconda3", L"Miniconda3"})
            roots.push_back(place + L"\\" + name);
    }
    roots.push_back(home + L"\\.conda");  // envs made with --prefix under the user's .conda
    std::vector<std::wstring> envs;
    for (const std::wstring& r : roots) {
        if (!IsFolder(r)) continue;
        envs.push_back(r);
        for (const std::wstring& e : Folders(r + L"\\envs")) envs.push_back(r + L"\\envs\\" + e);
    }
    for (const std::wstring& raw : envs) {
        const std::wstring env = FullPath(raw);
        if (!IsFolder(env + L"\\conda-meta")) continue;
        // base is the install itself (it has conda); others are named by their folder.
        const bool base = IsFile(env + L"\\Scripts\\conda.exe") || IsFile(env + L"\\condabin\\conda.bat");
        std::string version;
        const std::wstring meta = FirstFile(env + L"\\conda-meta", L"python-3*.json");
        if (!meta.empty()) version = python::VersionIn(WideToUtf8(meta));
        f.Add(Source::Conda, env + L"\\python.exe", env, version, base ? "base" : WideToUtf8(NameOf(env)), env);
    }
}

// pyenv-win's versions, uv's Pythons, the Python install manager's, and Scoop's.
void FindManaged(Finder& f) {
    const std::wstring home = Env(L"USERPROFILE");
    std::wstring pyenv = Env(L"PYENV");
    if (pyenv.empty()) pyenv = home + L"\\.pyenv\\pyenv-win";
    for (const std::wstring& v : Folders(pyenv + L"\\versions"))
        f.Add(Source::Pyenv, pyenv + L"\\versions\\" + v + L"\\python.exe", pyenv + L"\\versions\\" + v, python::VersionIn(WideToUtf8(v)));
    std::wstring uv = Env(L"UV_PYTHON_INSTALL_DIR");
    if (uv.empty()) uv = Env(L"APPDATA") + L"\\uv\\python";
    for (const std::wstring& v : Folders(uv)) {
        if (v.empty() || v[0] == L'.') continue;
        f.Add(Source::Uv, uv + L"\\" + v + L"\\python.exe", uv + L"\\" + v, python::VersionIn(WideToUtf8(v)));
    }
    const std::wstring manager = Env(L"LOCALAPPDATA") + L"\\Python";
    for (const std::wstring& v : Folders(manager)) {
        if (Lower(v) == L"bin") continue;  // its aliases, which start the others
        f.Add(Source::Manager, manager + L"\\" + v + L"\\python.exe", manager + L"\\" + v);
    }
    std::vector<std::wstring> scoops = {Env(L"SCOOP"), home + L"\\scoop", Env(L"SCOOP_GLOBAL"), Env(L"ProgramData") + L"\\scoop"};
    for (const std::wstring& s : scoops) {
        if (s.empty()) continue;
        for (const std::wstring& app : Folders(s + L"\\apps")) {
            if (Lower(app).rfind(L"python", 0) != 0) continue;
            f.Add(Source::Scoop, s + L"\\apps\\" + app + L"\\current\\python.exe", s + L"\\apps\\" + app + L"\\current");
        }
    }
}

// python.exe in the folders on the PATH: Termi-nous's own, and the user's and system's as the registry has them now
// (so a Python installed while Termi-nous runs is found). The Store's aliases, and shims that start another, are
// left out: what they start is found above.
void FindOnPath(Finder& f) {
    std::wstring all = Env(L"PATH");
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Environment", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        all += L";" + Expand(RegString(key, nullptr, L"Path"));
        RegCloseKey(key);
    }
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        all += L";" + Expand(RegString(key, nullptr, L"Path"));
        RegCloseKey(key);
    }
    std::wstringstream parts(all);
    std::wstring dir;
    int looked = 0;
    while (std::getline(parts, dir, L';') && looked < 400) {
        ++looked;
        if (!dir.empty() && dir.front() == L'"') dir = dir.substr(1, dir.size() >= 2 && dir.back() == L'"' ? dir.size() - 2 : dir.size() - 1);
        if (dir.empty()) continue;
        const std::wstring lower = Lower(dir);
        if (lower.find(L"\\windowsapps") != std::wstring::npos || lower.find(L"\\shims") != std::wstring::npos) continue;
        f.Add(Source::Path, dir + L"\\python.exe", dir);
    }
}

void Discover() {
    Finder f;
    FindConda(f);  // first, so an Anaconda that is also registered starts with its PATH
    FindRegistered(f);
    FindManaged(f);
    FindOnPath(f);
    for (const auto& [distro, list] : g_wsl) {
        for (const auto& [version, path] : list) {
            Install i;
            i.source = Source::Wsl;
            i.detail = distro;
            i.exe = path;
            i.version = version;
            f.found.push_back(std::move(i));
        }
    }
    python::Finish(f.found);
    g_installs = std::move(f.found);
}

// ---- WSL ----

// The WSL distributions, as Windows has them registered (Docker Desktop's left out).
std::vector<std::string> Distros() {
    std::vector<std::string> out;
    HKEY lxss = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss", 0, KEY_READ, &lxss) != ERROR_SUCCESS)
        return out;
    for (const std::wstring& sub : SubKeys(lxss)) {
        const std::string n = WideToUtf8(RegString(lxss, sub.c_str(), L"DistributionName"));
        if (n.rfind("docker-desktop", 0) == 0 || !python::IsDistroName(n)) continue;
        out.push_back(n);
    }
    RegCloseKey(lxss);
    return out;
}

void LoadSettings() {
    g_wsl.clear();
    const Json wsl = plugin::Setting("python")["wsl"];
    const std::vector<std::string> distros = Distros();
    for (size_t d = 0; wsl.isObject() && d < wsl.objectSize() && d < 64; ++d) {
        const std::string& distro = wsl.keyAt(d);
        // Left out once the distribution is gone, or if it was never a name that can go on a command line.
        if (!python::IsDistroName(distro) || std::find(distros.begin(), distros.end(), distro) == distros.end()) continue;
        const Json& list = wsl[distro];
        for (size_t k = 0; list.isArray() && k < list.size() && k < 64; ++k) {
            const Json& e = list.at(k);
            const std::string version = python::VersionIn(e["version"].asString()), path = e["path"].asString();
            if (!version.empty() && python::IsWslPath(path)) g_wsl[distro].emplace_back(version, path);
        }
    }
}

void SaveSettings() {
    Json j = Json::MakeObject(), wsl = Json::MakeObject();
    const Json before = plugin::Setting("python");
    for (size_t i = 0; before.isObject() && i < before.objectSize(); ++i)
        if (before.keyAt(i) != "wsl") j.set(before.keyAt(i), before[before.keyAt(i)]);
    for (const auto& [distro, list] : g_wsl) {
        Json a = Json::MakeArray();
        for (const auto& [version, path] : list) {
            Json o = Json::MakeObject();
            o.set("version", Json(version));
            o.set("path", Json(path));
            a.push(o);
        }
        wsl.set(distro, a);
    }
    j.set("wsl", wsl);
    std::string error;
    if (!plugin::SaveSetting("python", j, &error)) plugin::ErrorBanner("Couldn't save what was found in WSL: " + error, 6000, kHelpSettingsFile);
}

void ScanWsl() {
    if (g_scanning) return;
    const std::vector<std::string> distros = Distros();
    if (distros.empty()) {
        plugin::HelpBanner("No WSL distributions are installed.", 5000, kHelpTrouble);
        return;
    }
    plugin::Banner("Looking for Python in " + std::to_string(distros.size()) +
                       (distros.size() == 1 ? " WSL distribution..." : " WSL distributions..."),
                   6000);
    if (g_scanner.joinable()) g_scanner.join();
    g_scanning = true;
    g_scanned.clear();
    g_scanProblems.clear();
    g_scanJob = plugin::MakeKillJob();
    g_scanner = std::thread([distros] {
        Guarded("Looking for Python in WSL", [&] {
            for (const std::string& d : distros) {
                std::string output;
                const std::wstring cmd = L"wsl.exe -d " + Utf8ToWide(d) + L" -- sh -lc '" + Utf8ToWide(python::WslProbeCommand()) + L"'";
                if (!plugin::RunAndRead(cmd, 60000, output, g_scanJob)) {
                    g_scanProblems.push_back(d);
                    continue;
                }
                g_scanned[d] = python::ParseWslProbe(output);
            }
        });
        g_mailbox.Post(kScanDone);
    });
    if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "python");
}

// On the window's thread, when looking in WSL has finished.
void ScanFinished() {
    if (g_scanner.joinable()) g_scanner.join();
    if (g_scanJob) CloseHandle(g_scanJob);
    g_scanJob = nullptr;
    g_scanning = false;
    size_t found = 0;
    for (const auto& [distro, list] : g_scanned) {
        found += list.size();
        if (list.empty()) g_wsl.erase(distro);
        else g_wsl[distro] = list;
    }
    SaveSettings();
    Discover();
    std::string news = found ? "Found " + std::to_string(found) + (found == 1 ? " Python" : " Pythons") + " in WSL"
                             : "No Python was found in WSL";
    if (!g_scanProblems.empty()) news += "; " + g_scanProblems.front() + " didn't answer";
    if (g_scanProblems.empty()) plugin::Banner(news, 6000);
    else plugin::HelpBanner(news, 6000, kHelpTrouble);
    if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "python");
}

// ---- The plugin ----

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    g_mailbox.Open(L"TermiNousPythonPlugin", [](WPARAM what, LPARAM) {
        if (what == kScanDone) ScanFinished();
        else if (what == kChanged && plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "python");
    });
    LoadSettings();
    Discover();
    return 1;
}

void Unload() {
    plugin::EndJobAndJoin(g_scanJob, g_scanner);
    g_scanning = false;
    g_mailbox.Close();
    g_installs.clear();
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    const TnSection s{kSection, kColor, "No Python found. Install one from python.org or the Microsoft Store."};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    for (const Install& i : g_installs) {
        TnProfile p{};
        p.id = i.id.c_str();
        p.name = i.name.c_str();
        p.section = kSection;
        p.kind = "local";
        p.icon = "py";
        p.color = kColor;
        p.commandLine = i.commandLine.c_str();
        p.sessionName = i.sessionName.c_str();
        p.iconFile = i.icon.empty() ? nullptr : i.icon.c_str();
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add || std::string(section) != kSection) return;
    // Looked for again each time the menu opens, so a Python installed while Termi-nous runs shows up. A change is
    // reported a moment later, not from inside the host's building of this menu.
    std::vector<std::string> before;
    for (const Install& i : g_installs) before.push_back(i.id + "\n" + i.name + "\n" + i.commandLine);
    Discover();
    std::vector<std::string> after;
    for (const Install& i : g_installs) after.push_back(i.id + "\n" + i.name + "\n" + i.commandLine);
    if (after != before) g_mailbox.Post(kChanged);
    const TnMenuItem item{"scanWsl", g_scanning ? "Looking for Python in WSL..." : "Look for Python in WSL", nullptr};
    add(context, &item);
}

void MenuItemChosen(const char* id) {
    if (id && std::string(id) == "scanWsl") ScanWsl();
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand scan{"scanWsl", "Look for Python in WSL", nullptr};
    add(context, &scan);
}

void RunCommand(const char* id) {
    if (id && std::string(id) == "scanWsl") ScanWsl();
}

void SettingsChanged() {
    LoadSettings();
    Discover();
}

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Pythons found", std::to_string(g_installs.size())});
    for (const Install& i : g_installs) items.push_back({i.name, i.commandLine});
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"rescan", "Look again in Windows"},
        {"scanWsl", "Look for Python in WSL"},
    };
    plugin::ProvideSettingsTab(context, provide, "Python",
                               "Python's interactive prompt for each version installed, in a Python tab.",
                               "Found in Windows each time the tab's menu opens: python.org's and the Microsoft Store's, "
                               "the Python install manager's, conda environments, pyenv-win, uv, Scoop and the PATH. "
                               "WSL is looked in when you ask, and what was found is kept in settings.json.",
                               items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId) return 0;
    const std::string id = actionId;
    if (id == "rescan") {
        Discover();
        if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "python");
        return 1;
    }
    if (id == "scanWsl") {
        ScanWsl();
        return 1;
    }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "python",
    "Python",
    "Python's interactive prompt for each version installed, in Windows and WSL, in a tab of its own.",
    "1.0",
    Load,
    nullptr,  // can always unload: its sessions are Python's, not the plugin's
    Unload,
    Sections,
    Profiles,
    SectionMenu,
    MenuItemChosen,
    nullptr,  // Variants
    nullptr,  // OpenSession
    Commands,
    RunCommand,
    nullptr,  // ShowSettings
    nullptr,  // BarMarkClicked
    SettingsChanged,
    nullptr,  // VariantChosen
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
