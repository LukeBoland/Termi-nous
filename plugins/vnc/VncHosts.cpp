#include "VncHosts.h"

#include "SecretVault.h"
#include "Timezone.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace tn {

namespace {

bool ValidHostName(const std::string& h) {
    if (h.empty() || h.size() > 255 || h[0] == '-') return false;
    if (h.front() == '[') {  // IPv6
        if (h.back() != ']' || h.size() < 4) return false;
        return std::all_of(h.begin() + 1, h.end() - 1, [](char c) {
            return std::isxdigit(static_cast<unsigned char>(c)) || c == ':' || c == '.' || c == '%';
        });
    }
    return std::all_of(h.begin(), h.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_';
    });
}

bool Digits(const std::string& s, size_t most) {
    return !s.empty() && s.size() <= most &&
           std::all_of(s.begin(), s.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
}

}  // namespace

std::string ValidateVncHost(const VncHost& h) {
    if (h.name.empty()) return "Enter a name.";
    if (h.name.size() > 100 || std::any_of(h.name.begin(), h.name.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; }))
        return "The name is too long or has characters that can't be used.";
    if (h.host.empty()) return "Enter the computer's name or IP address.";
    if (!ValidHostName(h.host)) return "The computer must be a host name or IP address (IPv6 in brackets), without spaces.";
    if (h.port < 1 || h.port > 65535) return "The port must be between 1 and 65535.";
    if (std::string bad = ValidateCredentialRef(h.passwordFrom); !bad.empty()) return bad;
    if (!ValidateTimezone(h.timezone)) return "The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.";
    return {};
}

Json VncHostToJson(const VncHost& h) {
    Json j = Json::MakeObject();
    j.set("name", h.name);
    j.set("host", h.host);
    if (h.port != 5900) j.set("port", h.port);
    if (h.viewOnly) j.set("viewOnly", true);
    if (!h.passwordFrom.empty()) j.set("passwordFrom", h.passwordFrom);
    if (h.production) j.set("production", true);
    if (!h.timezone.empty()) j.set("timezone", h.timezone);
    return j;
}

std::vector<VncHost> LoadVncHosts(const Json& list, std::vector<std::string>* warnings) {
    std::vector<VncHost> out;
    for (size_t i = 0; list.isArray() && i < list.size(); ++i) {
        const Json& j = list.at(i);
        VncHost h;
        h.host = j["host"].asString();
        h.name = j["name"].asString(h.host);
        h.port = j["port"].asInt(5900);
        h.viewOnly = j["viewOnly"].asBool(false);
        h.passwordFrom = j["passwordFrom"].asString();
        h.production = j["production"].asBool(false);
        h.timezone = j["timezone"].asString();
        std::string error = ValidateVncHost(h);
        if (error.empty() && std::any_of(out.begin(), out.end(), [&](const VncHost& o) { return o.name == h.name; }))
            error = "The name is used more than once.";
        if (!error.empty()) {
            if (warnings) warnings->push_back("VNC host " + h.name + " was skipped: " + error);
            continue;
        }
        out.push_back(h);
    }
    return out;
}

bool ParseVncAddress(const std::string& text, std::string& host, int& port) {
    std::string t = text;
    while (!t.empty() && t.front() == ' ') t.erase(0, 1);
    while (!t.empty() && t.back() == ' ') t.pop_back();
    port = 5900;
    std::string rest;
    if (!t.empty() && t.front() == '[') {
        const size_t close = t.find(']');
        if (close == std::string::npos) return false;
        host = t.substr(0, close + 1);
        rest = t.substr(close + 1);
    } else {
        const size_t colon = t.find(':');
        host = t.substr(0, colon);
        if (colon != std::string::npos) rest = t.substr(colon);
    }
    if (!rest.empty()) {
        if (rest.compare(0, 2, "::") == 0) {  // a port
            const std::string p = rest.substr(2);
            if (!Digits(p, 5)) return false;
            port = std::atoi(p.c_str());
            if (port < 1 || port > 65535) return false;
        } else if (rest[0] == ':') {  // a display
            const std::string d = rest.substr(1);
            if (!Digits(d, 2)) return false;
            port = 5900 + std::atoi(d.c_str());
        } else {
            return false;
        }
    }
    return ValidHostName(host);
}

std::string VncAddress(const std::string& host, int port) {
    if (port == 5900) return host;
    if (port > 5900 && port < 6000) return host + ":" + std::to_string(port - 5900);
    return host + "::" + std::to_string(port);
}

}  // namespace tn
