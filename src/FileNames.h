// Names for local files, shared by the plugins that make them from names on other machines.
#pragma once

#include <algorithm>
#include <cctype>
#include <string>

namespace tn {

// A remote name as a Windows file name: characters Windows doesn't allow become "_", and so do trailing dots and
// spaces, which it drops. Reserved names such as "con" get a "_" in front.
inline std::string WindowsFileName(const std::string& name) {
    std::string out;
    for (char c : name)
        out += (static_cast<unsigned char>(c) < 0x20 || std::string("<>:\"/\\|?*").find(c) != std::string::npos) ? '_' : c;
    for (size_t i = out.size(); i > 0 && (out[i - 1] == '.' || out[i - 1] == ' '); --i) out[i - 1] = '_';
    if (out.empty()) return "_";
    // con, prn, aux, nul, com1 to com9 and lpt1 to lpt9, with or without an extension, name devices.
    std::string stem = out.substr(0, out.find('.'));
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    const bool device = stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
                        (stem.size() == 4 && (stem.rfind("com", 0) == 0 || stem.rfind("lpt", 0) == 0) &&
                         stem[3] >= '1' && stem[3] <= '9');
    return device ? "_" + out : out;
}

}  // namespace tn
