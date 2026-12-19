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

std::string EngineFailure(const std::string& output, unsigned long code) {
    const std::string codeText = std::to_string(code);
    // The last line with something on it, its ANSI escape sequences (colours) and other control characters taken out;
    // but the daemon's own error where there is one, as docker's last line can be a summary ("failed to start
    // containers: web") after it.
    std::string last, daemon;
    size_t start = 0;
    while (start < output.size()) {
        size_t end = output.find('\n', start);
        if (end == std::string::npos) end = output.size();
        std::string line;
        for (size_t i = start; i < end; ++i) {
            const unsigned char c = static_cast<unsigned char>(output[i]);
            if (c == 0x1B) {  // ESC [ ... final byte (0x40-0x7E), or ESC and one more character
                if (i + 1 < end && output[i + 1] == '[') {
                    i += 2;
                    while (i < end && !(output[i] >= 0x40 && output[i] <= 0x7E)) ++i;
                } else {
                    ++i;
                }
                continue;
            }
            if (c < 0x20 || c == 0x7F) {
                if (c == '\t') line += ' ';
                continue;
            }
            line += static_cast<char>(c);
        }
        const size_t first = line.find_first_not_of(' ');
        const size_t lastChar = line.find_last_not_of(' ');
        if (first != std::string::npos) {
            last = line.substr(first, lastChar - first + 1);
            constexpr const char* kDaemon = "Error response from daemon:";
            if (last.rfind(kDaemon, 0) == 0) {
                const size_t text = last.find_first_not_of(' ', std::char_traits<char>::length(kDaemon));
                if (text != std::string::npos) daemon = last.substr(text);
            }
        }
        start = end + 1;
    }
    if (!daemon.empty()) last = daemon;
    // Container and image ids (64 hex digits) say little and push the reason past the cut: " (<id>)" goes, a bare id
    // is shortened to the 12 digits docker shows.
    for (size_t at = 0; at + 64 <= last.size();) {
        size_t n = 0;
        while (at + n < last.size() && std::isxdigit(static_cast<unsigned char>(last[at + n]))) ++n;
        if (n != 64) {
            at += n ? n : 1;
            continue;
        }
        if (at >= 2 && last.compare(at - 2, 2, " (") == 0 && at + 64 < last.size() && last[at + 64] == ')') {
            last.erase(at - 2, 64 + 3);
            at -= 2;
        } else {
            last.erase(at + 12, 52);
            at += 12;
        }
    }
    for (const char* prefix : {"Error:", "error:", "ERROR:"})
        if (last.rfind(prefix, 0) == 0) {
            const size_t text = last.find_first_not_of(' ', std::char_traits<char>::length(prefix));
            last = text == std::string::npos ? std::string() : last.substr(text);
            break;
        }
    if (last.empty()) return "it ended with code " + codeText;
    if (last.size() > 200) {
        size_t cut = 197;
        while (cut > 0 && (static_cast<unsigned char>(last[cut]) & 0xC0) == 0x80) --cut;  // not inside a UTF-8 character
        last = last.substr(0, cut) + "...";
    }
    return last + " (code " + codeText + ")";
}

}  // namespace tn::containers
