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

// True if `data` starts with a valid 32-bit or 64-bit Windows PE executable header (MZ + PE\0\0 + known machine),
// rejecting plain-text stub scripts, 16-bit/DOS binaries, ELF binaries, or empty files.
bool IsValidWindowsPe(const unsigned char* data, size_t size);

// Extracts a short single-line message if a non-PE stub contains readable text (e.g. an npm placeholder script).
std::string StubHint(const unsigned char* data, size_t size);

// Extracts target `.exe` paths referenced by a Windows `.cmd`/`.bat` wrapper script (e.g. npm shims using `%dp0%` or
// `%~dp0`), resolving relative directory macros against `cmdDir`.
std::vector<std::string> ExtractCmdTargetExes(const std::string& cmdContent, const std::string& cmdDir);

// (AgentFiles.cpp, reading the disk.) Whether the .exe at `exePath` is a real 32/64-bit Windows program (or an App
// Execution Alias); if not, `reasonOut` says why.
bool CheckPeExecutable(const std::wstring& exePath, std::string& reasonOut);
// Whether an agent found as `file` in `folder` can start: an .exe must be a real program, and a .cmd/.bat shim must
// not point at an .exe that isn't one. If it can't, `brokenPath` is the bad program and `reasonOut` why.
bool ValidateAgentCandidate(const std::wstring& file, const std::wstring& folder, std::string& brokenPath,
                            std::string& reasonOut);

// --- Local models: Ollama's and llama.cpp's

// A model Ollama has, as `ollama run` takes it, from its manifest's path below Ollama's manifests folder:
// "registry.ollama.ai/library/qwen2.5/0.5b" is "qwen2.5:0.5b", "registry.ollama.ai/someone/model/latest"
// "someone/model:latest", and "hf.co/org/repo/Q4_K_M" "hf.co/org/repo:Q4_K_M". Empty if it isn't one, or has
// characters a model's name can't (so it can go on a command line as it is).
std::string OllamaModelName(const std::string& manifestPath);

// Whether a .gguf file is a model to chat with: not a vision projector (mmproj), and of a model split in parts
// (name-00001-of-00003.gguf), only the first part, which llama.cpp loads the rest from.
bool IsChatGguf(const std::string& fileName);
// A .gguf model's name as shown: the file name without .gguf and a split's part number.
std::string GgufModelName(const std::string& fileName);

// --- Command lines, with flags of your own

// Flags as typed, made one line: tabs and line breaks become spaces, and spaces at either end go.
std::string CleanFlags(const std::string& flags);
// A command line with flags put where they go: after `head` (the program and what it is always given) and before
// `tail` (the end of a quoting around them, such as cmd's or bash's), with a space before them.
std::string ComposeCommandLine(const std::string& head, const std::string& flags, const std::string& tail);

// Shared with other plugins.
using folders::DistroOf;
using folders::Remember;
using folders::WindowsFolder;

}  // namespace tn::agents
