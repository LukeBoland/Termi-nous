#include "HostLookup.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>

namespace tn {

namespace {

constexpr char kHostMark[] = "{host}";  // stands for the machine's address in a web page's

struct PluginHosts {
    const char* plugin;
    const char* key;  // its own list in settings.json
    int port;         // when a host doesn't say
    bool brackets;    // whether it writes IPv6 addresses in brackets
};
constexpr PluginHosts kPlugins[] = {
    {"ssh", "hosts", 22, false},          {"telnet", "telnetHosts", 23, false}, {"ftp", "ftpSites", 21, false},
    {"rdp", "rdpHosts", 3389, true},      {"vnc", "vncHosts", 5900, true},      {"rcon", "rconServers", 25575, true},
    {"webconsoles", "webConsoles", 0, true},
    {"cloud", "cloud", 0, false},  // under its "hosts"; known by what the provider calls them, not by address
};

const PluginHosts* Find(const std::string& plugin) {
    for (const PluginHosts& p : kPlugins)
        if (plugin == p.plugin) return &p;
    return nullptr;
}

bool IsCloud(const PluginHosts& p) { return std::string(p.plugin) == "cloud"; }
bool IsWeb(const PluginHosts& p) { return std::string(p.plugin) == "webconsoles"; }

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Bare(const std::string& host) {
    return host.size() > 2 && host.front() == '[' && host.back() == ']' ? host.substr(1, host.size() - 2) : host;
}

std::string Written(const PluginHosts& p, const std::string& host) {
    const std::string bare = Bare(host);
    return p.brackets && bare.find(':') != std::string::npos ? "[" + bare + "]" : bare;
}

// Where the host is in a web address: "https://[here]:5001/". An empty range if it isn't one.
std::pair<size_t, size_t> HostInUrl(const std::string& url) {
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) return {0, 0};
    const size_t start = scheme + 3;
    const size_t bracket = url.compare(start, 1, "[") == 0 ? url.find(']', start) : std::string::npos;
    const size_t end = bracket != std::string::npos ? bracket + 1 : url.find_first_of(":/?#", start);
    return {start, end == std::string::npos ? url.size() : end};
}

const Json& OwnList(const Json& settings, const PluginHosts& p) {
    return IsCloud(p) ? settings[p.key]["hosts"] : settings[p.key];
}

// The machine a plugin's host is on, without IPv6's brackets; empty for a cloud host, which has no address.
std::string AddressOf(const PluginHosts& p, const Json& host) {
    if (!IsWeb(p)) return Bare(host["host"].asString());
    const std::string url = host["url"].asString();
    const auto [start, end] = HostInUrl(url);
    return Bare(url.substr(start, end - start));
}

int PortOf(const PluginHosts& p, const Json& host) {
    if (IsWeb(p)) {
        const std::string url = host["url"].asString();
        const size_t end = HostInUrl(url).second;
        if (end < url.size() && url[end] == ':') return std::atoi(url.c_str() + end + 1);
        return Lower(url).rfind("https:", 0) == 0 ? 443 : 80;
    }
    return host["port"].asInt(std::string(p.plugin) == "ftp" && host["security"].asString() == "implicit" ? 990 : p.port);
}

// What a plugin's host is called: its name, or as the plugins do without one, its address.
std::string NameOf(const Json& host) {
    for (const char* key : {"name", "host", "target", "url"})
        if (host[key].isString()) return host[key].asString();
    return {};
}

// Whether two are the same place. For a cloud host, the same target.
bool SamePlace(const PluginHosts& p, const Json& a, const Json& b) {
    if (IsCloud(p))
        return a["target"].asString() == b["target"].asString() && a["provider"].asString() == b["provider"].asString();
    return Lower(AddressOf(p, a)) == Lower(AddressOf(p, b)) && PortOf(p, a) == PortOf(p, b);
}

Json Without(const Json& object, const std::string& key) {
    Json out = Json::MakeObject();
    for (size_t i = 0; i < object.objectSize(); ++i)
        if (object.keyAt(i) != key) out.set(object.keyAt(i), object.valueAt(i));
    return out;
}

Json With(const Json& object, const std::string& key, const Json& value, bool there) {
    if (!there) return object.has(key) ? Without(object, key) : object;
    Json out = object;
    out.set(key, value);
    return out;
}

// A machine of the lookup list as the plugin's own list would have it.
Json AsPluginHost(const PluginHosts& p, const Json& machine) {
    const Json& part = machine["plugins"][p.plugin];
    const std::string address = Written(p, machine["host"].asString());
    Json out = Json::MakeObject();
    out.set("name", part["name"].isString() ? part["name"] : Json(NameOf(machine)));
    if (!IsCloud(p) && !IsWeb(p)) out.set("host", address);
    for (size_t i = 0; i < part.objectSize(); ++i)
        if (part.keyAt(i) != "name") out.set(part.keyAt(i), part.valueAt(i));
    if (IsWeb(p)) {
        std::string url = part["url"].asString();
        if (const size_t mark = url.find(kHostMark); mark != std::string::npos) url.replace(mark, sizeof(kHostMark) - 1, address);
        out.set("url", url);
    }
    for (const char* shared : {"production", "timezone"})
        if (machine.has(shared)) out.set(shared, machine[shared]);
    return out;
}

// The machine with a plugin's host, as its own list would have it, put back.
Json WithPluginHost(const PluginHosts& p, Json machine, const Json& host, const std::string& partName) {
    const std::string address = AddressOf(p, host);
    if (!address.empty() && Lower(address) != Lower(Bare(machine["host"].asString()))) machine.set("host", address);
    for (const char* shared : {"production", "timezone"}) machine = With(machine, shared, host[shared], host.has(shared));

    Json part = Json::MakeObject();
    if (!partName.empty()) part.set("name", partName);
    for (size_t i = 0; i < host.objectSize(); ++i) {
        const std::string& key = host.keyAt(i);
        if (key != "name" && key != "production" && key != "timezone" && (key != "host" || IsCloud(p))) part.set(key, host.valueAt(i));
    }
    if (IsWeb(p)) {
        std::string url = host["url"].asString();
        const auto [start, end] = HostInUrl(url);
        if (end > start) url.replace(start, end - start, kHostMark);
        part.set("url", url);
    }
    Json parts = machine["plugins"].isObject() ? machine["plugins"] : Json::MakeObject();
    parts.set(p.plugin, part);
    machine.set("plugins", parts);
    return machine;
}

std::vector<Json> Items(const Json& list) {
    std::vector<Json> out;
    for (size_t i = 0; list.isArray() && i < list.size(); ++i) out.push_back(list.at(i));
    return out;
}

Json List(const std::vector<Json>& items) {
    Json out = Json::MakeArray();
    for (const Json& item : items) out.push(item);
    return out;
}

bool UsedBy(const Json& machine, const PluginHosts& p) { return machine["plugins"][p.plugin].isObject(); }

// Only what is different is written, so that the rest of settings.json, comments too, stays as it is.
void Change(const Json& settings, const std::string& key, Json value, SettingsChanges& changes) {
    if (settings[key].Dump(0) != value.Dump(0)) changes.push_back({key, std::move(value)});
}

}  // namespace

const std::vector<std::string>& HostPlugins() {
    static const std::vector<std::string> ids = [] {
        std::vector<std::string> out;
        for (const PluginHosts& p : kPlugins) out.push_back(p.plugin);
        return out;
    }();
    return ids;
}

Json HostsFor(const Json& settings, const std::string& plugin) {
    const PluginHosts* p = Find(plugin);
    if (!p) return {};
    std::vector<Json> machines;
    for (const Json& machine : Items(settings[kHostLookupKey]))
        if (UsedBy(machine, *p)) machines.push_back(AsPluginHost(*p, machine));
    if (machines.empty()) return OwnList(settings, *p);  // as it is, even if it isn't a list: the plugin says so
    std::vector<Json> all = Items(OwnList(settings, *p));
    all.insert(all.end(), machines.begin(), machines.end());
    return List(all);
}

std::set<std::pair<std::string, int>> HostPlaces(const std::string& plugin, const Json& hosts) {
    std::set<std::pair<std::string, int>> out;
    const PluginHosts* p = Find(plugin);
    if (!p || IsCloud(*p)) return out;
    for (const Json& host : Items(hosts))
        if (const std::string address = AddressOf(*p, host); !address.empty()) out.emplace(Lower(address), PortOf(*p, host));
    return out;
}

bool HostsSaved(const Json& settings, const std::string& plugin, const Json& hosts, SettingsChanges& changes) {
    const PluginHosts* p = Find(plugin);
    if (!p || !hosts.isArray()) return false;

    std::set<std::string> ownNames;
    for (const Json& host : Items(OwnList(settings, *p))) ownNames.insert(NameOf(host));

    // The lookup list's hosts that the plugin could have shown: not those whose name one before them has.
    std::vector<Json> machines = Items(settings[kHostLookupKey]);
    struct Shown {
        size_t machine;
        Json before;
        const Json* now = nullptr;
    };
    std::vector<Shown> shown;
    std::set<std::string> seen = ownNames;
    for (size_t i = 0; i < machines.size(); ++i) {
        if (!UsedBy(machines[i], *p)) continue;
        Json before = AsPluginHost(*p, machines[i]);
        if (seen.insert(NameOf(before)).second) shown.push_back({i, std::move(before)});
    }

    const std::vector<Json> edited = Items(hosts);
    std::vector<bool> taken(edited.size());
    const auto match = [&](auto same) {
        for (Shown& s : shown)
            for (size_t i = 0; !s.now && i < edited.size(); ++i)
                if (!taken[i] && !ownNames.count(NameOf(edited[i])) && same(s.before, edited[i])) {
                    s.now = &edited[i];
                    taken[i] = true;
                }
    };
    match([](const Json& a, const Json& b) { return NameOf(a) == NameOf(b); });
    match([&](const Json& a, const Json& b) { return SamePlace(*p, a, b); });

    std::set<std::string> names;
    for (const Json& machine : machines) names.insert(NameOf(machine));
    std::vector<bool> gone(machines.size());
    for (const Shown& s : shown) {
        Json& machine = machines[s.machine];
        if (!s.now) {
            machine.set("plugins", Without(machine["plugins"], p->plugin));
            gone[s.machine] = machine["plugins"].objectSize() == 0;
            continue;
        }
        const std::string name = NameOf(*s.now);
        // Renamed in the only plugin that uses it, the machine is; otherwise only what this plugin calls it.
        if (name != NameOf(machine) && machine["plugins"].objectSize() == 1 && names.insert(name).second) machine.set("name", name);
        machine = WithPluginHost(*p, machine, *s.now, name == NameOf(machine) ? "" : name);
    }

    Json own = Json::MakeArray();
    for (size_t i = 0; i < edited.size(); ++i)
        if (!taken[i]) own.push(edited[i]);
    if (own.size() > 0 || !OwnList(settings, *p).isNull()) {
        if (IsCloud(*p)) {
            Json cloud = settings[p->key].isObject() ? settings[p->key] : Json::MakeObject();
            cloud.set("hosts", own);
            own = std::move(cloud);
        }
        Change(settings, p->key, std::move(own), changes);
    }
    if (!shown.empty()) {
        std::vector<Json> kept;
        for (size_t i = 0; i < machines.size(); ++i)
            if (!gone[i]) kept.push_back(machines[i]);
        Change(settings, kHostLookupKey, List(kept), changes);
    }
    return true;
}

HostAdded AddHost(const Json& settings, const std::string& plugin, const Json& host, SettingsChanges& changes,
                  std::string& name, std::string& error) {
    const PluginHosts* p = Find(plugin);
    if (!p || IsCloud(*p)) {
        error = "The " + plugin + " plugin has no hosts that can be added by address.";
        return HostAdded::No;
    }
    // Checked here too, as names come from the network. The plugins check the rest when they read it.
    const std::string address = AddressOf(*p, host);
    if (address.empty() || address.size() > 255 || address[0] == '-' || std::any_of(address.begin(), address.end(), [](unsigned char c) {
            return !std::isalnum(c) && std::string(".-_:%").find(static_cast<char>(c)) == std::string::npos;
        })) {
        error = "The address must be a host name or IP address, without spaces or other punctuation.";
        return HostAdded::No;
    }
    const int port = PortOf(*p, host);
    if (port < 1 || port > 65535) {
        error = "The port must be between 1 and 65535.";
        return HostAdded::No;
    }
    name = host["name"].asString(address);
    if (name.empty() || name.size() > 100 || std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; })) {
        error = "The name is empty, too long, or has characters that can't be used.";
        return HostAdded::No;
    }
    if (!settings[kHostLookupKey].isNull() && !settings[kHostLookupKey].isArray()) {
        error = "\"hostLookup\" in settings.json should be a list: correct it first.";
        return HostAdded::No;
    }

    std::set<std::string> taken;  // by the plugin's hosts
    for (const Json& h : Items(HostsFor(settings, plugin))) {
        if (SamePlace(*p, h, host)) {
            name = NameOf(h);
            return HostAdded::Already;
        }
        taken.insert(NameOf(h));
    }

    std::vector<Json> machines = Items(settings[kHostLookupKey]);
    for (Json& machine : machines) {
        if (UsedBy(machine, *p) || Lower(Bare(machine["host"].asString())) != Lower(address) || taken.count(NameOf(machine))) continue;
        name = NameOf(machine);
        Json added = host;
        for (const char* shared : {"production", "timezone"}) added = With(added, shared, machine[shared], machine.has(shared));
        machine = WithPluginHost(*p, machine, added, "");
        Change(settings, kHostLookupKey, List(machines), changes);
        return HostAdded::Yes;
    }

    for (const Json& machine : machines) taken.insert(NameOf(machine));
    if (taken.count(name)) {
        const std::string at = address.substr(0, 60) + ":" + std::to_string(port);
        const std::string base = name.size() + at.size() < 90 ? name + " (" + at + ")" : at;
        name = base;
        for (int n = 2; taken.count(name); ++n) name = base + " " + std::to_string(n);
    }
    Json machine = Json::MakeObject();
    machine.set("name", name);
    machine.set("host", address);
    machines.push_back(WithPluginHost(*p, machine, host, ""));
    Change(settings, kHostLookupKey, List(machines), changes);
    return HostAdded::Yes;
}

}  // namespace tn
