// The parts of finding an agent that look at files on disk: whether an .exe is a real Windows program, and whether
// an npm-style .cmd shim points at one. Kept out of the plugin so that tests can give them real files.
#include <windows.h>

#include <cstdint>

#include "Agents.h"
#include "Utf.h"

namespace tn::agents {

namespace {

bool EndsWithI(const std::wstring& s, const wchar_t* ext) {
    const size_t n = wcslen(ext);
    return s.size() > n && _wcsicmp(s.c_str() + s.size() - n, ext) == 0;
}

bool KnownMachine(const unsigned char* pe) {
    const uint16_t machine = static_cast<uint16_t>(pe[4] | (pe[5] << 8));
    return machine == 0x8664 || machine == 0x014C || machine == 0xAA64 || machine == 0x01C4;
}

struct File {
    HANDLE h;
    explicit File(const std::wstring& path)
        : h(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)) {}
    ~File() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    bool ok() const { return h != INVALID_HANDLE_VALUE; }
};

}  // namespace

bool CheckPeExecutable(const std::wstring& exePath, std::string& reasonOut) {
    reasonOut.clear();
    const DWORD attrs = GetFileAttributesW(exePath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        reasonOut = "Not found";
        return false;
    }
    const bool isReparse = (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    File f(exePath);
    if (!f.ok()) return isReparse;  // App Execution Aliases (WindowsApps, WinGet Links) can't be opened directly
    LARGE_INTEGER fileSize{};
    const bool gotSize = GetFileSizeEx(f.h, &fileSize) != 0;
    if (isReparse && gotSize && fileSize.QuadPart == 0) return true;  // an app execution alias

    unsigned char buf[4096] = {};
    DWORD read = 0;
    const bool okRead = ReadFile(f.h, buf, sizeof(buf), &read, nullptr) != 0;
    if (okRead && read >= 64 && buf[0] == 'M' && buf[1] == 'Z') {
        const uint64_t peOff = static_cast<uint64_t>(buf[0x3C]) | (static_cast<uint64_t>(buf[0x3D]) << 8) |
                               (static_cast<uint64_t>(buf[0x3E]) << 16) | (static_cast<uint64_t>(buf[0x3F]) << 24);
        if (peOff + 24 <= read) {
            if (IsValidWindowsPe(buf, read)) return true;
        } else if (peOff >= 64 && peOff < 65536 && gotSize && static_cast<int64_t>(peOff + 24) <= fileSize.QuadPart) {
            // A PE header past what was read (a large DOS stub): read just its first 24 bytes.
            LARGE_INTEGER seek{};
            seek.QuadPart = static_cast<LONGLONG>(peOff);
            unsigned char hdr[24] = {};
            DWORD hdrRead = 0;
            if (SetFilePointerEx(f.h, seek, nullptr, FILE_BEGIN) && ReadFile(f.h, hdr, sizeof(hdr), &hdrRead, nullptr) &&
                hdrRead == sizeof(hdr) && hdr[0] == 'P' && hdr[1] == 'E' && hdr[2] == 0 && hdr[3] == 0 && KnownMachine(hdr))
                return true;
        }
    }
    const std::string hint = okRead ? StubHint(buf, read) : std::string();
    reasonOut = hint.empty() ? "Not a valid 32/64-bit Windows executable" : ("Invalid executable stub (" + hint + ")");
    return false;
}

bool ValidateAgentCandidate(const std::wstring& file, const std::wstring& folder, std::string& brokenPath,
                            std::string& reasonOut) {
    brokenPath.clear();
    reasonOut.clear();
    if (EndsWithI(file, L".exe")) {
        if (CheckPeExecutable(file, reasonOut)) return true;
        brokenPath = WideToUtf8(file);
        return false;
    }
    if (!EndsWithI(file, L".cmd") && !EndsWithI(file, L".bat")) return true;
    File f(file);
    if (!f.ok()) return true;  // can't tell; let starting it say
    std::string content(8192, '\0');
    DWORD read = 0;
    if (!ReadFile(f.h, content.data(), static_cast<DWORD>(content.size()), &read, nullptr) || read == 0) return true;
    content.resize(read);
    for (const std::string& targetExe : ExtractCmdTargetExes(content, WideToUtf8(folder))) {
        const std::wstring wtarget = Utf8ToWide(targetExe);
        const DWORD a = GetFileAttributesW(wtarget.c_str());
        if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY)) continue;  // a shim's other branch
        if (!CheckPeExecutable(wtarget, reasonOut)) {
            brokenPath = targetExe;
            return false;
        }
    }
    reasonOut.clear();
    return true;
}

}  // namespace tn::agents
