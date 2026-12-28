// The hosts: one list of computers ("hostLookup" in settings.json), each with all that is known about it in one record,
// which every plugin with hosts reads.
//
//   {"name": "nas", "host": "192.168.1.20", "production": true, "timezone": "UTC", "type": "storage",
//    "mac": "00:11:22:33:44:55", "portNames": [{"port": 3000, "name": "Grafana"}], "hiddenFrom": ["vnc"],
//    "plugins": {"ssh": {"port": 22, "user": "me"}, "webconsoles": [{"url": "https://{host}:5001/"},
//                                                                    {"name": "Grafana", "url": "http://{host}:3000/"}]}}
//
// What is under a plugin's id is that plugin's alone: one entry, or a list of them, in the form its own list had, with a
// "name" where that isn't the computer's, and "production" or "timezone" where they aren't. "hiddenFrom" has the plugins
// that don't see the host.
//
// Before, each plugin had a list of its own ("rdpHosts" and so on). Those are still read, and moved here at the start and
// by the next change (HostsInOnePlace).
#pragma once

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "Json.h"

namespace tn {

inline constexpr char kHostLookupKey[] = "hostLookup";
inline constexpr char kMapPlugin[] = "netmap";  // sees hosts too, but has no entries for them

// The plugins that have hosts.
const std::vector<std::string>& HostPlugins();

// A plugin's hosts, in the form its own list had: that list as it is in `settings` (the root of settings.json), then those
// of the records. Null if there are none. Those hidden from the plugin are left out, unless `hiddenToo`.
Json HostsFor(const Json& settings, const std::string& plugin, bool hiddenToo = false);

// The addresses, in lower case, and ports of a plugin's hosts (HostsFor). None for cloud hosts, which have no address.
std::set<std::pair<std::string, int>> HostPlaces(const std::string& plugin, const Json& hosts);

// The top-level keys to change, and what to.
using SettingsChanges = std::vector<std::pair<std::string, Json>>;
Json WithChanges(Json settings, const SettingsChanges& changes);

// Moves the plugins' own lists into the records, and joins the records with the same address: nothing if that is so
// already. What can't be moved, such as an entry without an address, stays in its list.
SettingsChanges HostsInOnePlace(const Json& settings);

// After `hosts` (HostsFor, edited) has been saved by the plugin: each goes back to its record, known by its name, or by its
// address if it was renamed, and new ones to the record with their address, or one of their own. One taken out stays for
// the other plugins using it. False for a plugin that has no hosts.
bool HostsSaved(const Json& settings, const std::string& plugin, const Json& hosts, SettingsChanges& changes);

enum class HostAdded {
    No,       // `error` says why
    Yes,
    Already,  // the plugin has that address and port
};
// Adds a host for a plugin, given as in the plugin's own list, to the record of its address, which is made if there is
// none. If it was hidden from the plugin, it no longer is. `name` gets what the plugin calls it, which has the address
// added if the name was taken.
HostAdded AddHost(const Json& settings, const std::string& plugin, const Json& host, SettingsChanges& changes,
                  std::string& name, std::string& error);

// --- The records, for the windows that show them

struct HostUse {
    std::string plugin, name;
    int port = 0;  // 0 for a cloud host
    bool operator==(const HostUse&) const = default;
};
struct HostRecord {
    std::string name, host, timezone, type, mac;
    bool production = false;
    bool productionDiffers = false;  // for some of its entries; SaveHost without it sets them all
    std::map<int, std::string> portNames;
    std::set<std::string> seenBy;  // the plugins it is shown in; kMapPlugin too
    std::vector<HostUse> uses;     // the plugins' entries, those hidden too; not changed by SaveHost
    bool operator==(const HostRecord&) const = default;
};
struct HostType {
    const char* id;
    const char* label;
};
const std::vector<HostType>& HostTypes();

std::vector<HostRecord> AllHosts(const Json& settings);
// Adds a host (no `before`), changes one, or removes one (no `after`). Seen by a plugin that has no entry for it, one with
// the usual port is made. False with why.
bool SaveHost(const Json& settings, const HostRecord* before, const HostRecord* after, SettingsChanges& changes, std::string& error);
// Puts the type, MAC address and port names of a device known by `addresses` in its record, which is made, with `known`'s
// name, if there is none and there is something to put there.
SettingsChanges HostDetailsSaved(const Json& settings, const std::vector<std::string>& addresses, const HostRecord& known);

// Adds what the hosts of `from`, such as a connection book, have and `settings` doesn't; with `overwrite`, theirs win.
struct HostsMerged {
    size_t added = 0, updated = 0, skipped = 0;
};
SettingsChanges MergeHosts(const Json& settings, const Json& from, bool overwrite, HostsMerged& merged);

}  // namespace tn
