// The AI servers running in sessions (llama.cpp's, Ollama's, OmniRoute, Foundry Local's), so that Termi-nous can stop
// them cleanly before it closes their session or exits: taking their console away ends them without a chance to clean up.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace tn {

// Whether a process with this command line is an AI server: llama-server, "ollama serve", OmniRoute or
// tools/foundry_local_server.py, run directly, by Node.js or Python, or in WSL. Not the shell or script it is run from.
bool IsAiServer(const std::string& commandLine);

#ifdef _WIN32
struct AiServer {
    void* process = nullptr;  // a HANDLE to wait on, and to end it with; closed by whoever has this
    uint32_t id = 0;
    std::string commandLine;
};
// The AI servers in the console of process `inConsole`: those that Ctrl+C typed there reaches.
std::vector<AiServer> AiServersIn(uint32_t inConsole);
#endif

}  // namespace tn
