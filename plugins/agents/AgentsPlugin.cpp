// The AI Agents plugin: a tab of the AI coding agents that run in a terminal, installed in Windows or in WSL, each
// started in a project folder chosen when it opens; and of the local models Ollama and llama.cpp have, to chat with in
// a terminal (and llama.cpp's server for one, which the AI Assistant finds).
#include <algorithm>
#include <atomic>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "Agents.h"
#include "CommandLinesDialog.h"
#include "CustomAgentsDialog.h"
#include "Utf.h"

#include <shlobj.h>
#include <shobjidl.h>

namespace {

using namespace tn;
using namespace tn::agents;

constexpr char kSection[] = "AI Agents";
constexpr uint32_t kSectionColor = 0x7C3AED;
constexpr char kChoose[] = "?choose";

struct Install {
    std::string profileId, name, sessionName, commandLine, kind;
    unsigned color = 0;
    bool chooseFolder = true;  // an agent starts in a project folder; a model's chat or server needs none
    const char* icon = "\xE2\x9C\xA8";
    std::string group;       // whose flags it takes: an agent's id, "ollama", "llamacpp" or "llamacpp-server"
    std::string head, tail;  // its command line on either side of the flags (ComposeCommandLine)
};

// Your own changes to the command lines, under aiAgents in settings.json: flags added to each of a group's ("flags"),
// extra flags added to one entry alone ("entryFlags", by profile id), and whole command lines of entries' own
// ("commandLines", by profile id).
std::map<std::string, std::string> g_flags;
std::map<std::string, std::string> g_entryFlags;
std::map<std::string, std::string> g_commandLines;
// Agents you added (aiAgents.custom): in the tab as "custom:" + id, taking flags as "custom:" + id.
std::vector<CustomAgent> g_custom;
std::vector<Json> g_customLeftOut;  // entries in settings.json that couldn't be read: kept as they are, and shown
std::vector<std::pair<std::string, std::string>> g_customProblems;  // their names and what is wrong
constexpr unsigned kCustomColor = 0x0EA5E9;
constexpr char kCustomIcon[] = "\xF0\x9F\x94\xA7";  // a wrench

std::string Lookup(const std::map<std::string, std::string>& map, const std::string& key) {
    const auto it = map.find(key);
    return it == map.end() ? std::string() : CleanFlags(it->second);
}

// What an entry runs without a command line of its own: its default, with its group's flags and its own extra flags.
std::string DefaultCommandLine(const Install& i, const std::map<std::string, std::string>& flags,
                               const std::map<std::string, std::string>& entryFlags) {
    return ComposeCommandLine(i.head, JoinFlags(Lookup(flags, i.group), Lookup(entryFlags, i.profileId)), i.tail);
}

std::string EffectiveCommandLine(const Install& i, const std::map<std::string, std::string>& flags,
                                 const std::map<std::string, std::string>& entryFlags,
                                 const std::map<std::string, std::string>& lines) {
    const std::string own = Lookup(lines, i.profileId);
    return own.empty() ? DefaultCommandLine(i, flags, entryFlags) : own;
}

// The flags' group as shown: "Claude Code", "Ollama models", "llama.cpp chats", "llama.cpp servers".
std::string GroupName(const std::string& group) {
    if (group == "ollama") return "Ollama models";
    if (group == "llamacpp") return "llama.cpp chats";
    if (group == "llamacpp-server") return "llama.cpp servers";
    if (group.rfind("custom:", 0) == 0)
        for (const CustomAgent& c : g_custom)
            if ("custom:" + c.id == group) return c.name;
    const Agent* a = FindAgent(group);
    return a ? a->name : group;
}

// Local models: Ollama's, and llama.cpp's (a chat, and a server the AI Assistant finds).
constexpr unsigned kOllamaColor = 0xE5E7EB;
constexpr unsigned kLlamaCppColor = 0x84CC16;
constexpr char kLlamaIcon[] = "\xF0\x9F\xA6\x99";  // a llama
constexpr char kLlamaServerPort[] = "8080";        // llama-server's own, which the AI Assistant tries
bool g_ollamaInstalled = false, g_llamaCppInstalled = false;
int g_ollamaModels = 0, g_llamaCppModels = 0;

struct BrokenInstall {
    std::string id, name, path, reason;
    bool custom = false;  // one you added, whose program isn't there
};

std::vector<Install> g_installs;
std::vector<BrokenInstall> g_broken;
std::vector<std::string> g_recent;                       // folders agents were started in, latest first
std::map<std::string, std::vector<std::string>> g_wsl;   // distribution -> agents found there
plugin::Mailbox g_mailbox;
constexpr WPARAM kAgentsChanged = 1;  // in the mailbox: the agents found changed (0: a WSL scan finished)

// Looking in WSL, on a thread of its own: starting a distribution can take a while.
std::thread g_scanner;
std::atomic<bool> g_scanning{false}, g_stopScan{false};
HANDLE g_scanJob = nullptr;  // ends the wsl.exe processes if the plugin is unloaded meanwhile
std::map<std::string, std::vector<std::string>> g_scanned;
std::vector<std::string> g_scanProblems;

std::wstring Expand(const wchar_t* s) {
    wchar_t buf[32768];
    const DWORD n = ExpandEnvironmentStringsW(s, buf, 32768);
    return n > 0 && n <= 32768 ? std::wstring(buf) : std::wstring();
}

bool IsFile(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsFolder(const std::string& p) {
    const DWORD a = GetFileAttributesW(Utf8ToWide(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// Where installers put agents: the PATH, and the folders their installers use even when the PATH this program started
// with doesn't have them yet.
// A PATH as the registry keeps it now (an installer may have changed it since this program started), expanded.
std::wstring RegistryPath(HKEY root, const wchar_t* key) {
    DWORD size = 0;
    if (RegGetValueW(root, key, L"Path", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, nullptr, &size) !=
            ERROR_SUCCESS ||
        size == 0)
        return {};
    std::wstring raw(size / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(root, key, L"Path", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, raw.data(), &size) !=
        ERROR_SUCCESS)
        return {};
    raw.resize(wcslen(raw.c_str()));
    return Expand(raw.c_str());
}

std::vector<std::wstring> SearchFolders() {
    std::vector<std::wstring> folders;
    // The PATH this program has, then the user's and the system's as they are now: winget's portable packages (such
    // as Antigravity CLI) go on the user's PATH, which a program started before the install doesn't have.
    const std::wstring paths[] = {Expand(L"%PATH%"), RegistryPath(HKEY_CURRENT_USER, L"Environment"),
                                  RegistryPath(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment")};
    for (const std::wstring& path : paths) {
        size_t start = 0;
        while (start <= path.size()) {
            const size_t end = path.find(L';', start);
            std::wstring part = path.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
            if (!part.empty() && std::none_of(folders.begin(), folders.end(), [&](const std::wstring& f) {
                    return _wcsicmp(f.c_str(), part.c_str()) == 0;
                }))
                folders.push_back(part);
            if (end == std::wstring::npos) break;
            start = end + 1;
        }
    }
    for (const wchar_t* extra : {L"%USERPROFILE%\\.local\\bin", L"%APPDATA%\\npm", L"%USERPROFILE%\\.bun\\bin",
                                 L"%LOCALAPPDATA%\\Microsoft\\WinGet\\Links", L"%USERPROFILE%\\.cargo\\bin",
                                 L"%LOCALAPPDATA%\\agy\\bin"})  // Antigravity CLI's own installer
        folders.push_back(Expand(extra));
    return folders;
}

// How to run what was found, either side of its flags: a program as it is, and a script such as npm's claude.cmd
// through cmd, its flags inside cmd's quotes.
void NativeParts(const std::wstring& file, std::string& head, std::string& tail) {
    const bool script = file.size() > 4 && (_wcsicmp(file.c_str() + file.size() - 4, L".cmd") == 0 ||
                                            _wcsicmp(file.c_str() + file.size() - 4, L".bat") == 0);
    const std::string quoted = "\"" + WideToUtf8(file) + "\"";
    head = script ? "cmd.exe /d /s /c \"" + quoted : quoted;
    tail = script ? "\"" : "";
}

// An entry found: its command line made from its parts and your changes.
void Add(Install i) {
    i.commandLine = EffectiveCommandLine(i, g_flags, g_entryFlags, g_commandLines);
    g_installs.push_back(std::move(i));
}

// An environment variable's value, or empty if it isn't set.
std::wstring Env(const wchar_t* name) {
    wchar_t buf[32768];
    const DWORD n = GetEnvironmentVariableW(name, buf, 32768);
    return n > 0 && n < 32768 ? std::wstring(buf, n) : std::wstring();
}

std::wstring Join(const std::wstring& folder, const std::wstring& name) {
    return folder.empty() ? name : folder + (folder.back() == L'\\' ? L"" : L"\\") + name;
}

// A program on the PATH or in one of `more` folders, or empty.
std::wstring FindProgram(const wchar_t* file, const std::vector<std::wstring>& more) {
    std::vector<std::wstring> folders = SearchFolders();
    folders.insert(folders.end(), more.begin(), more.end());
    for (const std::wstring& folder : folders) {
        if (folder.empty()) continue;
        const std::wstring path = Join(folder, file);
        std::string reason;
        if (IsFile(path) && CheckPeExecutable(path, reason)) return path;
    }
    return {};
}

// The files below `folder` (paths relative to it), to `depth` folders down, not following links to folders; at most
// `budget` entries looked at in all, so a huge folder can't hold up the menu.
void ListFiles(const std::wstring& folder, const std::wstring& relative, int depth, std::vector<std::wstring>& out,
               size_t& budget) {
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileExW(Join(Join(folder, relative), L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch,
                                   nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (budget == 0) break;
        --budget;
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        const std::wstring path = relative.empty() ? name : relative + L"\\" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth > 0 && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                ListFiles(folder, path, depth - 1, out, budget);
        } else {
            out.push_back(path);
        }
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}

std::string Quoted(const std::wstring& path) { return "\"" + WideToUtf8(path) + "\""; }

// Ollama's models, from its manifests (its server needn't be running), each chatted with by `ollama run`.
void DiscoverOllama() {
    const std::wstring ollama = FindProgram(L"ollama.exe", {Expand(L"%LOCALAPPDATA%\\Programs\\Ollama")});
    g_ollamaInstalled = !ollama.empty();
    g_ollamaModels = 0;
    if (!g_ollamaInstalled) return;
    std::wstring root = Env(L"OLLAMA_MODELS");
    if (root.empty()) root = Expand(L"%USERPROFILE%\\.ollama\\models");
    std::vector<std::string> names;
    for (const wchar_t* manifests : {L"manifests", L"manifests-v2"}) {
        std::vector<std::wstring> files;
        size_t budget = 5000;
        ListFiles(Join(root, manifests), L"", 4, files, budget);
        for (const std::wstring& f : files) {
            const std::string name = OllamaModelName(WideToUtf8(f));
            if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
        }
    }
    std::sort(names.begin(), names.end());
    for (const std::string& name : names) {
        Install i{"ollama:" + name, name + " (Ollama)", name + " (Ollama)", "", "local", kOllamaColor, false, kLlamaIcon,
                  "ollama", Quoted(ollama) + " run " + name, ""};
        Add(std::move(i));
    }
    g_ollamaModels = static_cast<int>(names.size());
}

// The folders llama.cpp is put in: its releases unzipped (C:\llama.cpp, as its instructions suggest), or built.
std::vector<std::wstring> LlamaCppFolders() {
    std::vector<std::wstring> out;
    for (const wchar_t* base : {L"C:\\llama.cpp", L"%USERPROFILE%\\llama.cpp", L"%LOCALAPPDATA%\\llama.cpp"}) {
        const std::wstring b = Expand(base);
        for (const wchar_t* sub : {L"", L"bin", L"build\\bin\\Release", L"build\\bin"}) out.push_back(Join(b, sub));
    }
    return out;
}

// llama.cpp's models: .gguf files in its download cache, Hugging Face's (where llama.cpp's -hf puts them now) and a
// models folder beside it. Each gets a chat (llama-cli) and a server (llama-server, which the AI Assistant finds).
void DiscoverLlamaCpp() {
    const std::vector<std::wstring> folders = LlamaCppFolders();
    const std::wstring cli = FindProgram(L"llama-cli.exe", folders);
    const std::wstring server = FindProgram(L"llama-server.exe", folders);
    g_llamaCppInstalled = !cli.empty() || !server.empty();
    g_llamaCppModels = 0;
    if (!g_llamaCppInstalled) return;
    std::vector<std::wstring> roots;
    if (const std::wstring cache = Env(L"LLAMA_CACHE"); !cache.empty()) roots.push_back(cache);
    roots.push_back(Expand(L"%LOCALAPPDATA%\\llama.cpp"));
    if (const std::wstring hub = Env(L"HF_HUB_CACHE"); !hub.empty()) roots.push_back(hub);
    if (const std::wstring home = Env(L"HF_HOME"); !home.empty()) roots.push_back(Join(home, L"hub"));
    roots.push_back(Expand(L"%USERPROFILE%\\.cache\\huggingface\\hub"));
    const std::wstring beside = (cli.empty() ? server : cli).substr(0, (cli.empty() ? server : cli).find_last_of(L'\\'));
    roots.push_back(Join(beside, L"models"));
    roots.push_back(Expand(L"%USERPROFILE%\\models"));
    std::vector<std::string> seen;  // by name: one model in several snapshots is offered once
    for (const std::wstring& root : roots) {
        std::vector<std::wstring> files;
        size_t budget = 20000;
        ListFiles(root, L"", 6, files, budget);
        std::sort(files.begin(), files.end());
        for (const std::wstring& f : files) {
            const size_t slash = f.find_last_of(L'\\');
            const std::string file = WideToUtf8(slash == std::wstring::npos ? f : f.substr(slash + 1));
            if (!IsChatGguf(file)) continue;
            const std::string name = GgufModelName(file);
            std::string key = name;
            for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
            seen.push_back(key);
            const std::wstring path = Join(root, f);
            // Your flags go after the defaults: llama.cpp takes the last of an option given twice.
            if (!cli.empty())
                Add({"llamacpp:" + key, name + " (llama.cpp)", name + " (llama.cpp)", "", "local", kLlamaCppColor, false,
                     kLlamaIcon, "llamacpp", Quoted(cli) + " -m " + Quoted(path), ""});
            if (!server.empty())
                Add({"llamacpp-server:" + key, name + " (llama.cpp server)", name + " (llama.cpp server)", "", "local",
                     kLlamaCppColor, false, kLlamaIcon, "llamacpp-server",
                     Quoted(server) + " -m " + Quoted(path) + " --host 127.0.0.1 --port " + kLlamaServerPort, ""});
        }
    }
    g_llamaCppModels = static_cast<int>(seen.size());
}

void ReadSettings() {
    const Json j = plugin::Setting("aiAgents");
    g_recent.clear();
    for (size_t i = 0; j["recentFolders"].isArray() && i < j["recentFolders"].size(); ++i)
        if (j["recentFolders"].at(i).isString()) g_recent.push_back(j["recentFolders"].at(i).asString());
    g_flags.clear();
    g_entryFlags.clear();
    g_commandLines.clear();
    for (const auto& [key, map] : {std::pair<const char*, std::map<std::string, std::string>*>{"flags", &g_flags},
                                   {"entryFlags", &g_entryFlags},
                                   {"commandLines", &g_commandLines}}) {
        const Json& o = j[key];
        for (size_t i = 0; o.isObject() && i < o.objectSize(); ++i)
            if (o[o.keyAt(i)].isString() && !CleanFlags(o[o.keyAt(i)].asString()).empty())
                (*map)[o.keyAt(i)] = CleanFlags(o[o.keyAt(i)].asString());
    }
    g_custom.clear();
    g_customLeftOut.clear();
    g_customProblems.clear();
    const Json& custom = j["custom"];
    for (size_t i = 0; custom.isArray() && i < custom.size(); ++i) {
        const Json& o = custom.at(i);
        if (!o.isObject()) continue;
        CustomAgent a;
        a.id = o["id"].isString() ? o["id"].asString() : "";
        a.name = o["name"].isString() ? o["name"].asString() : "";
        a.path = o["path"].isString() ? o["path"].asString() : "";
        a.options = o["options"].isString() ? o["options"].asString() : "";
        a.chooseFolder = !o["projectFolder"].isBool() || o["projectFolder"].asBool();
        std::vector<std::string> taken;
        for (const CustomAgent& c : g_custom) taken.push_back(c.id);
        if (!IsCustomAgentId(a.id) || std::find(taken.begin(), taken.end(), a.id) != taken.end())
            a.id = NewCustomAgentId(a.name, taken);
        const std::string problem = CheckCustomAgent(a, g_custom);
        if (problem.empty()) {
            g_custom.push_back(a);
        } else {  // written wrongly by hand: left out of the tab, but kept in settings.json for you to put right
            g_customLeftOut.push_back(o);
            g_customProblems.push_back({a.name.empty() ? "An agent you added" : a.name, problem});
        }
    }
    g_wsl.clear();
    const Json& wsl = j["wsl"];
    for (size_t i = 0; wsl.isObject() && i < wsl.objectSize(); ++i) {
        if (!IsDistroName(wsl.keyAt(i))) continue;  // only such a name goes on wsl.exe's command line
        const Json& list = wsl[wsl.keyAt(i)];
        for (size_t k = 0; list.isArray() && k < list.size(); ++k)
            if (FindAgent(list.at(k).asString())) g_wsl[wsl.keyAt(i)].push_back(list.at(k).asString());
    }
}

void SaveSettings() {
    Json j = Json::MakeObject(), recent = Json::MakeArray(), wsl = Json::MakeObject();
    // What else is under aiAgents (from a later version, or written by hand) is kept.
    const Json before = plugin::Setting("aiAgents");
    for (size_t i = 0; before.isObject() && i < before.objectSize(); ++i) {
        const std::string& key = before.keyAt(i);
        if (key != "recentFolders" && key != "wsl" && key != "flags" && key != "entryFlags" && key != "commandLines" &&
            key != "custom")
            j.set(key, before[key]);
    }
    for (const std::string& f : g_recent) recent.push(f);
    for (const auto& [distro, ids] : g_wsl) {
        Json list = Json::MakeArray();
        for (const std::string& id : ids) list.push(id);
        wsl.set(distro, list);
    }
    j.set("recentFolders", recent);
    j.set("wsl", wsl);
    if (!g_custom.empty() || !g_customLeftOut.empty()) {
        Json custom = Json::MakeArray();
        for (const CustomAgent& a : g_custom) {
            Json o = Json::MakeObject();
            o.set("id", Json(a.id));
            o.set("name", Json(a.name));
            o.set("path", Json(a.path));
            if (!a.options.empty()) o.set("options", Json(a.options));
            if (!a.chooseFolder) o.set("projectFolder", Json(false));
            custom.push(o);
        }
        for (const Json& o : g_customLeftOut) custom.push(o);
        j.set("custom", custom);
    }
    for (const auto& [key, map] : {std::pair<const char*, const std::map<std::string, std::string>*>{"flags", &g_flags},
                                   {"entryFlags", &g_entryFlags},
                                   {"commandLines", &g_commandLines}}) {
        Json o = Json::MakeObject();
        for (const auto& [k, v] : *map)
            if (!CleanFlags(v).empty()) o.set(k, CleanFlags(v));
        if (o.objectSize() > 0) j.set(key, o);
    }
    std::string error;
    if (!plugin::SaveSetting("aiAgents", j, &error)) plugin::ErrorBanner("The AI agents' settings couldn't be saved: " + error, 6000, kHelpSettingsFile);
}

// The file a custom agent's program is: its path (with %VARIABLES% expanded, and .exe, .com, .cmd or .bat tried after
// it if it has no extension), or a name looked for on the PATH. Empty, with why, if there is none it can run.
std::wstring ResolveCustomAgent(const CustomAgent& a, std::string& why) {
    const std::wstring path = Expand(Utf8ToWide(a.path).c_str());
    bool hasExtension = false;
    IsRunnableFile(a.path, &hasExtension);
    std::vector<std::wstring> names{path};
    if (!hasExtension)
        for (const wchar_t* ext : {L".exe", L".com", L".cmd", L".bat"}) names.push_back(path + ext);
    std::vector<std::wstring> candidates;
    if (path.find_first_of(L"\\/:") != std::wstring::npos) {
        candidates = names;
    } else {
        for (const std::wstring& folder : SearchFolders())
            if (!folder.empty())
                for (const std::wstring& n : names) candidates.push_back(Join(folder, n));
    }
    why = path.find_first_of(L"\\/:") != std::wstring::npos ? "There is no such program" : "It isn't on the PATH";
    for (const std::wstring& c : candidates) {
        if (!IsFile(c) || !IsRunnableFile(WideToUtf8(c))) continue;
        std::string reason;
        const bool script = IsRunnableFile(WideToUtf8(c)) && (_wcsicmp(c.c_str() + c.size() - 4, L".cmd") == 0 ||
                                                               _wcsicmp(c.c_str() + c.size() - 4, L".bat") == 0);
        if (script || CheckPeExecutable(c, reason)) return c;
        why = "It isn't a Windows program it can run (" + reason + ")";
    }
    return {};
}

// What a custom agent runs without flags of its own: its program and options, a script through cmd (NativeParts).
bool CustomParts(const CustomAgent& a, std::string& head, std::string& tail, std::string& why) {
    const std::wstring file = ResolveCustomAgent(a, why);
    if (file.empty()) return false;
    NativeParts(file, head, tail);
    head = ComposeCommandLine(head, a.options, "");
    return true;
}

// For the add and change window: what it would run, or why it can't.
std::string PreviewCustomAgent(const CustomAgent& a) {
    std::string head, tail, why;
    if (!CustomParts(a, head, tail, why)) return why + ": " + a.path;
    return ComposeCommandLine(head, JoinFlags(Lookup(g_flags, "custom:" + a.id), Lookup(g_entryFlags, "custom:" + a.id)),
                              tail);
}

void Discover() {
    g_installs.clear();
    g_broken.clear();
    const std::vector<std::wstring> folders = SearchFolders();
    for (const Agent& a : KnownAgents()) {
        std::wstring found;
        std::string brokenPath, brokenReason;
        for (const std::wstring& folder : folders) {
            if (folder.empty()) continue;
            for (const wchar_t* ext : {L".exe", L".cmd", L".bat"}) {
                const std::wstring file = folder + (folder.back() == L'\\' ? L"" : L"\\") + Utf8ToWide(a.command) + ext;
                if (!IsFile(file)) continue;
                std::string bp, br;
                if (ValidateAgentCandidate(file, folder, bp, br)) {
                    found = file;
                    break;
                }
                if (brokenPath.empty()) {
                    brokenPath = std::move(bp);
                    brokenReason = std::move(br);
                }
            }
            if (!found.empty()) break;
        }
        if (!found.empty()) {
            Install i{std::string("native:") + a.id, a.name, a.name, "", "local", a.color};
            i.group = a.id;
            NativeParts(found, i.head, i.tail);
            Add(std::move(i));
        } else if (!brokenPath.empty()) {
            g_broken.push_back({a.id, a.name, brokenPath, brokenReason});
        }
    }
    for (const auto& [distro, ids] : g_wsl) {
        for (const std::string& id : ids) {
            const Agent* a = FindAgent(id);
            if (!a) continue;
            // A login shell, so that what sets up its PATH (nvm, ~/.local/bin) has run.
            Install i{"wsl:" + distro + ":" + id, std::string(a->name) + " (" + distro + ")",
                      std::string(a->name) + " (" + distro + ")", "", "wsl", a->color};
            i.group = id;
            i.head = "wsl.exe -d " + distro + " -- bash -lic \"exec " + a->command;
            i.tail = "\"";
            Add(std::move(i));
        }
    }
    for (const CustomAgent& c : g_custom) {
        Install i{"custom:" + c.id, c.name, c.name, "", "local", kCustomColor, c.chooseFolder, kCustomIcon, "custom:" + c.id};
        std::string why;
        if (CustomParts(c, i.head, i.tail, why)) Add(std::move(i));
        else g_broken.push_back({"custom:" + c.id, c.name, c.path, why, true});
    }
    for (size_t k = 0; k < g_customProblems.size(); ++k)
        g_broken.push_back({"custom-left-out:" + std::to_string(k), g_customProblems[k].first, "settings.json",
                            g_customProblems[k].second, true});
    DiscoverOllama();
    DiscoverLlamaCpp();
}

// The WSL distributions, as Windows has them registered.
std::vector<std::string> Distros() {
    std::vector<std::string> out;
    HKEY lxss = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss", 0, KEY_READ, &lxss) != ERROR_SUCCESS)
        return out;
    wchar_t sub[256];
    for (DWORD i = 0;; ++i) {
        DWORD len = 256;
        if (RegEnumKeyExW(lxss, i, sub, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        wchar_t name[256] = {};
        DWORD size = sizeof(name);
        if (RegGetValueW(lxss, sub, L"DistributionName", RRF_RT_REG_SZ, nullptr, name, &size) != ERROR_SUCCESS) continue;
        const std::string n = WideToUtf8(name);
        if (n.rfind("docker-desktop", 0) == 0 || !IsDistroName(n)) continue;
        out.push_back(n);
    }
    RegCloseKey(lxss);
    return out;
}

void ScanWsl() {
    if (g_scanning) return;
    const std::vector<std::string> distros = Distros();
    if (distros.empty()) {
        plugin::HelpBanner("No WSL distributions are installed.", 5000, kHelpTrouble);
        return;
    }
    plugin::Banner("Looking for AI agents in " + std::to_string(distros.size()) +
                       (distros.size() == 1 ? " WSL distribution..." : " WSL distributions..."),
                   6000);
    g_scanning = true;
    g_stopScan = false;
    g_scanned.clear();
    g_scanProblems.clear();
    g_scanJob = plugin::MakeKillJob();
    g_scanner = std::thread([distros] {
        Guarded("Looking for AI agents in WSL", [&] {
            for (const std::string& d : distros) {
                if (g_stopScan) return;
                std::string output;
                const std::wstring cmd = L"wsl.exe -d " + Utf8ToWide(d) + L" -- bash -lic '" + Utf8ToWide(WslProbeCommand()) + L"'";
                if (!plugin::RunAndRead(cmd, 60000, output, g_scanJob)) {
                    g_scanProblems.push_back(d);
                    continue;
                }
                g_scanned[d] = ParseProbe(output);
            }
        });
        if (!g_stopScan) g_mailbox.Post();
    });
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "agents");
}

// On the window's thread, when looking in WSL has finished.
void ScanFinished() {
    if (g_scanner.joinable()) g_scanner.join();
    if (g_scanJob) CloseHandle(g_scanJob);
    g_scanJob = nullptr;
    g_scanning = false;
    int found = 0;
    for (const auto& [distro, ids] : g_scanned) {
        found += static_cast<int>(ids.size());
        if (ids.empty()) g_wsl.erase(distro);
        else g_wsl[distro] = ids;
    }
    SaveSettings();
    Discover();
    std::string news = found ? "Found " + std::to_string(found) + (found == 1 ? " AI agent" : " AI agents") + " in WSL"
                             : "No AI agents were found in WSL";
    if (!g_scanProblems.empty()) news += "; " + g_scanProblems.front() + " didn't answer";
    if (g_scanProblems.empty()) plugin::Banner(news, 6000);
    else plugin::HelpBanner(news, 6000, kHelpTrouble);
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "agents");
}

// The Command Lines window, over `owner`: your flags and command lines saved, and the entries made again with them.
void EditCommandLines(HWND owner) {
    Discover();  // what is installed now
    std::vector<CommandLineEntry> entries;
    for (const Install& i : g_installs)
        entries.push_back({i.profileId, i.name, i.group, GroupName(i.group), i.head, i.tail});
    std::map<std::string, std::string> flags = g_flags, entryFlags = g_entryFlags, lines = g_commandLines;
    if (!tn::agents::EditCommandLines(owner ? owner : plugin::MainWindow(), entries, flags, entryFlags, lines)) return;
    g_flags = flags;
    g_entryFlags = entryFlags;
    g_commandLines = lines;
    SaveSettings();
    Discover();
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "agents");
}

// After your agents changed: saved, and the tab made again with them.
void CustomAgentsChanged() {
    SaveSettings();
    Discover();
    plugin::Host()->ContributionsChanged(plugin::Host()->host, "agents");
}

// The window to add an agent, over `owner`.
void AddAgent(HWND owner) {
    CustomAgent a;
    if (!EditCustomAgent(owner ? owner : plugin::MainWindow(), a, g_custom, PreviewCustomAgent)) return;
    std::vector<std::string> taken;
    for (const CustomAgent& c : g_custom) taken.push_back(c.id);
    a.id = NewCustomAgentId(a.name, taken);
    g_custom.push_back(a);
    CustomAgentsChanged();
    std::string why;
    if (ResolveCustomAgent(a, why).empty())
        plugin::HelpBanner(a.name + " was added, but its program can't be found: " + why + ".", 6000, HelpAt{"An agent you add"});
    else
        plugin::Banner(a.name + " is in the AI Agents tab.", 6000);
}

// "Your Agents", over `owner`: what was removed takes its flags and command line with it.
void ManageAgents(HWND owner) {
    std::vector<CustomAgent> agents = g_custom;
    if (!ManageCustomAgents(owner ? owner : plugin::MainWindow(), agents, PreviewCustomAgent)) return;
    for (const CustomAgent& old : g_custom) {
        if (std::any_of(agents.begin(), agents.end(), [&](const CustomAgent& a) { return a.id == old.id; })) continue;
        g_flags.erase("custom:" + old.id);
        g_entryFlags.erase("custom:" + old.id);
        g_commandLines.erase("custom:" + old.id);
    }
    g_custom = agents;
    CustomAgentsChanged();
}

// Asks for a project folder. False if cancelled.
bool PickFolder(std::string& out) {
    std::wstring folder;
    if (!plugin::PickFolder(plugin::MainWindow(), L"Start the agent in", folder)) return false;
    out = WideToUtf8(folder);
    return true;
}

// The folder of the session in use, if an agent can start there.
std::string ActiveFolder() {
    std::string folder;
    plugin::Host()->GetActiveSession(plugin::Host()->host, &folder, [](void* context, const TnActiveSession* s) {
        const std::string kind = s->kind ? s->kind : "", cmd = s->commandLine ? s->commandLine : "";
        *static_cast<std::string*>(context) =
            WindowsFolder(s->workingDirectory ? s->workingDirectory : "", kind == "wsl" ? DistroOf(cmd) : "");
    });
    return IsFolder(folder) ? folder : std::string();
}

int Load(const TnHostApi* host, char* error, size_t errorSize) {
    plugin::Host() = host;
    if (!g_mailbox.Open(L"TermiNousAgentsPlugin", [](WPARAM what, LPARAM) {
            if (what == kAgentsChanged) plugin::Host()->ContributionsChanged(plugin::Host()->host, "agents");
            else ScanFinished();
        })) {
        plugin::CopyOut("Its window couldn't be made.", error, errorSize);
        plugin::Host() = nullptr;
        return 0;
    }
    ReadSettings();
    Discover();
    return 1;
}

int CanUnload(char* why, size_t size) {
    if (!g_scanning) return 1;
    plugin::CopyOut("It is still looking for agents in WSL. Try again when it has finished.", why, size);
    return 0;
}

void Unload() {
    g_stopScan = true;
    plugin::EndJobAndJoin(g_scanJob, g_scanner);  // ends wsl.exe, so the scan finishes at once
    g_scanning = false;
    g_mailbox.Close();
    g_installs.clear();
    g_broken.clear();
    plugin::Host() = nullptr;
}

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    const TnSection s{kSection, kSectionColor, "No AI agents found"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    for (const Install& i : g_installs) {
        TnProfile p{};
        p.id = i.profileId.c_str();
        p.name = i.name.c_str();
        p.section = kSection;
        p.kind = i.kind.c_str();
        p.icon = i.icon;
        p.color = i.color;
        p.commandLine = i.commandLine.c_str();
        p.sessionName = i.sessionName.c_str();
        p.flags = i.chooseFolder ? TN_PROFILE_CHOOSE_VARIANT | TN_PROFILE_VARIANT_IS_FOLDER : 0;
        add(context, &p);
    }
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;  // null: nothing to do
    if (std::string(section) != kSection) return;
    // Looked for again each time the menu opens, so that an agent installed while Termi-nous runs shows up. A change
    // is reported a moment later, not from inside the host's building of this menu.
    std::vector<std::string> before;
    for (const Install& i : g_installs) before.push_back(i.profileId + "\n" + i.commandLine);
    Discover();
    std::vector<std::string> after;
    for (const Install& i : g_installs) after.push_back(i.profileId + "\n" + i.commandLine);
    if (after != before) g_mailbox.Post(kAgentsChanged);
    for (const BrokenInstall& b : g_broken) {
        const std::string itemId = "broken:" + b.id;
        const bool leftOut = b.id.rfind("custom-left-out:", 0) == 0;
        const std::string label = b.name + (leftOut ? " (not read from settings.json)"
                                            : b.custom ? " (program not found)"
                                                       : " (broken install)");
        const TnMenuItem warn{itemId.c_str(), label.c_str(), "fix"};
        add(context, &warn);
    }
    // Installed, with no models to offer: how to get one.
    if (g_ollamaInstalled && g_ollamaModels == 0) {
        const TnMenuItem none{"noOllamaModels", "Ollama: no models yet", "how"};
        add(context, &none);
    }
    if (g_llamaCppInstalled && g_llamaCppModels == 0) {
        const TnMenuItem none{"noLlamaCppModels", "llama.cpp: no models found", "how"};
        add(context, &none);
    }
    const TnMenuItem item{"scanWsl", g_scanning ? "Looking for agents in WSL..." : "Look for agents in WSL", nullptr};
    add(context, &item);
    const TnMenuItem lines{"editCommandLines", "Command lines and flags...", nullptr};
    add(context, &lines);
    const TnMenuItem addAgent{"addAgent", "Add an agent...", nullptr};
    add(context, &addAgent);
    if (!g_custom.empty()) {
        const TnMenuItem yours{"yourAgents", "Your agents...", nullptr};
        add(context, &yours);
    }
}

void MenuItemChosen(const char* id) {
    if (!id) return;  // null: nothing to do
    const std::string s(id);
    if (s == "scanWsl") {
        ScanWsl();
        return;
    }
    if (s == "editCommandLines") {
        EditCommandLines(nullptr);
        return;
    }
    if (s == "addAgent") {
        AddAgent(nullptr);
        return;
    }
    if (s == "yourAgents") {
        ManageAgents(nullptr);
        return;
    }
    if (s == "noOllamaModels") {
        plugin::HelpBanner("Ollama has no models yet: in a terminal, `ollama pull` and a model's name (such as llama3.2) "
                       "fetches one, and it shows up here.",
                       10000, kHelpTrouble);
        return;
    }
    if (s == "noLlamaCppModels") {
        plugin::HelpBanner("No .gguf models were found for llama.cpp. They are looked for in Hugging Face's cache "
                       "(%USERPROFILE%\\.cache\\huggingface\\hub, where `llama-cli -hf` puts them), llama.cpp's "
                       "(LLAMA_CACHE or %LOCALAPPDATA%\\llama.cpp), and a models folder beside llama.cpp.",
                       12000, kHelpTrouble);
        return;
    }
    if (s.rfind("broken:", 0) == 0) {
        const std::string agentId = s.substr(7);
        for (const BrokenInstall& b : g_broken) {
            if (b.id == agentId) {
                if (b.id.rfind("custom-left-out:", 0) == 0)
                    plugin::HelpBanner(b.name + " isn't in the tab: " + b.reason +
                                       " Put it right in settings.json, under aiAgents.custom.",
                                   10000, HelpAt{"An agent you add"});
                else if (b.custom)
                    plugin::ErrorBanner(b.name + " can't start: " + b.reason + ": " + b.path +
                                       ". Change its program in Your agents...",
                                   10000, HelpAt{"An agent you add"});
                else
                    plugin::ErrorBanner(b.name + " cannot start: " + b.path + " — " + b.reason +
                                       ". Reinstall the agent or run its postinstall script.",
                                   10000);
                return;
            }
        }
    }
}

// Where to start: the folder of the session in use, recent ones, or another.
void Variants(const char*, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!add) return;  // null: nothing to do
    const std::string here = ActiveFolder();
    std::vector<std::string> shown;
    auto offer = [&](const std::string& folder, const char* badge) {
        if (folder.empty() || std::find(shown.begin(), shown.end(), folder) != shown.end() || !IsFolder(folder)) return;
        shown.push_back(folder);
        const std::string label = "In " + folder;
        const TnMenuItem item{folder.c_str(), label.c_str(), badge};
        add(context, &item);
    };
    offer(here, "current");
    for (const std::string& f : g_recent) offer(f, "recent");
    offer(WideToUtf8(Expand(L"%USERPROFILE%")), "home");
    const TnMenuItem choose{kChoose, "Choose a folder...", nullptr};
    add(context, &choose);
}

int VariantChosen(const char*, char* variant, size_t size) {
    if (!variant) return 0;  // null: nothing to do
    std::string folder = variant;
    if (folder == kChoose && !PickFolder(folder)) return 0;
    g_recent = Remember(g_recent, folder);
    SaveSettings();
    plugin::CopyOut(folder, variant, size);
    return 1;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand scan{"scanWsl", "Look for AI Agents in WSL", nullptr};
    add(context, &scan);
    const TnCommand lines{"editCommandLines", "AI Agents: Command Lines and Flags...", nullptr};
    add(context, &lines);
    const TnCommand addAgent{"addAgent", "AI Agents: Add an Agent...", nullptr};
    add(context, &addAgent);
    const TnCommand yours{"yourAgents", "AI Agents: Your Agents...", nullptr};
    add(context, &yours);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "scanWsl") ScanWsl();
    if (std::string(id) == "editCommandLines") EditCommandLines(nullptr);
    if (std::string(id) == "addAgent") AddAgent(nullptr);
    if (std::string(id) == "yourAgents") ManageAgents(nullptr);
}

void SettingsChanged() {
    ReadSettings();
    Discover();
}

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<std::pair<std::string, std::string>> items;
    // Agents, not local models (an agent you added may start without asking for a folder).
    items.push_back({"Detected agents", std::to_string(std::count_if(g_installs.begin(), g_installs.end(), [](const Install& i) {
                         return i.group != "ollama" && i.group != "llamacpp" && i.group != "llamacpp-server";
                     }))});
    for (const Install& inst : g_installs) items.push_back({"Agent: " + inst.name, inst.commandLine});
    for (const BrokenInstall& b : g_broken) items.push_back({"Broken: " + b.name, b.path + " — " + b.reason});
    items.push_back({"Agents you added", std::to_string(g_custom.size())});
    items.push_back({"Ollama", g_ollamaInstalled ? std::to_string(g_ollamaModels) + " models" : "not found"});
    items.push_back({"llama.cpp", g_llamaCppInstalled ? std::to_string(g_llamaCppModels) + " models" : "not found"});
    items.push_back({"WSL distributions with agents", std::to_string(g_wsl.size())});
    items.push_back({"Recent project folders", std::to_string(g_recent.size())});
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"rescan", "Rescan Windows Agents"},
        {"scanWsl", "Scan WSL Agents"},
        {"editCommandLines", "Command Lines and Flags..."},
        {"addAgent", "Add an Agent..."},
        {"yourAgents", "Your Agents..."},
    };
    plugin::ProvideSettingsTab(
        context, provide, "AI Agents",
        "Auto-discovered terminal AI coding agents (Claude Code, Codex, Gemini, Copilot, Antigravity, Aider, etc.) in Windows and "
        "WSL, and chats with local models (Ollama, llama.cpp).",
        "Recent folders are saved automatically when launching agents from the AI Agents tab. Command Lines and Flags... "
        "adds flags to each kind (an agent, Ollama's models, llama.cpp's chats or servers) or changes one's command line. "
        "Add an Agent... puts one it doesn't know in the tab: its name, program and options.",
        items, actions);
}

int RunSettingsAction(const char* actionId, void* owner) {
    if (!actionId) return 0;
    const std::string id(actionId);
    if (id == "editCommandLines") {
        EditCommandLines(static_cast<HWND>(owner));
        return 1;
    }
    if (id == "addAgent") {
        AddAgent(static_cast<HWND>(owner));
        return 1;
    }
    if (id == "yourAgents") {
        ManageAgents(static_cast<HWND>(owner));
        return 1;
    }
    if (id == "rescan") {
        Discover();
        if (plugin::Host()) plugin::Host()->ContributionsChanged(plugin::Host()->host, "agents");
        return 1;
    }
    if (id == "scanWsl") { ScanWsl(); return 1; }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "agents",
    "AI Agents",
    "AI coding agents that run in a terminal (Claude Code, Codex CLI, Gemini CLI, GitHub Copilot CLI, Aider, OpenCode, "
    "Hermes, OpenClaw, Goose, OpenHands, Crush, Amp, Kimi CLI, Qwen Code, DeepSeek and the OmniRoute router), installed in Windows or in WSL, each "
    "started in the project folder you choose; and chats with the local models Ollama and llama.cpp have, and llama.cpp's "
    "server for the AI Assistant.",
    "1.0",
    Load,
    CanUnload,
    Unload,
    Sections,
    Profiles,
    SectionMenu,
    MenuItemChosen,
    Variants,
    nullptr,
    Commands,
    RunCommand,
    nullptr,
    nullptr,
    SettingsChanged,
    VariantChosen,
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
