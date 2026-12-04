// The AI agents the plugin knows, and the parts of finding and starting them that don't need Windows.
#pragma once

#include <string>
#include <vector>

namespace tn::agents {

struct Agent {
    const char* id;       // as in settings, such as "claude"
    const char* name;     // as shown, such as "Claude Code"
    const char* command;  // what it is run as
    unsigned color;       // 0xRRGGBB
};

// Claude Code, OpenAI Codex CLI, Gemini CLI, GitHub Copilot CLI, Aider, OpenCode, Hermes and OpenClaw.
const std::vector<Agent>& KnownAgents();
const Agent* FindAgent(const std::string& id);

// The folder a terminal says it is in (OSC 7's path, or OSC 9;9's Windows path), as a Windows folder an agent can
// start in: "C:\work", "/C:/work" and "/mnt/c/work" become "C:\work"; other Linux paths are found through
// \\wsl.localhost when the session is in a WSL distribution (`distro`). Percent escapes are decoded. Empty if it
// can't be made one.
std::string WindowsFolder(const std::string& terminalPath, const std::string& distro);

// The WSL distribution in a command line such as "wsl.exe -d Ubuntu --cd ~", or "".
std::string DistroOf(const std::string& commandLine);

// The shell command that prints the names of the agents installed, one per line, as run in each WSL distribution.
std::string WslProbeCommand();
// The agents' ids in what that printed.
std::vector<std::string> ParseProbe(const std::string& output);

// `folder` first in a list of recent folders, without repeats, at most `max` long.
std::vector<std::string> Remember(std::vector<std::string> recent, const std::string& folder, size_t max = 8);

}  // namespace tn::agents
