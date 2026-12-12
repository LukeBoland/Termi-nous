// The Containers plugin's workings that don't need Windows: reading what `docker ps` and `podman ps` say, the command
// that opens a shell in a container, and the commands that start and stop containers and the engines themselves.
#pragma once

#include <string>
#include <vector>

namespace tn::containers {

struct Container {
    std::string id, name, image, status;
    std::string state;  // running, exited, created, paused, restarting...
    bool running() const { return state == "running" || state == "restarting"; }
    bool operator==(const Container&) const = default;
};

// The --format given to `ps -a`, so that each line is the ID, names, image, status and state, separated by tabs.
const char* PsFormat();

// The containers in `ps` output, in that format. Lines that don't fit, and names that couldn't safely go on a command
// line, are left out. Output in the older four-column form (no state) counts every container as running.
std::vector<Container> ParsePs(const std::string& output);

// A container name as Docker and Podman allow them: a letter or digit, then letters, digits, _, . and -.
bool IsContainerName(const std::string& name);

// What opens an interactive shell in the container: bash if it has it, sh if not.
std::string ShellCommandLine(const std::string& engineExe, const std::string& container);

// `docker start <name>` or `docker stop <name>` (the same for Podman). Empty if the name isn't one.
std::string ContainerCommandLine(const std::string& engineExe, bool start, const std::string& container);

// What starts or stops the engine itself: Docker Desktop through its CLI (`docker desktop start`, waiting until it has
// started, for up to three minutes), Podman's machine through `podman machine start`. Empty for an unknown engine.
std::string EngineCommandLine(const std::string& engineId, const std::string& engineExe, bool start);

// Why starting or stopping an engine failed, from what its command wrote and its exit code: the last line it wrote
// (without Go's "Error: " in front, ANSI colours and control characters taken out, at most 200 characters) and the
// code, as in "podman-machine-default: VM does not exist (code 125)"; "it ended with code 125" if it wrote nothing.
std::string EngineFailure(const std::string& output, unsigned long code);

}  // namespace tn::containers
