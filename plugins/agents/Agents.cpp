#include "Agents.h"

#include <algorithm>
#include <cctype>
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

}  // namespace tn::agents
