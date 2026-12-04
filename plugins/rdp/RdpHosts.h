// The RDP plugin's saved hosts ("rdpHosts" in settings.json), computer addresses, and the command line for Windows'
// Remote Desktop client.
#pragma once

#include <string>
#include <vector>

#include "Json.h"

namespace tn {

struct RdpHost {
    std::string name;
    std::string host;   // a host name or IP address; IPv6 in brackets
    int port = 3389;
    std::string user;   // suggested to Remote Desktop for this computer; empty leaves it to ask
    bool admin = false; // the administrative session (/admin)

    bool operator==(const RdpHost& o) const {
        return name == o.name && host == o.host && port == o.port && user == o.user && admin == o.admin;
    }
};

// Why a host can't be used, or nothing if it can.
std::string ValidateRdpHost(const RdpHost& host);
Json RdpHostToJson(const RdpHost& host);
std::vector<RdpHost> LoadRdpHosts(const Json& list, std::vector<std::string>* warnings);

// "host", "host:port", "[IPv6]" or "[IPv6]:port", as typed or as Remote Desktop's recent list has them. False for
// anything else, such as text with spaces, quotes or a leading '-' that could be taken for something else.
bool ParseRdpAddress(const std::string& text, std::string& host, int& port);
// The address as Remote Desktop takes it: the port left off when it is 3389.
std::string RdpAddress(const std::string& host, int port);

// Arguments for mstsc.exe: the computer, the size to start at (kept within what Remote Desktop accepts) and the
// administrative session. Nothing from a settings file, so Windows doesn't warn about an unsigned connection file.
std::wstring MstscArguments(const std::string& host, int port, int width, int height, bool admin);

}  // namespace tn
