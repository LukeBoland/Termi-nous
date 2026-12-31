#include "Agents.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <sstream>

namespace tn::agents {

const std::vector<Agent>& KnownAgents() {
    static const std::vector<Agent> agents = {
        {"claude", "Claude Code", "claude", 0xD97757},
        {"codex", "Codex CLI", "codex", 0x10A37F},
        {"gemini", "Gemini CLI", "gemini", 0x4285F4},
        {"antigravity", "Antigravity CLI", "agy", 0x34A853},
        {"copilot", "GitHub Copilot CLI", "copilot", 0x8957E5},
        {"aider", "Aider", "aider", 0x14B8A6},
        {"opencode", "OpenCode", "opencode", 0xF59E0B},
        {"hermes", "Hermes", "hermes", 0xEAB308},
        {"openclaw", "OpenClaw", "openclaw", 0xEF4444},
        {"goose", "Goose", "goose", 0x6B7280},
        {"openhands", "OpenHands", "openhands", 0x2563EB},
        {"crush", "Crush", "crush", 0xEC4899},
        {"amp", "Amp", "amp", 0x8B5CF6},
        {"kimi", "Kimi CLI", "kimi", 0x06B6D4},
        {"qwen", "Qwen Code", "qwen", 0xF97316},
        {"deepseek", "DeepSeek", "deepseek", 0x4F46E5},
        {"omniroute", "OmniRoute", "omniroute", 0x0EA5E9},  // an AI router: plain `omniroute` starts its server
    };
    return agents;
}

const Agent* FindAgent(const std::string& id) {
    for (const Agent& a : KnownAgents())
        if (id == a.id) return &a;
    return nullptr;
}

std::string WslProbeCommand() {
    std::string names;
    for (const Agent& a : KnownAgents()) names += std::string(names.empty() ? "" : " ") + a.command;
    // WSL puts Windows' PATH on its own, so a Windows install is found too, under /mnt: that one isn't counted.
    return "for c in " + names + "; do p=$(command -v \"$c\" 2>/dev/null) && case \"$p\" in /mnt/*) ;; *) echo \"tn-agent:$c\";; esac; done";
}

std::vector<std::string> ParseProbe(const std::string& output) {
    std::vector<std::string> found;
    std::istringstream in(output);
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        const size_t at = line.find("tn-agent:");
        if (at == std::string::npos) continue;  // what a login shell says on the way, such as a greeting
        const std::string command = line.substr(at + 9);
        for (const Agent& a : KnownAgents())
            if (command == a.command && std::find(found.begin(), found.end(), a.id) == found.end()) found.push_back(a.id);
    }
    return found;
}

bool IsValidWindowsPe(const unsigned char* data, size_t size) {
    if (!data || size < 64) return false;
    if (data[0] != 'M' || data[1] != 'Z') return false;
    const uint32_t peOff = static_cast<uint32_t>(data[0x3C]) | (static_cast<uint32_t>(data[0x3D]) << 8) |
                           (static_cast<uint32_t>(data[0x3E]) << 16) | (static_cast<uint32_t>(data[0x3F]) << 24);
    if (peOff < 64 || peOff > size - 24) return false;
    if (data[peOff] != 'P' || data[peOff + 1] != 'E' || data[peOff + 2] != 0 || data[peOff + 3] != 0) return false;
    const uint16_t machine =
        static_cast<uint16_t>(data[peOff + 4]) | static_cast<uint16_t>(static_cast<uint16_t>(data[peOff + 5]) << 8);
    // AMD64 (0x8664), I386 (0x014C), ARM64 (0xAA64), ARMNT (0x01C4)
    return machine == 0x8664 || machine == 0x014C || machine == 0xAA64 || machine == 0x01C4;
}

std::string StubHint(const unsigned char* data, size_t size) {
    if (!data || size == 0) return {};
    const size_t limit = std::min<size_t>(size, 256);
    std::string line;
    for (size_t i = 0; i < limit; ++i) {
        const unsigned char c = data[i];
        if (c == '\r' || c == '\n') {
            if (!line.empty()) break;
            continue;
        }
        if (c < 0x20 || c > 0x7E) return {};  // binary, not a readable text stub
        line += static_cast<char>(c);
    }
    auto trim = [](std::string s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
        return s;
    };
    line = trim(line);
    if (line.rfind("#!", 0) == 0) return {};  // shebang alone isn't the error message
    // Strip shell `echo "..." >&2` wrapper if present.
    if (line.size() > 5 && (line.rfind("echo ", 0) == 0 || line.rfind("ECHO ", 0) == 0)) {
        line = trim(line.substr(5));
        if (const size_t redir = line.find(">&2"); redir != std::string::npos) line = trim(line.substr(0, redir));
        if (line.size() >= 2 && ((line.front() == '"' && line.back() == '"') || (line.front() == '\'' && line.back() == '\''))) {
            line = line.substr(1, line.size() - 2);
        }
    }
    if (line.size() > 120) line.resize(120);
    return line;
}

std::vector<std::string> ExtractCmdTargetExes(const std::string& cmdContent, const std::string& cmdDir) {
    std::vector<std::string> out;
    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    std::string base = cmdDir;
    while (!base.empty() && (base.back() == '\\' || base.back() == '/')) base.pop_back();

    auto expandAndPush = [&](std::string token) {
        if (token.size() < 5) return;
        const std::string low = lower(token);
        if (low.compare(low.size() - 4, 4, ".exe") != 0) return;

        // Replace %dp0% or %~dp0 (case-insensitive) with `cmdDir\`.
        auto replaceMacro = [&](const std::string& macro) {
            std::string curLow = lower(token);
            size_t pos = 0;
            while ((pos = curLow.find(macro, pos)) != std::string::npos) {
                const std::string rep = base.empty() ? std::string() : (base + "\\");
                token.replace(pos, macro.size(), rep);
                curLow = lower(token);
                pos += rep.size();
            }
        };
        replaceMacro("%dp0%");
        replaceMacro("%~dp0");
        for (char& c : token)
            if (c == '/') c = '\\';
        // Collapse duplicate backslashes (except leading UNC \\).
        std::string clean;
        for (size_t i = 0; i < token.size(); ++i) {
            if (token[i] == '\\' && i > 1 && !clean.empty() && clean.back() == '\\') continue;
            clean += token[i];
        }
        // Only keep concrete absolute paths (drive-rooted or UNC) and ignore generic runtime hosts.
        const bool isAbs = (clean.size() >= 3 && std::isalpha(static_cast<unsigned char>(clean[0])) && clean[1] == ':' &&
                            clean[2] == '\\') ||
                           (clean.size() >= 4 && clean[0] == '\\' && clean[1] == '\\');
        if (!isAbs) return;
        const std::string lowClean = lower(clean);
        const size_t slash = lowClean.find_last_of('\\');
        const std::string file = slash == std::string::npos ? lowClean : lowClean.substr(slash + 1);
        if (file == "cmd.exe" || file == "node.exe" || file == "powershell.exe" || file == "pwsh.exe") return;
        if (std::find(out.begin(), out.end(), clean) == out.end()) out.push_back(std::move(clean));
    };

    size_t i = 0;
    const size_t n = cmdContent.size();
    while (i < n) {
        if (cmdContent[i] == '"') {
            const size_t end = cmdContent.find('"', i + 1);
            if (end == std::string::npos) break;
            expandAndPush(cmdContent.substr(i + 1, end - i - 1));
            i = end + 1;
        } else if (cmdContent[i] == ' ' || cmdContent[i] == '\t' || cmdContent[i] == '\r' || cmdContent[i] == '\n') {
            ++i;
        } else {
            size_t end = i;
            while (end < n && cmdContent[end] != ' ' && cmdContent[end] != '\t' && cmdContent[end] != '\r' &&
                   cmdContent[end] != '\n' && cmdContent[end] != '"')
                ++end;
            expandAndPush(cmdContent.substr(i, end - i));
            i = end;
        }
    }
    return out;
}

namespace {

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A part of a model's name or tag: letters, digits, '.', '_' and '-', not starting with '.' or '-'.
bool IsNamePart(const std::string& s) {
    if (s.empty() || s.size() > 128 || s.front() == '.' || s.front() == '-') return false;
    return std::all_of(s.begin(), s.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-';
    });
}

// The file name without a split's "-00001-of-00003" and the .gguf; split true if it had one, part its number.
std::string GgufStem(const std::string& fileName, bool& split, int& part) {
    split = false;
    part = 0;
    std::string stem = fileName;
    if (stem.size() > 5 && LowerAscii(stem.substr(stem.size() - 5)) == ".gguf") stem.resize(stem.size() - 5);
    // "-00001-of-00003": 15 characters.
    if (stem.size() > 15) {
        const std::string tail = stem.substr(stem.size() - 15);
        auto digit = [](char c) { return c >= '0' && c <= '9'; };
        const bool digits = std::all_of(tail.begin() + 1, tail.begin() + 6, digit) &&
                            std::all_of(tail.begin() + 10, tail.end(), digit);
        if (tail[0] == '-' && tail.compare(6, 4, "-of-") == 0 && digits) {
            split = true;
            part = std::atoi(tail.substr(1, 5).c_str());
            stem.resize(stem.size() - 15);
        }
    }
    return stem;
}

}  // namespace

std::string OllamaModelName(const std::string& manifestPath) {
    std::vector<std::string> parts;
    std::string part;
    for (const char c : manifestPath) {
        if (c == '/' || c == '\\') {
            if (!part.empty()) parts.push_back(part);
            part.clear();
        } else {
            part += c;
        }
    }
    if (!part.empty()) parts.push_back(part);
    // registry host / namespace / model / tag
    if (parts.size() != 4) return {};
    for (const std::string& p : parts)
        if (!IsNamePart(p)) return {};
    if (LowerAscii(parts[0]) == "registry.ollama.ai")
        return (parts[1] == "library" ? std::string() : parts[1] + "/") + parts[2] + ":" + parts[3];
    return parts[0] + "/" + parts[1] + "/" + parts[2] + ":" + parts[3];
}

bool IsChatGguf(const std::string& fileName) {
    const std::string low = LowerAscii(fileName);
    if (low.size() <= 5 || low.substr(low.size() - 5) != ".gguf") return false;
    if (low.find("mmproj") != std::string::npos) return false;
    bool split = false;
    int part = 0;
    GgufStem(fileName, split, part);
    return !split || part == 1;
}

std::string GgufModelName(const std::string& fileName) {
    bool split = false;
    int part = 0;
    return GgufStem(fileName, split, part);
}

std::string CleanFlags(const std::string& flags) {
    std::string out = flags;
    for (char& c : out)
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
    const size_t first = out.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    return out.substr(first, out.find_last_not_of(' ') - first + 1);
}

bool FlagsAfterModel(const std::string& line, const std::string& model, std::string& flags) {
    size_t at = line.find(model);
    if (model.empty() || at == std::string::npos) return false;
    const size_t option = line.find(" -");
    if (option < at) {
        const std::string before = line.substr(option, at - option);
        if (before != " -m " && before != " -m \"") return false;
    }
    at += model.size();
    if (at < line.size() && line[at] == '"') ++at;
    if (at < line.size() && line[at] != ' ') return false;  // a longer name
    flags = CleanFlags(line.substr(at));
    return true;
}

std::string ComposeCommandLine(const std::string& head, const std::string& flags, const std::string& tail) {
    std::string clean = CleanFlags(flags);
    // Inside the quotation marks of WSL's bash -lic "...", those in the flags must not end them.
    if (head.find(" -- bash -lic \"") != std::string::npos)
        for (size_t at = 0; (at = clean.find('"', at)) != std::string::npos; at += 2) clean.insert(at, 1, '\\');
    return head + (clean.empty() ? std::string() : " " + clean) + tail;
}

namespace {

std::string Trim(const std::string& s) {
    const size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

bool HasControl(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

bool IsRunnableFile(const std::string& path, bool* hasExtension) {
    const size_t slash = path.find_last_of("\\/:");
    const size_t dot = path.find_last_of('.');
    const bool has = dot != std::string::npos && (slash == std::string::npos || dot > slash) && dot + 1 < path.size();
    if (hasExtension) *hasExtension = has;
    if (!has) return false;
    const std::string ext = Lower(path.substr(dot));
    return ext == ".exe" || ext == ".com" || ext == ".cmd" || ext == ".bat";
}

std::string CheckCustomAgent(CustomAgent& a, const std::vector<CustomAgent>& others, CustomAgentField* field) {
    a.name = Trim(a.name);
    a.path = Trim(a.path);
    if (a.path.size() >= 2 && a.path.front() == '"' && a.path.back() == '"') a.path = Trim(a.path.substr(1, a.path.size() - 2));
    // Line breaks in options (pasted) become spaces; other control characters are refused below.
    a.options = CleanFlags(a.options);
    CustomAgentField unused;
    CustomAgentField& in = field ? *field : unused;
    in = CustomAgentField::Name;
    if (a.name.empty()) return "Give the agent a name.";
    if (a.name.size() > 64) return "The name is too long (64 characters at most).";
    if (HasControl(a.name)) return "The name can't have control characters.";
    for (const CustomAgent& o : others)
        if (o.id != a.id && Lower(Trim(o.name)) == Lower(a.name)) return "There is already an agent named " + o.name + ".";
    for (const Agent& k : KnownAgents())
        if (Lower(k.name) == Lower(a.name)) return a.name + " is the name of an agent Termi-nous finds itself.";
    in = CustomAgentField::Path;
    if (a.path.empty()) return "Give the program's path, or its name if it is on the PATH.";
    if (a.path.size() > 1024) return "The path is too long.";
    if (HasControl(a.path) || a.path.find('"') != std::string::npos)
        return "The path can't have quotes or control characters in it.";
    bool hasExtension = false;
    if (!IsRunnableFile(a.path, &hasExtension) && hasExtension)
        return "It has to be a program (.exe or .com) or a script (.cmd or .bat).";
    in = CustomAgentField::Options;
    if (a.options.size() > 4096) return "The options are too long.";
    if (HasControl(a.options)) return "The options can't have control characters.";
    return {};
}

bool IsDistroName(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    });
}

bool IsCustomAgentId(const std::string& id) {
    if (id.empty() || id.size() > 40) return false;
    return std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
}

std::string NewCustomAgentId(const std::string& name, const std::vector<std::string>& taken) {
    std::string base;
    for (const char c : Lower(name)) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) base += c;
        else if (!base.empty() && base.back() != '-') base += '-';
    }
    while (!base.empty() && base.back() == '-') base.pop_back();
    if (base.size() > 32) base.resize(32);
    while (!base.empty() && base.back() == '-') base.pop_back();
    if (base.empty()) base = "agent";
    std::string id = base;
    for (int n = 2; std::find(taken.begin(), taken.end(), id) != taken.end(); ++n) id = base + "-" + std::to_string(n);
    return id;
}

}  // namespace tn::agents
