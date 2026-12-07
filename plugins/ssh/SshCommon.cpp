#include "SshCommon.h"

#include <cctype>
#include <cstdlib>

#ifdef _WIN32
#include "Utf.h"
#include "Win32Common.h"
#endif

namespace tn {

namespace {

bool StartsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

// The number after `marker` in `line`, or an empty string.
std::string NumberAfter(const std::string& line, const char* marker) {
    size_t at = line.find(marker);
    if (at == std::string::npos) return {};
    at += std::char_traits<char>::length(marker);
    size_t end = at;
    while (end < line.size() && std::isdigit(static_cast<unsigned char>(line[end]))) ++end;
    return line.substr(at, end - at);
}

}  // namespace

SshLogLine ClassifySshLine(const std::string& raw) {
    std::string line = raw;
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
    SshLogLine r;
    if (line.empty()) return r;
    if (StartsWith(line, "debug")) {
        // A listener for -L or -D, or the server's agreement to -R.
        if (line.find("new port-listener") != std::string::npos ||
            line.find("remote forward success for") != std::string::npos)
            r.kind = SshLogLine::Forwarding;
        return r;
    }
    if (StartsWith(line, "Authenticated to ")) {
        r.kind = SshLogLine::Authenticated;
        return r;
    }
    if (StartsWith(line, "OpenSSH") || StartsWith(line, "Warning: Permanently added") || StartsWith(line, "bind ") ||
        line == "Could not request local forwarding." || StartsWith(line, "Transferred: ") ||
        StartsWith(line, "Bytes per second"))
        return r;  // the version, or details of a message that comes before or after
    r.kind = SshLogLine::Error;
    if (line.find("Host key verification failed") != std::string::npos) {
        r.kind = SshLogLine::Fatal;
        r.message = "The host's key wasn't accepted, or has changed since it was.";
    } else if (line.find("Permission denied (") != std::string::npos) {
        r.kind = SshLogLine::Fatal;
        r.message = "The server refused the login: the password or key wasn't accepted, or the login was cancelled.";
    } else if (const std::string port = NumberAfter(line, "cannot listen to port: "); !port.empty()) {
        r.message = "Port " + port + " can't be used on this computer: another program has it, or it is reserved.";
    } else if (const std::string rport = NumberAfter(line, "remote port forwarding failed for listen port ");
               !rport.empty()) {
        r.message = "The server couldn't listen on port " + rport + ": it may be in use, or not allowed.";
    } else {
        r.message = StartsWith(line, "ssh: ") ? line.substr(5) : line;
        if (!r.message.empty()) r.message[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(r.message[0])));
    }
    return r;
}

#ifdef _WIN32

namespace {

std::wstring& AskPassProgram() {
    static std::wstring path;
    return path;
}

}  // namespace

void SetAskPassProgram(const std::wstring& path) { AskPassProgram() = path; }

namespace {
std::wstring (*g_grant)(const std::string&) = nullptr;
}  // namespace

void SetAskPassBroker(std::wstring (*grant)(const std::string& ref)) { g_grant = grant; }

std::wstring AskPassEnvironment(const std::string& purpose, const std::string& savedPassword) {
    if (AskPassProgram().empty()) return {};
    const std::wstring ours[] = {
        L"SSH_ASKPASS=" + AskPassProgram(),
        L"SSH_ASKPASS_REQUIRE=force",  // even without a display, as on Windows
        L"TERMINOUS_ASKPASS=1",
        L"TERMINOUS_ASKPASS_TITLE=" + Utf8ToWide(purpose),
        L"TERMINOUS_ASKPASS_CREDENTIAL=" + Utf8ToWide(savedPassword),
        L"TERMINOUS_ASKPASS_BROKER=" + (g_grant && !savedPassword.empty() ? g_grant(savedPassword) : std::wstring()),
    };
    auto replaced = [](const wchar_t* entry) {
        for (const wchar_t* name : {L"SSH_ASKPASS=", L"SSH_ASKPASS_REQUIRE=", L"TERMINOUS_ASKPASS=", L"TERMINOUS_ASKPASS_TITLE=",
                                 L"TERMINOUS_ASKPASS_CREDENTIAL=", L"TERMINOUS_ASKPASS_BROKER="})
            if (_wcsnicmp(entry, name, wcslen(name)) == 0) return true;
        return false;
    };
    std::wstring block;
    if (wchar_t* env = GetEnvironmentStringsW()) {
        for (const wchar_t* p = env; *p; p += wcslen(p) + 1)
            if (!replaced(p)) block.append(p).push_back(L'\0');
        FreeEnvironmentStringsW(env);
    }
    for (const auto& entry : ours) block.append(entry).push_back(L'\0');
    block.push_back(L'\0');
    return block;
}

#endif  // _WIN32

}  // namespace tn
