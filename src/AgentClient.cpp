// termi-nous-agent.exe: the command AI agents run to control the Termi-nous that is running. It sends one request over
// the pipe (AgentPipe.h) and prints the answer, as JSON. It keeps nothing: the token is given to it each time, in the
// environment. Its instructions, "help", are SKILL.md next to it, made from docs/agent-guide.md.
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "AgentAccess.h"
#include "AgentPipe.h"
#include "Utf.h"

namespace {

using tn::Json;

int Print(const std::string& text, int code) {
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fputc('\n', stdout);
    return code;
}

int Problem(const std::string& error, const std::string& message) {
    Json j = Json::MakeObject();
    j.set("ok", false);
    j.set("error", error);
    j.set("message", message);
    return Print(j.Dump(-1), 2);
}

std::string FromStdin() {
    std::string text;
    char buffer[65536];
    for (size_t n = 0; text.size() <= tn::agent::kMaxRequest && (n = std::fread(buffer, 1, sizeof(buffer), stdin)) > 0;) text.append(buffer, n);
    return text;
}

}  // namespace

int main() {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);  // never from the current folder or the PATH
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);
    std::vector<std::string> words;
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) words.push_back(tn::WideToUtf8(argv[i]));
        LocalFree(argv);
    }
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    const std::filesystem::path folder = std::filesystem::path(self).parent_path();

    if (words.empty() || words[0] == "help" || words[0] == "--help" || words[0] == "-h" || words[0] == "/?") {
        std::ifstream in(folder / L"SKILL.md", std::ios::binary);
        const std::string guide((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (guide.empty()) return Problem("failed", "The guide, SKILL.md next to this program, is missing.");
        return Print(guide, 0);
    }

    Json request = Json::MakeObject();
    if (words[0] == "-") {  // {"ops": [...]}, or just the list, from standard input
        std::string error;
        if (words.size() > 1) return Problem("bad_request", "Nothing goes after -: the request comes from standard input.");
        if (!Json::Parse(FromStdin(), request, &error)) return Problem("bad_request", "Standard input isn't JSON: " + error);
        if (request.isArray()) {
            Json whole = Json::MakeObject();
            whole.set("ops", request);
            request = whole;
        }
        if (!request.isObject()) return Problem("bad_request", "Standard input must have a JSON object with \"ops\", or a list of operations.");
    } else {  // one operation: its name, and parameter=value
        Json op = Json::MakeObject();
        op.set("op", words[0]);
        for (size_t i = 1; i < words.size(); ++i) {
            const size_t equals = words[i].find('=');
            if (equals == std::string::npos || equals == 0) return Problem("bad_request", "Parameters are written name=value, not: " + words[i]);
            const std::string name = words[i].substr(0, equals), text = words[i].substr(equals + 1);
            // The two that aren't text or a number are JSON; a value that isn't valid JSON is meant as text.
            Json value;
            if (!((name == "value" || name == "set") && Json::Parse(text, value))) value = Json(text);
            op.set(name, value);
        }
        Json ops = Json::MakeArray();
        ops.push(op);
        request.set("ops", ops);
    }
    if (!request.has("token")) {
        std::wstring token(256, L'\0');
        token.resize(std::min<DWORD>(GetEnvironmentVariableW(L"TERMINOUS_AGENT_TOKEN", token.data(), 256), 255));
        if (!token.empty()) request.set("token", tn::WideToUtf8(token));
    }

    std::string answer, error;
    if (!tn::agent::PipeCall(tn::agent::PipeName(), (folder / L"Termi-nous.exe").wstring(), request.Dump(-1), answer, error)) {
        if (error == "off")
            return Problem("off", "Termi-nous isn't running, or agent access is off in it. Ask the user to start it, and to turn access on: "
                                  "AI Agent Access in the command palette (Ctrl+Shift+P).");
        if (error == "busy") return Problem("busy", "Termi-nous has as many requests as it takes at once. Try again in a moment.");
        return Problem("failed", error);
    }
    Json parsed;
    return Print(answer, Json::Parse(answer, parsed) && parsed["ok"].asBool() ? 0 : 1);
}
