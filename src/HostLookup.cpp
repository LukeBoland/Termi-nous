#include "HostLookup.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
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

constexpr const char* kShared[] = {"production", "timezone"};  // the computer's, unless an entry has its own

// As the plugins read it: not there is false, or empty.
Json SharedValue(const Json& object, const std::string& key) {
    return key == "production" ? Json(object[key].asBool()) : Json(object[key].asString());
}
bool Same(const Json& a, const Json& b) { return a.Dump(0) == b.Dump(0); }
bool IsSet(const Json& shared) { return shared.asBool() || !shared.asString().empty(); }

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

// A plugin's entries in a record.
std::vector<Json> Parts(const Json& record, const std::string& plugin) {
    const Json& there = record["plugins"][plugin];
    if (there.isObject()) return {there};
    std::vector<Json> out = Items(there);
    std::erase_if(out, [](const Json& part) { return !part.isObject(); });
    return out;
}

Json WithParts(Json record, const std::string& plugin, const std::vector<Json>& parts) {
    const Json before = record["plugins"].isObject() ? record["plugins"] : Json::MakeObject();
    record.set("plugins", With(before, plugin, parts.size() == 1 ? parts[0] : List(parts), !parts.empty()));
    return record;
}

size_t PartCount(const Json& record) {
    size_t count = 0;
    for (const PluginHosts& p : kPlugins) count += Parts(record, p.plugin).size();
    return count;
}

bool Hidden(const Json& record, const std::string& plugin) {
    const std::vector<Json> from = Items(record["hiddenFrom"]);
    return std::any_of(from.begin(), from.end(), [&](const Json& id) { return id.asString() == plugin; });
}

Json WithHidden(const Json& record, const std::string& plugin, bool hidden) {
    if (Hidden(record, plugin) == hidden) return record;
    std::vector<Json> from = Items(record["hiddenFrom"]);
    if (hidden) from.push_back(plugin);
    else std::erase_if(from, [&](const Json& id) { return id.asString() == plugin; });
    return With(record, "hiddenFrom", List(from), !from.empty());
}

// An entry of a record as the plugin's own list would have it.
Json AsPluginHost(const PluginHosts& p, const Json& record, const Json& part) {
    const std::string address = Written(p, record["host"].asString());
    Json out = Json::MakeObject();
    out.set("name", part["name"].isString() ? part["name"] : Json(NameOf(record)));
    if (!IsCloud(p) && !IsWeb(p)) out.set("host", address);
    for (size_t i = 0; i < part.objectSize(); ++i)
        if (const std::string& key = part.keyAt(i); key != "name" && key != kShared[0] && key != kShared[1]) out.set(key, part.valueAt(i));
    if (IsWeb(p)) {
        std::string url = part["url"].asString();
        if (const size_t mark = url.find(kHostMark); mark != std::string::npos) url.replace(mark, sizeof(kHostMark) - 1, address);
        out.set("url", url);
    }
    for (const char* shared : kShared) {
        const Json& from = part.has(shared) ? part : record;
        if (from.has(shared)) out.set(shared, from[shared]);
    }
    return out;
}

// What only the plugin has of a host of its own list.
Json PartOf(const PluginHosts& p, const Json& host, const std::string& name) {
    Json part = Json::MakeObject();
    if (!name.empty()) part.set("name", name);
    for (size_t i = 0; i < host.objectSize(); ++i) {
        const std::string& key = host.keyAt(i);
        if (key != "name" && key != kShared[0] && key != kShared[1] && (key != "host" || IsCloud(p))) part.set(key, host.valueAt(i));
    }
    if (IsWeb(p)) {
        std::string url = host["url"].asString();
        const auto [start, end] = HostInUrl(url);
        if (end > start) url.replace(start, end - start, kHostMark);
        part.set("url", url);
    }
    return part;
}

// A record for one host of a plugin's own list.
Json RecordOf(const PluginHosts& p, const Json& host) {
    Json record = Json::MakeObject();
    record.set("name", NameOf(host));
    if (const std::string address = AddressOf(p, host); !IsCloud(p) && !address.empty()) record.set("host", address);
    for (const char* shared : kShared)
        if (host.has(shared)) record.set(shared, host[shared]);
    return WithParts(std::move(record), p.plugin, {PartOf(p, host, "")});
}

bool CanMove(const PluginHosts& p, const Json& host) {
    return host.isObject() && !NameOf(host).empty() && (IsCloud(p) || !AddressOf(p, host).empty());
}
// From before telnet was a plugin: in SSH's list.
bool IsOldTelnet(const PluginHosts& p, const Json& host) {
    return std::string(p.plugin) == "ssh" && host["protocol"].asString() == "telnet";
}

template <class F>
Json EachPart(Json record, F change) {
    for (const PluginHosts& p : kPlugins) {
        std::vector<Json> parts = Parts(record, p.plugin);
        if (parts.empty()) continue;
        for (Json& part : parts) part = change(p, part);
        record = WithParts(std::move(record), p.plugin, parts);
    }
    return record;
}

// The name and shared values that each entry has now, written in it, so that the record's can change.
Json SpelledOut(const Json& record) {
    return EachPart(record, [&](const PluginHosts&, Json part) {
        if (!part["name"].isString()) {
            Json named = Json::MakeObject();
            named.set("name", NameOf(record));
            for (size_t i = 0; i < part.objectSize(); ++i) named.set(part.keyAt(i), part.valueAt(i));
            part = std::move(named);
        }
        for (const char* shared : kShared)
            if (!part.has(shared)) part.set(shared, SharedValue(record, shared));
        return part;
    });
}
// And taken out again where they are the record's.
Json Trimmed(const Json& record) {
    return EachPart(record, [&](const PluginHosts&, Json part) {
        if (part["name"].asString() == NameOf(record)) part = Without(part, "name");
        for (const char* shared : kShared)
            if (part.has(shared) && Same(SharedValue(part, shared), SharedValue(record, shared))) part = Without(part, shared);
        return part;
    });
}

std::map<int, std::string> PortNames(const Json& record) {
    std::map<int, std::string> out;
    for (const Json& one : Items(record["portNames"])) {
        const double port = one["port"].asNumber();
        if (port >= 1 && port <= 65535 && !one["name"].asString().empty()) out.emplace(static_cast<int>(port), one["name"].asString());
    }
    return out;
}
Json WithPortNames(const Json& record, const std::map<int, std::string>& names) {
    if (PortNames(record) == names) return record;
    Json list = Json::MakeArray();
    for (const auto& [port, name] : names) {
        Json one = Json::MakeObject();
        one.set("port", port);
        one.set("name", name);
        list.push(std::move(one));
    }
    return With(record, "portNames", list, !names.empty());
}

// "nas (192.168.1.20:8080)", for another port of a computer: not what to call it, if it can be helped.
bool NamedByPort(const Json& record) { return NameOf(record).find(" (" + record["host"].asString() + ":") != std::string::npos; }

// Two records of one computer.
Json Joined(const Json& first, const Json& second) {
    Json a = SpelledOut(first);
    const Json b = SpelledOut(second);
    if (NamedByPort(first) && !NamedByPort(second)) a.set("name", NameOf(second));
    for (const char* shared : kShared) {
        const Json value = IsSet(SharedValue(first, shared)) ? SharedValue(first, shared) : SharedValue(second, shared);
        if (!Same(value, SharedValue(first, shared))) a.set(shared, value);
    }
    for (const PluginHosts& p : kPlugins) {
        std::vector<Json> parts = Parts(a, p.plugin);
        const std::vector<Json> more = Parts(b, p.plugin);
        // Seen in one of them, it is seen.
        const bool seen = (!parts.empty() && !Hidden(first, p.plugin)) || (!more.empty() && !Hidden(second, p.plugin));
        const bool hidden = !seen && (Hidden(first, p.plugin) || Hidden(second, p.plugin));
        parts.insert(parts.end(), more.begin(), more.end());
        if (!more.empty()) a = WithParts(std::move(a), p.plugin, parts);
        a = WithHidden(a, p.plugin, hidden);
    }
    if (Hidden(second, kMapPlugin)) a = WithHidden(a, kMapPlugin, true);
    std::map<int, std::string> names = PortNames(a);
    const std::map<int, std::string> more = PortNames(b);
    names.insert(more.begin(), more.end());
    a = WithPortNames(a, names);
    for (size_t i = 0; i < b.objectSize(); ++i)
        if (const std::string& key = b.keyAt(i); !a.has(key) && key != "hiddenFrom") a.set(key, b.valueAt(i));
    return Trimmed(a);
}

std::string AddressKey(const Json& record) { return Lower(Bare(record["host"].asString())); }

// One record for each address, where the first with it was.
std::vector<Json> OneForEach(const std::vector<Json>& records) {
    std::vector<Json> out;
    std::map<std::string, size_t> at;
    for (const Json& record : records) {
        const std::string address = AddressKey(record);
        if (!address.empty()) {
            if (const auto [it, first] = at.emplace(address, out.size()); !first) {
                out[it->second] = Joined(out[it->second], record);
                continue;
            }
        }
        out.push_back(record);
    }
    return out;
}

// `name`, or with the address added if it is taken.
std::string FreeName(const std::string& name, const std::string& address, int port, const std::set<std::string>& taken) {
    if (!taken.count(name)) return name;
    const std::string at = address.substr(0, 60) + ":" + std::to_string(port);
    const std::string base = address.empty() ? name : name.size() + at.size() < 90 ? name + " (" + at + ")" : at;
    std::string free = base;
    for (int n = 2; taken.count(free); ++n) free = base + " " + std::to_string(n);
    return free;
}

std::string AddressProblem(const std::string& address) {
    // Checked here too, as names come from the network. The plugins check the rest when they read it.
    if (address.empty() || address.size() > 255 || address[0] == '-' || std::any_of(address.begin(), address.end(), [](unsigned char c) {
            return !std::isalnum(c) && std::string(".-_:%").find(static_cast<char>(c)) == std::string::npos;
        }))
        return "The address must be a host name or IP address, without spaces or other punctuation.";
    return {};
}
std::string NameProblem(const std::string& name) {
    if (name.empty() || name.size() > 100 || std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; }))
        return "The name is empty, too long, or has characters that can't be used.";
    return {};
}

constexpr char kNotAList[] = "\"hostLookup\" in settings.json should be a list: correct it first.";
bool CanWrite(const Json& settings) { return settings[kHostLookupKey].isNull() || settings[kHostLookupKey].isArray(); }

// SSH tunnels are saved with the name of the host they go through.
bool HasTunnel(const Json& settings, const std::string& sshName) {
    const std::vector<Json> tunnels = Items(settings["tunnels"]);
    return std::any_of(tunnels.begin(), tunnels.end(), [&](const Json& t) { return t["host"].asString() == sshName; });
}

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

Json WithChanges(Json settings, const SettingsChanges& changes) {
    for (const auto& [key, value] : changes) settings.set(key, value);
    return settings;
}

Json HostsFor(const Json& settings, const std::string& plugin, bool hiddenToo) {
    const PluginHosts* p = Find(plugin);
    if (!p) return {};
    std::vector<Json> hosts;
    for (const Json& record : Items(settings[kHostLookupKey]))
        if (hiddenToo || !Hidden(record, plugin))
            for (const Json& part : Parts(record, plugin)) hosts.push_back(AsPluginHost(*p, record, part));
    if (hosts.empty()) return OwnList(settings, *p);  // as it is, even if it isn't a list: the plugin says so
    std::vector<Json> all = Items(OwnList(settings, *p));
    all.insert(all.end(), hosts.begin(), hosts.end());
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

namespace {
void ChangeOwnList(const Json& settings, const PluginHosts& p, const std::vector<Json>& own, SettingsChanges& changes) {
    if (OwnList(settings, p).size() == 0 && own.empty()) return;
    if (IsCloud(p)) Change(settings, p.key, With(settings[p.key].isObject() ? settings[p.key] : Json::MakeObject(), "hosts", List(own), !own.empty()), changes);
    else Change(settings, p.key, List(own), changes);
}
}  // namespace

SettingsChanges HostsInOnePlace(const Json& settings) {
    SettingsChanges changes;
    if (!CanWrite(settings)) return changes;
    std::vector<Json> records;
    for (const PluginHosts& p : kPlugins) {
        const Json& list = OwnList(settings, p);
        std::set<std::string> names;
        std::vector<Json> left;
        for (const Json& host : Items(list)) {
            if (!CanMove(p, host)) {
                left.push_back(host);
            } else if (!IsOldTelnet(p, host)) {
                records.push_back(RecordOf(p, host));
                names.insert(NameOf(host));
            }
        }
        if (std::string(p.plugin) == "telnet")
            for (const Json& host : Items(OwnList(settings, kPlugins[0])))
                if (IsOldTelnet(kPlugins[0], host) && CanMove(p, host) && names.insert(NameOf(host)).second)
                    records.push_back(RecordOf(p, Without(host, "protocol")));
        if (list.isArray()) ChangeOwnList(settings, p, left, changes);
    }
    std::vector<Json> odd;
    for (const Json& record : Items(settings[kHostLookupKey])) (record.isObject() ? records : odd).push_back(record);

    // The plugins skip a second host of the same name, so it gets one of its own.
    std::map<std::string, std::set<std::string>> taken;
    for (Json& record : records) {
        bool renamed = false;
        const Json now = EachPart(record, [&](const PluginHosts& p, Json part) {
            const Json host = AsPluginHost(p, record, part);
            std::set<std::string>& names = taken[p.plugin];
            const std::string name = FreeName(NameOf(host), AddressOf(p, host), PortOf(p, host), names);
            names.insert(name);
            if (name != NameOf(host)) {
                part.set("name", name);
                renamed = true;
            }
            return part;
        });
        if (renamed) record = now;
    }
    records = OneForEach(records);
    records.insert(records.end(), odd.begin(), odd.end());
    if (!records.empty()) Change(settings, kHostLookupKey, List(records), changes);
    return changes;
}

bool HostsSaved(const Json& settings, const std::string& plugin, const Json& hosts, SettingsChanges& changes) {
    const PluginHosts* p = Find(plugin);
    if (!p || !hosts.isArray()) return false;
    const Json shownBefore = HostsFor(settings, plugin);
    if (Same(hosts, shownBefore)) return true;
    if (!CanWrite(settings)) {  // nowhere to put them but where they were
        ChangeOwnList(settings, *p, Items(hosts), changes);
        return true;
    }
    std::set<std::string> known;
    for (const Json& host : Items(shownBefore)) known.insert(NameOf(host));
    Json now = WithChanges(settings, HostsInOnePlace(settings));

    std::vector<Json> records = Items(now[kHostLookupKey]);
    struct Entry {
        size_t record;
        Json part, before;
        bool shown;  // the plugin could have: not one hidden from it, or one that another's name kept out
        const Json* now = nullptr;
    };
    std::vector<Entry> entries;
    for (size_t i = 0; i < records.size(); ++i)
        for (const Json& part : Parts(records[i], plugin)) {
            Json before = AsPluginHost(*p, records[i], part);
            const bool shown = !Hidden(records[i], plugin) && known.count(NameOf(before));
            entries.push_back({i, part, std::move(before), shown});
        }

    std::vector<Json> edited = Items(hosts);
    std::erase_if(edited, [&](const Json& host) { return IsOldTelnet(*p, host); });
    std::vector<bool> taken(edited.size());
    const auto match = [&](auto same) {
        for (Entry& e : entries)
            for (size_t i = 0; e.shown && !e.now && i < edited.size(); ++i)
                if (!taken[i] && same(e.before, edited[i])) {
                    e.now = &edited[i];
                    taken[i] = true;
                }
    };
    match([](const Json& a, const Json& b) { return NameOf(a) == NameOf(b); });
    match([&](const Json& a, const Json& b) { return SamePlace(*p, a, b); });

    std::set<std::string> names;
    for (const Json& record : records) names.insert(NameOf(record));
    std::vector<Json> kept;
    for (size_t i = 0; i < records.size(); ++i) {
        const Json before = records[i];
        Json record = before;
        std::vector<Entry*> mine;
        for (Entry& e : entries)
            if (e.record == i) mine.push_back(&e);
        std::vector<Json> parts, moved;
        for (Entry* e : mine) {
            if (!e->shown) {
                parts.push_back(e->part);
                continue;
            }
            if (!e->now) continue;
            const std::string address = AddressOf(*p, *e->now), name = NameOf(*e->now);
            if (!IsCloud(*p) && !address.empty() && Lower(address) != AddressKey(before)) {
                if (mine.size() > 1) {  // this one is on another computer now; the rest are where they were
                    moved.push_back(RecordOf(*p, *e->now));
                    continue;
                }
                record.set("host", address);
            }
            // Renamed in the only place that has it, the computer is; otherwise only what this plugin calls it.
            if (name != NameOf(record) && name != NameOf(e->before) && PartCount(before) == 1 && names.insert(name).second) record.set("name", name);
            Json part = PartOf(*p, *e->now, name == NameOf(record) ? "" : name);
            for (const char* shared : kShared) {
                const Json value = SharedValue(*e->now, shared);
                if (e->part.has(shared)) part.set(shared, value);  // its own already
                else if (!Same(value, SharedValue(e->before, shared))) record = With(record, shared, value, IsSet(value));
            }
            parts.push_back(std::move(part));
        }
        if (!mine.empty()) record = WithParts(std::move(record), plugin, parts);
        // Gone with its last entry, unless something else is kept about it.
        if (mine.empty() || PartCount(record) > 0 || !PortNames(record).empty()) kept.push_back(std::move(record));
        kept.insert(kept.end(), moved.begin(), moved.end());
    }
    std::vector<Json> own;
    for (size_t i = 0; i < edited.size(); ++i)
        if (!taken[i]) (CanMove(*p, edited[i]) ? kept : own).push_back(CanMove(*p, edited[i]) ? RecordOf(*p, edited[i]) : edited[i]);
    SettingsChanges last;
    ChangeOwnList(now, *p, own, last);
    if (!kept.empty() || !records.empty()) Change(now, kHostLookupKey, List(OneForEach(kept)), last);
    now = WithChanges(std::move(now), last);
    for (size_t i = 0; i < now.objectSize(); ++i) Change(settings, now.keyAt(i), now.valueAt(i), changes);
    return true;
}

HostAdded AddHost(const Json& settings, const std::string& plugin, const Json& host, SettingsChanges& changes,
                  std::string& name, std::string& error) {
    const PluginHosts* p = Find(plugin);
    if (!p || IsCloud(*p)) {
        error = "The " + plugin + " plugin has no hosts that can be added by address.";
        return HostAdded::No;
    }
    const std::string address = AddressOf(*p, host);
    if (error = AddressProblem(address); !error.empty()) return HostAdded::No;
    const int port = PortOf(*p, host);
    if (port < 1 || port > 65535) {
        error = "The port must be between 1 and 65535.";
        return HostAdded::No;
    }
    name = host["name"].asString(address);
    if (error = NameProblem(name); !error.empty()) return HostAdded::No;
    if (!CanWrite(settings)) {
        error = kNotAList;
        return HostAdded::No;
    }
    for (const Json& h : Items(HostsFor(settings, plugin)))
        if (SamePlace(*p, h, host)) {
            name = NameOf(h);
            return HostAdded::Already;
        }

    const Json now = WithChanges(settings, HostsInOnePlace(settings));
    std::vector<Json> records = Items(now[kHostLookupKey]);
    std::set<std::string> taken;  // by the plugin's hosts
    for (const Json& h : Items(HostsFor(now, plugin, true))) taken.insert(NameOf(h));
    const auto there = std::find_if(records.begin(), records.end(), [&](const Json& r) { return AddressKey(r) == Lower(address); });
    Json added = host;
    if (there != records.end()) {
        *there = WithHidden(*there, plugin, false);
        const std::vector<Json> parts = Parts(*there, plugin);
        const auto hidden = std::find_if(parts.begin(), parts.end(), [&](const Json& part) { return SamePlace(*p, AsPluginHost(*p, *there, part), host); });
        if (hidden != parts.end()) {  // it was hidden from the plugin
            name = NameOf(AsPluginHost(*p, *there, *hidden));
        } else {
            if (!taken.count(NameOf(*there)) && !NamedByPort(*there)) name = NameOf(*there);
            name = FreeName(name, address, port, taken);
            added.set("name", name);
            for (const char* shared : kShared) added = With(added, shared, (*there)[shared], there->has(shared));
            Json one = SpelledOut(RecordOf(*p, added));
            one.set("name", NameOf(*there));  // which stays
            *there = Joined(*there, one);
        }
    } else {
        name = FreeName(name, address, port, taken);
        added.set("name", name);
        std::set<std::string> names;
        for (const Json& record : records) names.insert(NameOf(record));
        Json record = RecordOf(*p, added);
        if (const std::string free = FreeName(name, address, port, names); free != name) {
            record = SpelledOut(record);  // the plugin can call it that all the same
            record.set("name", free);
            record = Trimmed(record);
        }
        records.push_back(std::move(record));
    }
    const Json after = WithChanges(now, {{kHostLookupKey, List(records)}});
    for (size_t i = 0; i < after.objectSize(); ++i) Change(settings, after.keyAt(i), after.valueAt(i), changes);
    return HostAdded::Yes;
}

// --- The records

const std::vector<HostType>& HostTypes() {
    static const std::vector<HostType> types = {
        {"unknown", "Not known"}, {"router", "Router"},   {"switch", "Switch"},  {"accessPoint", "Access point"},
        {"server", "Server"},     {"storage", "Storage (NAS)"}, {"computer", "Computer"}, {"phone", "Phone or tablet"},
        {"printer", "Printer"},   {"camera", "Camera"},   {"tv", "TV or media player"}, {"other", "Other device"},
    };
    return types;
}

std::vector<HostRecord> AllHosts(const Json& settings) {
    const Json now = WithChanges(settings, HostsInOnePlace(settings));
    std::vector<HostRecord> out;
    for (const Json& record : Items(now[kHostLookupKey])) {
        if (!record.isObject()) continue;
        HostRecord h;
        h.name = NameOf(record);
        h.host = Bare(record["host"].asString());
        h.timezone = record["timezone"].asString();
        h.type = record["type"].asString();
        h.mac = record["mac"].asString();
        h.production = record["production"].asBool();
        h.portNames = PortNames(record);
        if (!Hidden(record, kMapPlugin)) h.seenBy.insert(kMapPlugin);
        for (const PluginHosts& p : kPlugins)
            for (const Json& part : Parts(record, p.plugin)) {
                const Json host = AsPluginHost(p, record, part);
                if (host["production"].asBool() != h.production) h.productionDiffers = true;
                h.uses.push_back({p.plugin, NameOf(host), IsCloud(p) ? 0 : PortOf(p, host)});
                if (!Hidden(record, p.plugin)) h.seenBy.insert(p.plugin);
            }
        out.push_back(std::move(h));
    }
    return out;
}

bool SaveHost(const Json& settings, const HostRecord* before, const HostRecord* after, SettingsChanges& changes, std::string& error) {
    if (!CanWrite(settings)) {
        error = kNotAList;
        return false;
    }
    Json now = WithChanges(settings, HostsInOnePlace(settings));
    std::vector<Json> records = Items(now[kHostLookupKey]);
    size_t at = records.size();
    for (size_t i = 0; before && i < records.size() && at == records.size(); ++i)
        if (records[i].isObject() && (before->host.empty() ? AddressKey(records[i]).empty() && NameOf(records[i]) == before->name
                                                           : AddressKey(records[i]) == Lower(before->host)))
            at = i;
    if (before && at == records.size()) {
        error = before->name + " has been changed or removed since. Look at the list again.";
        return false;
    }
    const auto sshNames = [](const Json& record) {
        std::vector<std::string> out;
        for (const Json& part : Parts(record, "ssh")) out.push_back(NameOf(AsPluginHost(kPlugins[0], record, part)));
        return out;
    };
    const auto tunnelled = [&](const Json& record) {
        for (const std::string& name : sshNames(record))
            if (HasTunnel(now, name)) return true;
        return false;
    };
    if (!after) {
        if (tunnelled(records[at])) {
            error = "An SSH tunnel goes through " + NameOf(records[at]) + ". Change or remove the tunnel first, in SSH Hosts and Tunnels.";
            return false;
        }
        records.erase(records.begin() + static_cast<std::ptrdiff_t>(at));
    } else {
        if (error = NameProblem(after->name); !error.empty()) return false;
        const std::string address = Bare(after->host);
        const bool onlyCloud = before && std::all_of(before->uses.begin(), before->uses.end(), [](const HostUse& u) { return u.plugin == "cloud"; }) &&
                               std::all_of(after->seenBy.begin(), after->seenBy.end(), [](const std::string& id) { return id == "cloud" || id == kMapPlugin; });
        if (!address.empty() || !onlyCloud)
            if (error = AddressProblem(address); !error.empty()) return false;
        for (size_t i = 0; i < records.size(); ++i) {
            if (i == at || !records[i].isObject()) continue;
            if (!address.empty() && AddressKey(records[i]) == Lower(address)) error = NameOf(records[i]) + " has that address already.";
            else if (NameOf(records[i]) == after->name && (!before || after->name != before->name)) error = "Another host is called " + after->name + " already.";
            if (!error.empty()) return false;
        }
        const Json old = before ? records[at] : Json::MakeObject();
        Json record = old;
        // What each plugin calls the others, so that no two have the same name in it.
        std::map<std::string, std::set<std::string>> taken;
        for (size_t i = 0; i < records.size(); ++i)
            for (const PluginHosts& p : kPlugins)
                for (const Json& part : Parts(records[i], p.plugin))
                    if (i != at || part["name"].isString()) taken[p.plugin].insert(NameOf(AsPluginHost(p, records[i], part)));
        if (NameOf(old) != after->name) {
            record = EachPart(record, [&](const PluginHosts& p, Json part) {
                if (!part["name"].isString() && taken[p.plugin].count(after->name)) part.set("name", NameOf(old));
                return part;
            });
            record.set("name", after->name);
        }
        if (AddressKey(old) != Lower(address)) record = With(record, "host", address, !address.empty());
        const auto share = [&](const char* key, const Json& value) {
            const bool all = std::string(key) == "production" && before && before->productionDiffers && !after->productionDiffers;
            if (before && !all && Same(value, SharedValue(old, key))) return;
            record = With(record, key, value, IsSet(value));
            record = EachPart(record, [&](const PluginHosts&, const Json& part) { return Without(part, key); });  // for all of it
        };
        share("production", after->production);
        share("timezone", after->timezone);
        const std::string type = after->type == "unknown" ? "" : after->type;
        if (old["type"].asString() != type) record = With(record, "type", type, !type.empty());
        if (old["mac"].asString() != after->mac) record = With(record, "mac", after->mac, !after->mac.empty());
        record = WithPortNames(record, after->portNames);
        record = WithHidden(record, kMapPlugin, !after->seenBy.count(kMapPlugin));
        for (const PluginHosts& p : kPlugins) {
            const bool seen = after->seenBy.count(p.plugin) != 0, has = !Parts(record, p.plugin).empty();
            if (seen && !has) {
                if (IsCloud(p)) {
                    error = "Add it in Cloud & VMs first: that needs to know where it runs.";
                    return false;
                }
                Json part = Json::MakeObject();
                if (IsWeb(p)) part.set("url", std::string("https://") + kHostMark + "/");
                if (const std::string name = FreeName(after->name, address, IsWeb(p) ? 443 : p.port, taken[p.plugin]); name != after->name) part.set("name", name);
                record = WithParts(std::move(record), p.plugin, {part});
            }
            if (!seen && has && !Hidden(record, p.plugin) && std::string(p.plugin) == "ssh" && tunnelled(old)) {
                error = "An SSH tunnel goes through " + NameOf(old) + ", so SSH has to see it. Change or remove the tunnel first, in SSH Hosts and Tunnels.";
                return false;
            }
            record = WithHidden(record, p.plugin, has && !seen);
        }
        if (!record["plugins"].isObject()) record.set("plugins", Json::MakeObject());
        // The tunnels through it are saved with its name.
        const std::vector<std::string> from = sshNames(old), to = sshNames(record);
        std::vector<Json> tunnels = Items(now["tunnels"]);
        for (Json& tunnel : tunnels)
            for (size_t i = 0; i < from.size() && i < to.size(); ++i)
                if (from[i] != to[i] && tunnel["host"].asString() == from[i]) {
                    tunnel.set("host", to[i]);
                    break;
                }
        if (!tunnels.empty()) now.set("tunnels", List(tunnels));
        if (before) records[at] = std::move(record);
        else records.push_back(std::move(record));
    }
    now.set(kHostLookupKey, List(records));
    for (size_t i = 0; i < now.objectSize(); ++i) Change(settings, now.keyAt(i), now.valueAt(i), changes);
    return true;
}

SettingsChanges HostDetailsSaved(const Json& settings, const std::vector<std::string>& addresses, const HostRecord& known) {
    SettingsChanges changes;
    if (!CanWrite(settings) || addresses.empty()) return changes;
    Json now = WithChanges(settings, HostsInOnePlace(settings));
    std::vector<Json> records = Items(now[kHostLookupKey]);
    const auto put = [&](Json record, const HostRecord& h) {
        record = WithPortNames(record, h.portNames);
        if (record["type"].asString() != h.type) record = With(record, "type", h.type, !h.type.empty());
        if (record["mac"].asString() != h.mac) record = With(record, "mac", h.mac, !h.mac.empty());
        return record;
    };
    // A device can have a record for its name and one for its address: the first has it all.
    std::set<std::string> at;
    for (const std::string& address : addresses) at.insert(Lower(Bare(address)));
    bool found = false;
    for (Json& record : records) {
        if (AddressKey(record).empty() || !at.count(AddressKey(record))) continue;
        record = put(record, found ? HostRecord{} : known);
        found = true;
    }
    if (!found) {
        if ((known.type.empty() && known.mac.empty() && known.portNames.empty()) || !AddressProblem(Bare(addresses.front())).empty()) return changes;
        std::set<std::string> taken;
        for (const Json& record : records) taken.insert(NameOf(record));
        Json record = Json::MakeObject();
        const std::string address = Bare(addresses.front());
        std::string name = NameProblem(known.name).empty() ? known.name : address;
        if (taken.count(name)) name = FreeName(name + " (" + address + ")", "", 0, taken);
        record.set("name", name);
        record.set("host", address);
        record.set("plugins", Json::MakeObject());
        records.push_back(put(record, known));
    }
    now.set(kHostLookupKey, List(records));
    for (size_t i = 0; i < now.objectSize(); ++i) Change(settings, now.keyAt(i), now.valueAt(i), changes);
    return changes;
}

SettingsChanges MergeHosts(const Json& settings, const Json& from, bool overwrite, HostsMerged& merged) {
    SettingsChanges changes;
    if (!CanWrite(settings)) return changes;
    const Json theirs = WithChanges(from, HostsInOnePlace(from));
    // The order of the keys, and values that are as if they weren't there, don't matter.
    const auto plain = [](const Json& host) {
        std::map<std::string, std::string> out;
        for (size_t i = 0; i < host.objectSize(); ++i) out[host.keyAt(i)] = host.valueAt(i).Dump(0);
        for (const char* shared : kShared) out[shared] = SharedValue(host, shared).Dump(0);
        return out;
    };
    Json now = settings;
    for (const PluginHosts& p : kPlugins) {
        const std::vector<Json> incoming = Items(HostsFor(theirs, p.plugin));
        if (incoming.empty()) continue;
        std::set<std::string> hidden;
        for (const Json& host : Items(HostsFor(now, p.plugin, true))) hidden.insert(Lower(NameOf(host)));
        std::vector<Json> hosts = Items(HostsFor(now, p.plugin));
        std::map<std::string, size_t> at;
        for (size_t i = 0; i < hosts.size(); ++i) at.emplace(Lower(NameOf(hosts[i])), i);
        bool any = false;
        for (Json host : incoming) {
            const std::string name = Lower(NameOf(host));
            const auto it = at.find(name);
            if (it != at.end()) host.set("name", NameOf(hosts[it->second]));  // however it is written here
            if (it == at.end() && !hidden.count(name)) {
                at[name] = hosts.size();
                hosts.push_back(host);
                ++merged.added;
                any = true;
            } else if (it != at.end() && overwrite && plain(hosts[it->second]) != plain(host)) {
                hosts[it->second] = host;
                ++merged.updated;
                any = true;
            } else {
                ++merged.skipped;  // here already, or hidden from the plugin here
            }
        }
        SettingsChanges saved;
        if (any && HostsSaved(now, p.plugin, List(hosts), saved)) now = WithChanges(std::move(now), saved);
    }
    for (const HostRecord& h : AllHosts(theirs)) {
        if (h.host.empty() || (h.type.empty() && h.mac.empty() && h.portNames.empty() && !h.uses.empty())) continue;
        const std::vector<HostRecord> mine = AllHosts(now);
        const auto it = std::find_if(mine.begin(), mine.end(), [&](const HostRecord& m) { return Lower(m.host) == Lower(h.host); });
        SettingsChanges saved;
        if (it == mine.end()) {
            std::string error;
            if (!h.uses.empty() || !SaveHost(now, nullptr, &h, saved, error)) continue;
            ++merged.added;
        } else {
            HostRecord both = *it;
            if (!h.type.empty() && (overwrite || both.type.empty())) both.type = h.type;
            if (!h.mac.empty() && (overwrite || both.mac.empty())) both.mac = h.mac;
            for (const auto& [port, name] : h.portNames)
                if (overwrite || !both.portNames.count(port)) both.portNames[port] = name;
            if (both == *it) continue;
            saved = HostDetailsSaved(now, {it->host}, both);
            ++merged.updated;
        }
        now = WithChanges(std::move(now), saved);
    }
    for (size_t i = 0; i < now.objectSize(); ++i) Change(settings, now.keyAt(i), now.valueAt(i), changes);
    return changes;
}

}  // namespace tn
