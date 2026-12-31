#include "AiServers.h"

#include <algorithm>
#include <cctype>

#ifdef _WIN32
#include "Utf.h"
#include "Win32Common.h"

#include <winternl.h>
#endif

namespace tn {

namespace {

// The parts of a path, lower case and without the extension a program or script has.
std::vector<std::string> PathParts(const std::string& path) {
    std::vector<std::string> parts(1);
    for (const char c : path) {
        if (c == '\\' || c == '/') parts.emplace_back();
        else parts.back() += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    std::string& last = parts.back();
    for (const char* ext : {".exe", ".cmd", ".mjs", ".js", ".py"}) {
        const std::string e = ext;
        if (last.size() > e.size() && last.compare(last.size() - e.size(), e.size(), e) == 0) {
            last.resize(last.size() - e.size());
            break;
        }
    }
    return parts;
}

}  // namespace

bool IsAiServer(const std::string& commandLine) {
    // The program, which may be quoted, then the rest cut at every space and quote: bash's "exec omniroute" too.
    const size_t start = commandLine.find_first_not_of(' ');
    if (start == std::string::npos) return false;
    const bool quoted = commandLine[start] == '"';
    const size_t from = start + (quoted ? 1 : 0);
    const size_t end = std::min(commandLine.find(quoted ? '"' : ' ', from), commandLine.size());
    const std::string program = PathParts(commandLine.substr(from, end - from)).back();
    std::vector<std::string> args(1);
    for (size_t i = end; i < commandLine.size(); ++i) {
        const char c = commandLine[i];
        if (c != ' ' && c != '"' && c != '\'') args.back() += c;
        else if (!args.back().empty()) args.emplace_back();
    }

    if (program == "llama-server") return true;
    if (program == "ollama") return args.front() == "serve";
    if (program != "node" && program != "python" && program != "pythonw" && program != "python3" && program != "py" && program != "wsl")
        return false;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::vector<std::string> parts = PathParts(args[i]);
        if (parts.back() == "llama-server" || parts.back() == "foundry_local_server") return true;
        if (parts.back() == "ollama" && i + 1 < args.size() && args[i + 1] == "serve") return true;
        // Its server's own file is somewhere in its folder.
        if (std::find(parts.begin(), parts.end(), "omniroute") != parts.end()) return true;
    }
    return false;
}

#ifdef _WIN32

namespace {

std::string CommandLineOf(HANDLE process) {
    using QueryFn = NTSTATUS(NTAPI*)(HANDLE, int, void*, ULONG, ULONG*);
    static const auto query = reinterpret_cast<QueryFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess")));
    constexpr int kProcessCommandLineInformation = 60;
    ULONG size = 0;
    if (!query) return {};
    query(process, kProcessCommandLineInformation, nullptr, 0, &size);
    if (size < sizeof(UNICODE_STRING)) return {};
    std::vector<ULONGLONG> buf(size / sizeof(ULONGLONG) + 1);
    if (query(process, kProcessCommandLineInformation, buf.data(), size, &size) < 0) return {};
    const auto* text = reinterpret_cast<const UNICODE_STRING*>(buf.data());
    return text->Buffer ? WideToUtf8(std::wstring(text->Buffer, text->Length / sizeof(wchar_t))) : std::string();
}

}  // namespace

std::vector<AiServer> AiServersIn(uint32_t inConsole) {
    std::vector<AiServer> found;
    // Termi-nous has no console of its own, so it can join this one for as long as it takes to ask who is in it.
    if (!inConsole || !AttachConsole(inConsole)) return found;
    std::vector<DWORD> ids(64);
    DWORD n = GetConsoleProcessList(ids.data(), static_cast<DWORD>(ids.size()));
    if (n > ids.size()) {
        ids.resize(n + 16);
        n = GetConsoleProcessList(ids.data(), static_cast<DWORD>(ids.size()));
    }
    FreeConsole();
    ids.resize(n <= ids.size() ? n : 0);
    for (const DWORD id : ids) {
        if (id == GetCurrentProcessId()) continue;
        const HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE, FALSE, id);
        if (!process) continue;
        std::string line = CommandLineOf(process);
        if (IsAiServer(line)) found.push_back({process, id, std::move(line)});
        else CloseHandle(process);
    }
    return found;
}

#endif

}  // namespace tn
