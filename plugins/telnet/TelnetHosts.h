// The telnet plugin's saved hosts: "telnetHosts" in settings.json, plus the telnet hosts of the "hosts" list that SSH
// and telnet shared before telnet was a plugin.
#pragma once

#include <string>
#include <vector>

#include "Json.h"

namespace tn {

struct TelnetHost {
    std::string name;
    std::string host;
    int port = 23;
    bool production = false;
    std::string timezone;

    bool operator==(const TelnetHost& o) const {
        return name == o.name && host == o.host && port == o.port && production == o.production &&
               timezone == o.timezone;
    }
};

// Why a host can't be used, or nothing if it can.
std::string ValidateTelnetHost(const TelnetHost& host);
Json TelnetHostToJson(const TelnetHost& host);

// Reads `telnetHosts`, then the telnet entries of the old shared `hosts` list that aren't there already. `legacy` is
// set when any came from `hosts`, so that saving moves them across.
std::vector<TelnetHost> LoadTelnetHosts(const Json& telnetHosts, const Json& hosts, std::vector<std::string>* warnings,
                                        bool* legacy);

// The shared `hosts` list without its telnet entries.
Json WithoutTelnetHosts(const Json& hosts);

}  // namespace tn
