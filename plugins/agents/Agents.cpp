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

std::string ComposeCommandLine(const std::string& head, const std::string& flags, const std::string& tail) {
    const std::string clean = CleanFlags(flags);
    return head + (clean.empty() ? std::string() : " " + clean) + tail;
}

}  // namespace tn::agents
