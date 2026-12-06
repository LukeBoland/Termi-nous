#include "Autostart.h"

#include <windows.h>

#include <vector>

#include "Utf.h"

#pragma comment(lib, "advapi32.lib")

namespace tn {

namespace {

constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
// Task Manager's on/off switch for each Run value: 12 bytes, the first even when on (2, 6) and odd when off (3, 7).
constexpr const wchar_t* kApprovedKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

bool ReadRunValue(const wchar_t* name, std::wstring& value) {
    DWORD type = 0, size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, &type,
                     nullptr, &size) != ERROR_SUCCESS)
        return false;
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, &type,
                     buf.data(), &size) != ERROR_SUCCESS)
        return false;
    value = buf.data();
    return true;
}

bool TurnedOffInTaskManager(const wchar_t* name) {
    BYTE data[64] = {};
    DWORD size = sizeof(data);
    if (RegGetValueW(HKEY_CURRENT_USER, kApprovedKey, name, RRF_RT_REG_BINARY, nullptr, data, &size) != ERROR_SUCCESS)
        return false;
    return size > 0 && (data[0] & 1) != 0;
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

std::wstring StartAtLoginCommand() {
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    return L"\"" + self + L"\" " + kAtLoginArg;
}

bool StartsAtLogin(const wchar_t* name) {
    std::wstring value;
    return ReadRunValue(name, value) && !value.empty() && !TurnedOffInTaskManager(name);
}

bool SetStartAtLogin(bool on, std::string* error, const wchar_t* name) {
    LSTATUS status;
    if (on) {
        const std::wstring command = StartAtLoginCommand();
        HKEY key = nullptr;
        status = RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
        if (status == ERROR_SUCCESS) {
            status = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
                                    static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
            RegCloseKey(key);
        }
        // Turned off in Task Manager before: without its record, Windows takes the value as on.
        if (status == ERROR_SUCCESS) RegDeleteKeyValueW(HKEY_CURRENT_USER, kApprovedKey, name);
    } else {
        status = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, name);
        if (status == ERROR_FILE_NOT_FOUND) status = ERROR_SUCCESS;
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kApprovedKey, name);
    }
    if (status != ERROR_SUCCESS && error) *error = Describe(status);
    return status == ERROR_SUCCESS;
}

void RefreshStartAtLogin(const wchar_t* name) {
    std::wstring value;
    if (!StartsAtLogin(name) || !ReadRunValue(name, value)) return;
    // Only when the program it names has gone: another copy (a build being tried out) mustn't take it over.
    std::wstring path = value;
    if (!path.empty() && path[0] == L'"') {
        const size_t end = path.find(L'"', 1);
        path = path.substr(1, end == std::wstring::npos ? std::wstring::npos : end - 1);
    } else {
        path = path.substr(0, path.find(L' '));
    }
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) SetStartAtLogin(true, nullptr, name);
}

}  // namespace tn
