// On its own, so that a plugin can write to the error log without all of Config.cpp.
#ifdef _WIN32
#include "Config.h"

#include "Win32Common.h"

#include <shlobj.h>

namespace tn {

std::wstring SettingsDirectory() {
    PWSTR path = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &path))) {
        dir = std::wstring(path) + L"\\Termi-nous";
        CoTaskMemFree(path);
    } else {
        dir = L".\\Termi-nous";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

}  // namespace tn
#endif
