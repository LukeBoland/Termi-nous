// The host lookup list: one list of machines ("hostLookup" in settings.json) that every plugin with hosts reads, next
// to the list of its own that it has always had ("rdpHosts" and so on), which is left as it is.
//
//   {"name": "nas", "host": "192.168.1.20", "production": true, "timezone": "UTC",
//    "plugins": {"ssh": {"port": 22, "user": "me"}, "webconsoles": {"url": "https://{host}:5001/"}}}
//
// The address, the production mark and the timezone are the machine's, shared by the plugins it is used in. What is
// under a plugin's id is that plugin's alone, in the form of its own list, with a "name" there if it calls the machine
// something else.
#pragma once

#include <set>
#include <string>
#include <utility>
#include <vector>

#include "Json.h"

namespace tn {

inline constexpr char kHostLookupKey[] = "hostLookup";

// The plugins that have hosts.
const std::vector<std::string>& HostPlugins();

// A plugin's hosts, in the form of its own list: that list as it is in `settings` (the root of settings.json), then the
// lookup list's. Null if there are none.
Json HostsFor(const Json& settings, const std::string& plugin);

// The addresses, in lower case, and ports of a plugin's hosts (HostsFor). None for cloud hosts, which have no address.
std::set<std::pair<std::string, int>> HostPlaces(const std::string& plugin, const Json& hosts);

// The top-level keys to change, and what to.
using SettingsChanges = std::vector<std::pair<std::string, Json>>;

// After `hosts` (HostsFor, edited) has been saved by the plugin: hosts of the lookup list go back to it, by their name, or
// by their address if they were renamed; the others are the plugin's own list. One taken out of the lookup list's stays
// for the other plugins using it. False for a plugin that has no hosts.
bool HostsSaved(const Json& settings, const std::string& plugin, const Json& hosts, SettingsChanges& changes);

enum class HostAdded {
    No,       // `error` says why
    Yes,
    Already,  // the plugin has that address and port
};
// Adds a host for a plugin, given as in the plugin's own list. A machine the lookup list has already is used for this
// plugin too, rather than added twice. `name` gets what it is called there, which has the address added if the name was
// taken.
HostAdded AddHost(const Json& settings, const std::string& plugin, const Json& host, SettingsChanges& changes,
                  std::string& name, std::string& error);

}  // namespace tn
