// The Containers plugin's workings that don't need Windows: reading what `docker ps` and `podman ps` say, and the
// command that opens a shell in a container.
#pragma once

#include <string>
#include <vector>

namespace tn::containers {

struct Container {
    std::string id, name, image, status;
    bool operator==(const Container&) const = default;
};

// The --format given to `ps`, so that each line is the ID, names, image and status, separated by tabs.
const char* PsFormat();

// The containers in `ps` output, in that format. Lines that don't fit, and names that couldn't safely go on a command
// line, are left out.
std::vector<Container> ParsePs(const std::string& output);

// A container name as Docker and Podman allow them: a letter or digit, then letters, digits, _, . and -.
bool IsContainerName(const std::string& name);

// What opens an interactive shell in the container: bash if it has it, sh if not.
std::string ShellCommandLine(const std::string& engineExe, const std::string& container);

}  // namespace tn::containers
