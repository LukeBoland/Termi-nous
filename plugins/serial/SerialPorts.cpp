#include "SerialPorts.h"

#include <algorithm>

#ifdef _WIN32
#include "Win32Common.h"
#include <setupapi.h>
#include "Utf.h"
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "advapi32.lib")
#endif

namespace tn {

std::vector<SerialPortInfo> EnumerateSerialPorts() {
    std::vector<SerialPortInfo> ports;
#ifdef _WIN32
    // The registry lists every port, including virtual ones that have no device entry.
    HKEY key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        for (DWORD i = 0;; ++i) {
            wchar_t name[256], value[256];
            DWORD nameLen = 256, size = sizeof(value) - sizeof(wchar_t), type = 0;
            LSTATUS status = RegEnumValueW(key, i, name, &nameLen, nullptr, &type, reinterpret_cast<BYTE*>(value), &size);
            if (status == ERROR_NO_MORE_ITEMS) break;
            if (status != ERROR_SUCCESS || type != REG_SZ) continue;
            value[size / sizeof(wchar_t)] = 0;
            ports.push_back({WideToUtf8(value), {}});
        }
        RegCloseKey(key);
    }

    // Device Manager knows what they are.
    const GUID portsClass = {0x4D36E978, 0xE325, 0x11CE, {0xBF, 0xC1, 0x08, 0x00, 0x2B, 0xE1, 0x03, 0x18}};
    HDEVINFO devices = SetupDiGetClassDevsW(&portsClass, nullptr, nullptr, DIGCF_PRESENT);
    if (devices != INVALID_HANDLE_VALUE) {
        SP_DEVINFO_DATA info{};
        info.cbSize = sizeof(info);
        for (DWORD i = 0; SetupDiEnumDeviceInfo(devices, i, &info); ++i) {
            wchar_t port[64] = L"", text[256] = L"";
            HKEY params = SetupDiOpenDevRegKey(devices, &info, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
            if (params == INVALID_HANDLE_VALUE) continue;
            DWORD size = sizeof(port);
            RegGetValueW(params, nullptr, L"PortName", RRF_RT_REG_SZ, nullptr, port, &size);
            RegCloseKey(params);
            SetupDiGetDeviceRegistryPropertyW(devices, &info, SPDRP_DEVICEDESC, nullptr, reinterpret_cast<BYTE*>(text),
                                              sizeof(text) - sizeof(wchar_t), nullptr);
            const std::string name = WideToUtf8(port);
            for (auto& p : ports)
                if (p.name == name) p.description = WideToUtf8(text);
        }
        SetupDiDestroyDeviceInfoList(devices);
    }
#endif
    // COM2 before COM10.
    std::sort(ports.begin(), ports.end(), [](const SerialPortInfo& a, const SerialPortInfo& b) {
        return a.name.size() != b.name.size() ? a.name.size() < b.name.size() : a.name < b.name;
    });
    ports.erase(std::unique(ports.begin(), ports.end(),
                            [](const SerialPortInfo& a, const SerialPortInfo& b) { return a.name == b.name; }),
                ports.end());
    return ports;
}

}  // namespace tn
