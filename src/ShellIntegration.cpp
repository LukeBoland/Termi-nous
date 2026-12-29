#include "ShellIntegration.h"

#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>

#include <algorithm>
#include <fstream>
#include <iterator>

#include "Json.h"
#include "Utf.h"
#include "Workspace.h"

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace tn {

LaunchRequest ParseLaunchArgs(const std::vector<std::string>& args) {
    LaunchRequest r;
    for (size_t i = 1; i + 1 < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--dir" || a == "-d") {
            r.dir = args[++i];
            // "C:\" in quotes reaches a program as C:" (the backslash escapes the quote): put it back.
            if (r.dir.size() >= 2 && r.dir.back() == '"') r.dir.back() = '\\';
            while (r.dir.size() > 3 && (r.dir.back() == '\\' || r.dir.back() == '/')) r.dir.pop_back();
        } else if (a == "--profile" || a == "-p") {
            r.profile = args[++i];
        } else if (a == "--workspace" || a == "-w") {
            r.workspace = args[++i];
        }
    }
    // They go to the running Termi-nous a line each: a line break in one would start another.
    for (std::string* s : {&r.dir, &r.profile, &r.workspace})
        if (s->find_first_of("\r\n") != std::string::npos) s->clear();
    return r;
}

std::string EncodeLaunchRequest(const LaunchRequest& r) {
    // None of them can have a line break in it: that would be read as the start of the next.
    for (const std::string* one : {&r.dir, &r.profile, &r.workspace})
        if (one->find('\n') != std::string::npos) return "\n";
    return r.dir + '\n' + r.profile + (r.workspace.empty() ? std::string() : '\n' + r.workspace);
}

// dir, profile and (from this version) workspace, a line each.
LaunchRequest DecodeLaunchRequest(const std::string& text) {
    LaunchRequest r;
    const size_t nl = text.find('\n');
    if (nl == std::string::npos) return r;
    r.dir = text.substr(0, nl);
    r.profile = text.substr(nl + 1);
    const size_t nl2 = r.profile.find('\n');
    if (nl2 != std::string::npos) {
        r.workspace = r.profile.substr(nl2 + 1);
        r.profile.resize(nl2);
        if (r.workspace.find('\n') != std::string::npos) r.profile.clear(), r.workspace.clear();
    }
    return r;
}

namespace {

// Where the menu goes: folders, the background of an open folder, and drives.
constexpr const wchar_t* kPlaces[] = {L"Software\\Classes\\Directory\\shell\\",
                                      L"Software\\Classes\\Directory\\Background\\shell\\",
                                      L"Software\\Classes\\Drive\\shell\\"};

std::wstring SelfPath() {
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    return self;
}

bool ReadString(const std::wstring& key, std::wstring& value) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS)
        return false;
    std::wstring buf(size / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS)
        return false;
    value = buf.c_str();
    return true;
}

LSTATUS SetString(HKEY key, const wchar_t* name, const std::wstring& value) {
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                          static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
}

std::string Describe(LSTATUS status) {
    wchar_t* text = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   static_cast<DWORD>(status), 0, reinterpret_cast<wchar_t*>(&text), 0, nullptr);
    std::string s = text ? WideToUtf8(text) : "error " + std::to_string(status);
    if (text) LocalFree(text);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

}  // namespace

std::wstring ExplorerMenuCommand() { return L"\"" + SelfPath() + L"\" --dir \"%V\""; }

bool ExplorerMenuInstalled(const wchar_t* verb) {
    std::wstring command;
    return ReadString(std::wstring(kPlaces[0]) + verb + L"\\command", command) && !command.empty();
}

bool SetExplorerMenu(bool on, std::string* error, const wchar_t* verb) {
    LSTATUS status = ERROR_SUCCESS;
    for (const wchar_t* place : kPlaces) {
        const std::wstring key = std::wstring(place) + verb;
        if (!on) {
            const LSTATUS s = RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
            if (s != ERROR_SUCCESS && s != ERROR_FILE_NOT_FOUND && status == ERROR_SUCCESS) status = s;
            continue;
        }
        HKEY k = nullptr, command = nullptr;
        LSTATUS s = RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE | KEY_CREATE_SUB_KEY,
                                    nullptr, &k, nullptr);
        if (s == ERROR_SUCCESS) {
            s = SetString(k, nullptr, L"Open in Termi-nous");
            if (s == ERROR_SUCCESS) s = SetString(k, L"Icon", L"\"" + SelfPath() + L"\",0");
            if (s == ERROR_SUCCESS)
                s = RegCreateKeyExW(k, L"command", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &command, nullptr);
            if (s == ERROR_SUCCESS) s = SetString(command, nullptr, ExplorerMenuCommand());
            if (command) RegCloseKey(command);
            RegCloseKey(k);
        }
        if (s != ERROR_SUCCESS && status == ERROR_SUCCESS) status = s;
    }
    if (status != ERROR_SUCCESS && on) SetExplorerMenu(false, nullptr, verb);  // not half there
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    if (status != ERROR_SUCCESS && error) *error = Describe(status);
    return status == ERROR_SUCCESS;
}

namespace {

// A name that can go on a command line in quotes.
bool LaunchableName(const std::string& name) {
    return !name.empty() && name.size() <= 100 && name.find_first_of("\"\r\n") == std::string::npos && name.back() != '\\';
}

bool LaunchableProfile(const Profile& p) {
    return !p.hidden && !p.chooseVariant && p.elevated == ElevatedShell::None && LaunchableName(p.name);
}

}  // namespace

std::vector<JumpTask> JumpListTasks(const std::vector<Profile>& profiles, size_t limit,
                                    const std::vector<std::string>& workspaces) {
    std::vector<JumpTask> tasks;
    for (const Profile& p : profiles) {
        if (tasks.size() >= limit) break;
        if (!LaunchableProfile(p)) continue;
        // By guid when another profile has the same name (an RDP and a VNC host for one computer).
        const bool shared = std::count_if(profiles.begin(), profiles.end(),
                                          [&](const Profile& o) { return o.name == p.name; }) > 1;
        tasks.push_back({p.name, shared && LaunchableName(p.guid) ? p.guid : p.name});
    }
    size_t added = 0;
    for (const std::string& w : workspaces) {
        if (added >= 5) break;
        if (!LaunchableName(w)) continue;
        tasks.push_back({"Workspace: " + w, "", w});
        ++added;
    }
    return tasks;
}

std::string LaunchIndexJson(const std::vector<Profile>& profiles, const std::vector<std::string>& workspaces,
                            const std::string& exe) {
    Json root = Json::MakeObject();
    root.set("version", 1);
    root.set("exe", exe);
    Json list = Json::MakeArray();
    for (const Profile& p : profiles) {
        if (!LaunchableProfile(p)) continue;
        Json item = Json::MakeObject();
        item.set("name", p.name);
        item.set("section", SectionNameFor(p));
        // Whether it can start in a folder (--dir): the shells of this PC and WSL, not a plugin's sessions.
        if (p.pluginProfile.empty() && (p.kind == "local" || p.kind == "wsl")) item.set("folder", true);
        list.push(item);
    }
    root.set("profiles", list);
    Json names = Json::MakeArray();
    for (const std::string& w : workspaces)
        if (LaunchableName(w)) names.push(w);
    root.set("workspaces", names);
    return root.Dump(2);
}

bool WriteLaunchIndex(const std::vector<Profile>& profiles, const std::vector<std::string>& workspaces,
                      std::string* error) {
    const std::wstring dir = SettingsDirectory();
    if (dir.empty()) return false;
    const std::wstring path = dir + L"\\launchers.json";
    const std::string text = LaunchIndexJson(profiles, workspaces, WideToUtf8(SelfPath()));
    if (std::ifstream in(path, std::ios::binary); in) {
        const std::string old((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (old == text) return true;
    }
    // Written beside and moved over, so that a reader never sees half of it.
    const std::wstring temp = path + L".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out || !out.write(text.data(), static_cast<std::streamsize>(text.size()))) {
            if (error) *error = "launchers.json couldn't be written";
            return false;
        }
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(temp.c_str());
        if (error) *error = "launchers.json couldn't be replaced";
        return false;
    }
    return true;
}

bool UpdateJumpList(const std::vector<JumpTask>& tasks, std::string* error) {
    auto fail = [&](const char* what, HRESULT hr) {
        if (error) *error = std::string(what) + " failed (" + std::to_string(static_cast<long>(hr)) + ")";
        return false;
    };
    ICustomDestinationList* list = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&list));
    if (FAILED(hr)) return fail("CoCreateInstance(DestinationList)", hr);
    if (tasks.empty()) {
        hr = list->DeleteList(nullptr);
        list->Release();
        return SUCCEEDED(hr) || fail("DeleteList", hr);
    }
    UINT slots = 0;
    IObjectArray* removed = nullptr;
    hr = list->BeginList(&slots, IID_PPV_ARGS(&removed));
    if (removed) removed->Release();
    if (FAILED(hr)) {
        list->Release();
        return fail("BeginList", hr);
    }
    IObjectCollection* items = nullptr;
    hr = CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&items));
    const std::wstring self = SelfPath();
    for (size_t i = 0; SUCCEEDED(hr) && i < tasks.size(); ++i) {
        IShellLinkW* link = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) continue;
        const std::wstring title = Utf8ToWide(tasks[i].title);
        link->SetPath(self.c_str());
        const bool workspace = !tasks[i].workspace.empty();
        link->SetArguments(workspace ? (L"--workspace \"" + Utf8ToWide(tasks[i].workspace) + L"\"").c_str()
                                     : (L"--profile \"" + Utf8ToWide(tasks[i].profile) + L"\"").c_str());
        link->SetIconLocation(self.c_str(), 0);
        link->SetDescription(workspace ? (L"Open the sessions of the " + Utf8ToWide(tasks[i].workspace) + L" workspace").c_str()
                                       : (L"New " + title + L" session").c_str());
        // A task's name is the link's title property.
        IPropertyStore* props = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&props)))) {
            PROPVARIANT value;
            PropVariantInit(&value);
            value.vt = VT_LPWSTR;
            value.pwszVal = static_cast<wchar_t*>(CoTaskMemAlloc((title.size() + 1) * sizeof(wchar_t)));
            if (value.pwszVal) {
                wcscpy_s(value.pwszVal, title.size() + 1, title.c_str());
                props->SetValue(PKEY_Title, value);
                props->Commit();
            }
            PropVariantClear(&value);
            props->Release();
        }
        items->AddObject(link);
        link->Release();
    }
    IObjectArray* array = nullptr;
    if (SUCCEEDED(hr)) hr = items->QueryInterface(IID_PPV_ARGS(&array));
    if (SUCCEEDED(hr)) hr = list->AddUserTasks(array);
    if (SUCCEEDED(hr)) hr = list->CommitList();
    else list->AbortList();
    if (array) array->Release();
    if (items) items->Release();
    list->Release();
    return SUCCEEDED(hr) || fail("Jump List", hr);
}

void RefreshExplorerMenu(const wchar_t* verb) {
    std::wstring command;
    if (!ReadString(std::wstring(kPlaces[0]) + verb + L"\\command", command) || command.size() < 2 || command[0] != L'"')
        return;
    const std::wstring path = command.substr(1, command.find(L'"', 1) - 1);
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) SetExplorerMenu(true, nullptr, verb);
}

}  // namespace tn
