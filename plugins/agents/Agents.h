// The AI agents the plugin knows, and the parts of finding and starting them that don't need Windows.
#pragma once

#include <string>
#include <vector>

#include "../FolderKit.h"

namespace tn::agents {

struct Agent {
    const char* id;       // as in settings, such as "claude"
    const char* name;     // as shown, such as "Claude Code"
    const char* command;  // what it is run as
    unsigned color;       // 0xRRGGBB
};

// Claude Code, OpenAI Codex CLI, Gemini CLI, Google's Antigravity CLI, GitHub Copilot CLI, Aider, OpenCode, Hermes,
// OpenClaw and other terminal AI harnesses.
const std::vector<Agent>& KnownAgents();
const Agent* FindAgent(const std::string& id);

// The shell command that prints the names of the agents installed, one per line, as run in each WSL distribution.
std::string WslProbeCommand();
// The agents' ids in what that printed.
std::vector<std::string> ParseProbe(const std::string& output);

// Shared with other plugins.
using folders::DistroOf;
using folders::Remember;
using folders::WindowsFolder;

}  // namespace tn::agents
