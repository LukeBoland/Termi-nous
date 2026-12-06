#include "Containers.h"

#include <cctype>
#include <sstream>

namespace tn::containers {

const char* PsFormat() { return "{{.ID}}\t{{.Names}}\t{{.Image}}\t{{.Status}}\t{{.State}}"; }

bool IsContainerName(const std::string& name) {
    if (name.empty() || name.size() > 128 || !std::isalnum(static_cast<unsigned char>(name[0]))) return false;
    for (char c : name)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '.' && c != '-') return false;
    return true;
}

std::vector<Container> ParsePs(const std::string& output) {
    std::vector<Container> out;
    std::istringstream in(output);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> parts;
        size_t start = 0;
        for (size_t tab; (tab = line.find('\t', start)) != std::string::npos; start = tab + 1)
            parts.push_back(line.substr(start, tab - start));
        parts.push_back(line.substr(start));
        if (parts.size() != 4 && parts.size() != 5) continue;
        Container c{parts[0], parts[1], parts[2], parts[3], parts.size() == 5 ? parts[4] : "running"};
        for (char& ch : c.state) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        // A container can have several names, separated by commas: the first is the one to use.
        const size_t comma = c.name.find(',');
        if (comma != std::string::npos) c.name = c.name.substr(0, comma);
        if (!IsContainerName(c.name)) continue;
        out.push_back(c);
    }
    return out;
}

std::string ShellCommandLine(const std::string& engineExe, const std::string& container) {
    return "\"" + engineExe + "\" exec -it " + container +
           " sh -c \"if command -v bash >/dev/null 2>&1; then exec bash; else exec sh; fi\"";
}

std::string ContainerCommandLine(const std::string& engineExe, bool start, const std::string& container) {
    if (!IsContainerName(container)) return {};
    return "\"" + engineExe + "\" " + (start ? "start " : "stop ") + container;
}

std::string EngineCommandLine(const std::string& engineId, const std::string& engineExe, bool start) {
    const std::string exe = "\"" + engineExe + "\"";
    if (engineId == "docker") return exe + " desktop " + (start ? "start" : "stop") + " --timeout 180";
    if (engineId == "podman") return exe + " machine " + (start ? "start" : "stop");
    return {};
}

}  // namespace tn::containers
