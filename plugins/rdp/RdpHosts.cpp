#include "RdpHosts.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace tn {

namespace {

bool HostChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_'; }

bool ValidHostName(const std::string& h) {
    if (h.empty() || h.size() > 255 || h[0] == '-') return false;
    if (h.front() == '[') {  // IPv6
        if (h.back() != ']' || h.size() < 4) return false;
        return std::all_of(h.begin() + 1, h.end() - 1, [](char c) {
            return std::isxdigit(static_cast<unsigned char>(c)) || c == ':' || c == '.' || c == '%';
        });
    }
    return std::all_of(h.begin(), h.end(), HostChar);
}

bool ValidUser(const std::string& u) {
    // DOMAIN\user, user@domain: no spaces at the ends, quotes or control characters.
    return u.size() <= 256 && std::none_of(u.begin(), u.end(), [](char c) {
               return static_cast<unsigned char>(c) < 0x20 || c == '"' || c == 0x7F;
           });
}

}  // namespace

std::string ValidateRdpHost(const RdpHost& h) {
    if (h.name.empty()) return "Enter a name.";
    if (h.name.size() > 100 || std::any_of(h.name.begin(), h.name.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; }))
        return "The name is too long or has characters that can't be used.";
    if (h.host.empty()) return "Enter the computer's name or IP address.";
    if (!ValidHostName(h.host)) return "The computer must be a host name or IP address (IPv6 in brackets), without spaces.";
    if (h.port < 1 || h.port > 65535) return "The port must be between 1 and 65535.";
    if (!ValidUser(h.user)) return "The user name has characters that can't be used.";
    return {};
}

Json RdpHostToJson(const RdpHost& h) {
    Json j = Json::MakeObject();
    j.set("name", h.name);
    j.set("host", h.host);
    if (h.port != 3389) j.set("port", h.port);
    if (!h.user.empty()) j.set("user", h.user);
    if (h.admin) j.set("admin", true);
    return j;
}

std::vector<RdpHost> LoadRdpHosts(const Json& list, std::vector<std::string>* warnings) {
    std::vector<RdpHost> out;
    for (size_t i = 0; list.isArray() && i < list.size(); ++i) {
        const Json& j = list.at(i);
        RdpHost h;
        h.host = j["host"].asString();
        h.name = j["name"].asString(h.host);
        h.port = j["port"].asInt(3389);
        h.user = j["user"].asString();
        h.admin = j["admin"].asBool(false);
        std::string error = ValidateRdpHost(h);
        if (error.empty() && std::any_of(out.begin(), out.end(), [&](const RdpHost& o) { return o.name == h.name; }))
            error = "The name is used more than once.";
        if (!error.empty()) {
            if (warnings) warnings->push_back("Remote Desktop host " + h.name + " was skipped: " + error);
            continue;
        }
        out.push_back(h);
    }
    return out;
}

bool ParseRdpAddress(const std::string& text, std::string& host, int& port) {
    std::string t = text;
    while (!t.empty() && t.front() == ' ') t.erase(0, 1);
    while (!t.empty() && t.back() == ' ') t.pop_back();
    port = 3389;
    std::string portText;
    bool hasPort = false;
    if (!t.empty() && t.front() == '[') {
        const size_t close = t.find(']');
        if (close == std::string::npos) return false;
        host = t.substr(0, close + 1);
        if (close + 1 < t.size()) {
            if (t[close + 1] != ':') return false;
            hasPort = true;
            portText = t.substr(close + 2);
        }
    } else {
        const size_t colon = t.find(':');
        if (colon != std::string::npos && t.find(':', colon + 1) != std::string::npos) return false;  // bare IPv6
        host = t.substr(0, colon);
        if (colon != std::string::npos) {
            hasPort = true;
            portText = t.substr(colon + 1);
        }
    }
    if (hasPort) {
        if (portText.empty() || portText.size() > 5 ||
            !std::all_of(portText.begin(), portText.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
            return false;
        port = std::atoi(portText.c_str());
        if (port < 1 || port > 65535) return false;
    }
    return ValidHostName(host);
}

std::string RdpAddress(const std::string& host, int port) {
    return port == 3389 ? host : host + ":" + std::to_string(port);
}

std::wstring MstscArguments(const std::string& host, int port, int width, int height, bool admin) {
    // Remote Desktop takes sizes from 200 x 200 to 8192 x 8192.
    width = std::clamp(width, 200, 8192);
    height = std::clamp(height, 200, 8192);
    const std::string address = RdpAddress(host, port);
    std::wstring args = L"/v:" + std::wstring(address.begin(), address.end());
    args += L" /w:" + std::to_wstring(width) + L" /h:" + std::to_wstring(height);
    if (admin) args += L" /admin";
    return args;
}

}  // namespace tn
