// The VNC plugin's saved hosts ("vncHosts" in settings.json) and computer addresses.
#pragma once

#include <string>
#include <vector>

#include "Json.h"

namespace tn {

struct VncHost {
    std::string name;
    std::string host;      // a host name or IP address; IPv6 in brackets
    int port = 5900;
    bool viewOnly = false; // shows the screen without sending the keyboard and mouse
    std::string passwordFrom;  // the server's password, saved elsewhere ("vault:<name>" or "cred:<target>"), or none
    bool production = false;
    std::string timezone;

    bool operator==(const VncHost& o) const {
        return name == o.name && host == o.host && port == o.port && viewOnly == o.viewOnly &&
               passwordFrom == o.passwordFrom && production == o.production && timezone == o.timezone;
    }
};

// Why a host can't be used, or nothing if it can.
std::string ValidateVncHost(const VncHost& host);
Json VncHostToJson(const VncHost& host);
std::vector<VncHost> LoadVncHosts(const Json& list, std::vector<std::string>* warnings);

// VNC's ways of writing an address: "host" (display 0, port 5900), "host:1" (a display number under 100, port 5901),
// "host::5999" (a port), and the same with "[IPv6]". False for anything else.
bool ParseVncAddress(const std::string& text, std::string& host, int& port);
// The address written back: "host", "host:N" for ports 5901 to 5999, "host::port" for others.
std::string VncAddress(const std::string& host, int port);

}  // namespace tn
