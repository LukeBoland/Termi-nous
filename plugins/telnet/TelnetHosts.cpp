#include "TelnetHosts.h"

#include "Timezone.h"

#include <algorithm>
#include <cctype>

namespace tn {

namespace {

bool IsTelnet(const Json& j) { return j["protocol"].asString("ssh") == "telnet"; }

TelnetHost FromJson(const Json& j) {
    TelnetHost h;
    h.host = j["host"].asString();
    h.name = j["name"].asString(h.host);
    h.port = j["port"].asInt(23);
    h.production = j["production"].asBool(false);
    h.timezone = j["timezone"].asString();
    return h;
}

}  // namespace

std::string ValidateTelnetHost(const TelnetHost& h) {
    auto has = [](const std::string& s, auto bad) { return std::any_of(s.begin(), s.end(), bad); };
    auto control = [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; };
    auto notHost = [](char c) {
        return !std::isalnum(static_cast<unsigned char>(c)) && std::string(".-_:%").find(c) == std::string::npos;
    };
    if (h.name.empty()) return "Enter a name.";
    if (h.name.size() > 100 || has(h.name, control)) return "The name is too long or has characters that can't be used.";
    if (h.host.empty()) return "Enter the host's name or IP address.";
    if (h.host.size() > 255 || h.host[0] == '-' || has(h.host, notHost))
        return "The host must be a host name or IP address, without spaces or other punctuation.";
    if (h.port < 1 || h.port > 65535) return "The port must be between 1 and 65535.";
    if (!ValidateTimezone(h.timezone)) return "The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.";
    return {};
}

Json TelnetHostToJson(const TelnetHost& h) {
    Json j = Json::MakeObject();
    j.set("name", h.name);
    j.set("host", h.host);
    j.set("port", h.port);
    if (h.production) j.set("production", true);
    if (!h.timezone.empty()) j.set("timezone", h.timezone);
    return j;
}

std::vector<TelnetHost> LoadTelnetHosts(const Json& telnetHosts, const Json& hosts, std::vector<std::string>* warnings,
                                        bool* legacy) {
    std::vector<TelnetHost> out;
    if (legacy) *legacy = false;
    auto add = [&](const Json& j) {
        const TelnetHost h = FromJson(j);
        std::string error = ValidateTelnetHost(h);
        if (error.empty() && std::any_of(out.begin(), out.end(), [&](const TelnetHost& o) { return o.name == h.name; }))
            error = "The name is used more than once.";
        if (!error.empty()) {
            if (warnings) warnings->push_back("Telnet host " + h.name + " was skipped: " + error);
            return;
        }
        out.push_back(h);
    };
    for (size_t i = 0; telnetHosts.isArray() && i < telnetHosts.size(); ++i) add(telnetHosts.at(i));
    for (size_t i = 0; hosts.isArray() && i < hosts.size(); ++i) {
        const Json& j = hosts.at(i);
        if (!IsTelnet(j)) continue;
        if (legacy) *legacy = true;
        const std::string name = FromJson(j).name;
        // Saved in both places: the plugin's own list wins.
        if (std::any_of(out.begin(), out.end(), [&](const TelnetHost& o) { return o.name == name; })) continue;
        add(j);
    }
    return out;
}

Json WithoutTelnetHosts(const Json& hosts) {
    Json kept = Json::MakeArray();
    for (size_t i = 0; hosts.isArray() && i < hosts.size(); ++i)
        if (!IsTelnet(hosts.at(i))) kept.push(hosts.at(i));
    return kept;
}

}  // namespace tn
