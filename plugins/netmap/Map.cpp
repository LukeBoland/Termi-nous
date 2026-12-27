#include "Map.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

#include "Utf.h"

namespace tn::netmap {

namespace {

constexpr double kFarthest = 100000;  // from the middle, in either direction
constexpr size_t kMostPorts = 1000;   // of one device
constexpr size_t kWidestRow = 6;      // of devices with nothing beyond them

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool Contains(const std::vector<std::string>& list, const std::string& what) {
    return std::find(list.begin(), list.end(), what) != list.end();
}

// Whether the user has made it theirs, so that it stays when nothing reports it any more.
bool KeptByHand(const Map& map, const Device& d) {
    if (d.byHand || d.placed || d.hidden || d.nameByHand || d.kindByHand || d.macByHand || d.snmp) return true;
    return std::any_of(map.links.begin(), map.links.end(),
                       [&](const Link& l) { return l.by.empty() && (l.from == d.id || l.to == d.id); });
}

void DropLoose(Map& map) {
    std::set<int> gone;
    for (const Device& d : map.devices)
        if (d.lookup.empty() && d.seen.empty() && !KeptByHand(map, d)) gone.insert(d.id);
    if (gone.empty()) return;
    std::erase_if(map.devices, [&](const Device& d) { return gone.count(d.id) != 0; });
    std::erase_if(map.links, [&](const Link& l) { return gone.count(l.from) || gone.count(l.to); });
    std::erase_if(map.cut, [&](const auto& c) { return gone.count(c.first) || gone.count(c.second); });
}

void Uncut(Map& map, int a, int b) {
    std::erase_if(map.cut, [&](const auto& c) {
        return (c.first == a && c.second == b) || (c.first == b && c.second == a);
    });
}

struct MediumName {
    Medium medium;
    const char* id;
    const char* label;
};
constexpr MediumName kMedia[] = {{Medium::Copper, "copper", "Copper"}, {Medium::Fibre, "fibre", "Fibre"}, {Medium::Wireless, "wireless", "Wireless"}};

// The same connection seen from its other end.
Link Turned(Link l) {
    std::swap(l.from, l.to);
    std::swap(l.port, l.farPort);
    return l;
}

// Adds what `more` knows and `have` doesn't.
void Fill(Link& have, const Link& more) {
    const Link same = have.from == more.from ? more : Turned(more);
    if (have.port.empty()) have.port = same.port;
    if (have.farPort.empty()) have.farPort = same.farPort;
    if (have.medium == Medium::Unknown) have.medium = same.medium;
    if (!have.speed) have.speed = same.speed;
}

int Rank(Kind kind) {
    switch (kind) {
        case Kind::Router: return 0;
        case Kind::Switch: return 1;
        case Kind::AccessPoint: return 2;
        default: return 3;
    }
}

}  // namespace

const std::vector<KindName>& Kinds() {
    static const std::vector<KindName> kinds = {
        {Kind::Unknown, "unknown", "Not known"},   {Kind::Router, "router", "Router"},
        {Kind::Switch, "switch", "Switch"},        {Kind::AccessPoint, "accessPoint", "Access point"},
        {Kind::Server, "server", "Server"},        {Kind::Storage, "storage", "Storage (NAS)"},
        {Kind::Computer, "computer", "Computer"},  {Kind::Phone, "phone", "Phone or tablet"},
        {Kind::Printer, "printer", "Printer"},     {Kind::Camera, "camera", "Camera"},
        {Kind::Tv, "tv", "TV or media player"},    {Kind::Other, "other", "Other device"},
    };
    return kinds;
}

const char* KindLabel(Kind kind) {
    for (const KindName& k : Kinds())
        if (k.kind == kind) return k.label;
    return "Not known";
}

Kind KindFromId(const std::string& id) {
    for (const KindName& k : Kinds())
        if (id == k.id) return k.kind;
    return Kind::Unknown;
}

Kind KindFromText(const std::string& text) {
    // Words, or beginnings of words ("eap*"), with the more telling ones first: "HP LaserJet, Linux 4.1" is a printer.
    struct Word {
        const char* text;
        Kind kind;
    };
    static const Word words[] = {
        {"printer", Kind::Printer},     {"laserjet*", Kind::Printer},   {"officejet*", Kind::Printer},
        {"deskjet*", Kind::Printer},    {"jetdirect*", Kind::Printer},  {"ecotank*", Kind::Printer},
        {"camera*", Kind::Camera},      {"webcam*", Kind::Camera},      {"ipcam*", Kind::Camera},
        {"hikvision", Kind::Camera},    {"access point", Kind::AccessPoint}, {"eap*", Kind::AccessPoint},
        {"uap*", Kind::AccessPoint},    {"synology", Kind::Storage},    {"diskstation", Kind::Storage},
        {"qnap", Kind::Storage},        {"truenas", Kind::Storage},     {"freenas", Kind::Storage},
        {"nas", Kind::Storage},         {"iphone*", Kind::Phone},       {"ipad*", Kind::Phone},
        {"android*", Kind::Phone},      {"smartphone", Kind::Phone},    {"phone", Kind::Phone},
        {"tablet", Kind::Phone},        {"chromecast*", Kind::Tv},      {"roku*", Kind::Tv},
        {"tv", Kind::Tv},               {"television", Kind::Tv},       {"udm*", Kind::Router},
        {"ucg*", Kind::Router},         {"usg*", Kind::Router},         {"uxg*", Kind::Router},
        {"router*", Kind::Router},      {"gateway*", Kind::Router},     {"firewall*", Kind::Router},
        {"edgeos", Kind::Router},       {"pfsense*", Kind::Router},     {"opnsense*", Kind::Router},
        {"openwrt*", Kind::Router},     {"fortigate*", Kind::Router},   {"switch*", Kind::Switch},
        {"jetstream*", Kind::Switch},   {"procurve*", Kind::Switch},    {"catalyst*", Kind::Switch},
        {"edgeswitch*", Kind::Switch},  {"windows server", Kind::Server}, {"esxi", Kind::Server},
        {"proxmox*", Kind::Server},     {"server", Kind::Server},       {"macbook*", Kind::Computer},
        {"imac*", Kind::Computer},      {"laptop*", Kind::Computer},    {"desktop*", Kind::Computer},
        {"notebook*", Kind::Computer},  {"computer", Kind::Computer},   {"pc", Kind::Computer},
        {"windows", Kind::Computer},    {"linux", Kind::Server},
    };
    std::string spaced = " ";
    for (const char c : Lower(text)) spaced.push_back(std::isalnum(static_cast<unsigned char>(c)) ? c : ' ');
    spaced.push_back(' ');
    for (const Word& w : words) {
        std::string find = std::string(" ") + w.text;
        if (find.back() == '*') find.pop_back();
        else find.push_back(' ');
        if (spaced.find(find) != std::string::npos) return w.kind;
    }
    return Kind::Unknown;
}

std::string CleanText(const std::string& text, size_t most) {
    const std::wstring in = Utf8ToWide(text.substr(0, 4096));
    const auto high = [](wchar_t c) { return c >= 0xD800 && c <= 0xDBFF; };
    const auto low = [](wchar_t c) { return c >= 0xDC00 && c <= 0xDFFF; };
    std::wstring out;
    bool space = false;
    for (size_t i = 0; i < in.size(); ++i) {
        const wchar_t c = in[i];
        if ((high(c) && !(i + 1 < in.size() && low(in[i + 1]))) || (low(c) && !(i > 0 && high(in[i - 1])))) continue;  // half a character
        // Marks that turn the direction of the text round could make a name read as another one.
        const bool direction = (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F);
        if (c <= L' ' || (c >= 0x7F && c < 0xA0) || direction || c == 0x2028 || c == 0x2029) {
            space = true;
            continue;
        }
        if (space && !out.empty()) out.push_back(L' ');
        space = false;
        out.push_back(c);
    }
    if (out.size() > most) {
        out.resize(most);
        if (high(out.back())) out.pop_back();
        out.push_back(0x2026);
    }
    return WideToUtf8(out);
}

std::string MacFromBytes(const std::string& bytes) {
    static const char hex[] = "0123456789abcdef";
    if (bytes.size() != 6 || bytes == std::string(6, '\0') || (static_cast<unsigned char>(bytes[0]) & 1)) return {};
    std::string out;
    for (const char c : bytes) {
        if (!out.empty()) out.push_back(':');
        out.push_back(hex[static_cast<unsigned char>(c) >> 4]);
        out.push_back(hex[static_cast<unsigned char>(c) & 15]);
    }
    return out;
}

std::string CleanMac(const std::string& text) {
    std::string bytes;
    int digits = 0, value = 0;
    if (text.size() > 40) return {};
    for (const char c : text) {
        if (c == ':' || c == '-' || c == '.' || c == ' ') continue;
        if (!std::isxdigit(static_cast<unsigned char>(c))) return {};
        value = value * 16 + (std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : (c | 32) - 'a' + 10);
        if (++digits % 2 == 0) {
            bytes.push_back(static_cast<char>(value));
            value = 0;
        }
    }
    return digits == 12 ? MacFromBytes(bytes) : std::string();
}

const char* MediumLabel(Medium medium) {
    for (const MediumName& m : kMedia)
        if (m.medium == medium) return m.label;
    return "Not known";
}

int SpeedClass(int mbps) {
    return mbps <= 0 ? 0 : mbps < 1000 ? 1 : mbps < 2500 ? 2 : mbps < 10000 ? 3 : mbps < 25000 ? 4 : 5;
}

const char* SpeedClassLabel(int speedClass) {
    static const char* const labels[kSpeedClasses] = {"Not known", "Below 1 Gbps", "1 Gbps", "2.5 to 5 Gbps", "10 Gbps", "25 Gbps or more"};
    return labels[speedClass > 0 && speedClass < kSpeedClasses ? speedClass : 0];
}

std::string SpeedText(int mbps) {
    if (mbps <= 0) return {};
    if (mbps < 1000) return std::to_string(mbps) + " Mbps";
    const int tenths = mbps % 1000 / 100;
    return std::to_string(mbps / 1000) + (tenths ? "." + std::to_string(tenths) : "") + " Gbps";
}

std::string CleanPort(const std::string& text) {
    const std::string port = CleanText(text, 40);
    const bool digits = !port.empty() && std::all_of(port.begin(), port.end(), [](unsigned char c) { return std::isdigit(c); });
    return digits ? "port " + port : port;
}

std::string ShortPort(const std::string& port) {
    static const std::pair<const char*, const char*> shorter[] = {
        {"port ", ""}, {"port", ""}, {"hundredgigabitethernet", "Hu"}, {"twentyfivegigabitethernet", "Twe"}, {"twentyfivegige", "Twe"},
        {"tengigabitethernet", "Te"}, {"gigabitethernet", "Gi"}, {"fastethernet", "Fa"}, {"ethernet", "Eth"},
    };
    const std::string lower = Lower(port);
    for (const auto& [text, to] : shorter) {
        const size_t size = std::string(text).size();
        // Only before its number: "Portal" stays as it is.
        if (lower.rfind(text, 0) == 0 && size < port.size() && std::isdigit(static_cast<unsigned char>(port[size]))) return to + port.substr(size);
    }
    return port;
}

std::string SnmpSource(int id) { return "snmp:" + std::to_string(id); }

std::string Device::Name() const {
    if (!lookup.empty()) return lookup;
    if (!name.empty()) return name;
    if (!host.empty()) return host;
    if (!mac.empty()) return mac;
    return "Device " + std::to_string(id);
}

Device* Map::Find(int id) {
    for (Device& d : devices)
        if (d.id == id) return &d;
    return nullptr;
}
const Device* Map::Find(int id) const { return const_cast<Map*>(this)->Find(id); }

int Map::NewId() const {
    int most = 0;
    for (const Device& d : devices) most = std::max(most, d.id);
    return most + 1;
}

bool Map::IsCut(int a, int b) const {
    return std::any_of(cut.begin(), cut.end(), [&](const auto& c) {
        return (c.first == a && c.second == b) || (c.first == b && c.second == a);
    });
}

std::vector<Link> Map::Shown() const {
    std::set<int> shown;
    for (const Device& d : devices)
        if (!d.hidden) shown.insert(d.id);
    std::set<std::pair<int, int>> cuts;
    for (const auto& c : cut) cuts.insert(std::minmax(c.first, c.second));
    std::vector<Link> out;
    std::map<std::pair<int, int>, size_t> at;
    for (const Link& l : links) {
        const std::pair<int, int> pair = std::minmax(l.from, l.to);
        if (!shown.count(l.from) || !shown.count(l.to) || cuts.count(pair)) continue;
        const auto [it, added] = at.emplace(pair, out.size());
        if (added) {
            out.push_back(l);
            continue;
        }
        // One made by hand goes on saying so, with what the sources know besides.
        Link& have = out[it->second];
        if (l.by.empty() && !have.by.empty()) {
            const Link reported = have;
            have = l;
            Fill(have, reported);
        } else {
            Fill(have, l);
        }
    }
    return out;
}

Link Map::Between(int a, int b, bool byHand) const {
    Link out;
    out.from = a;
    out.to = b;
    for (const Link& l : links)
        if (l.by.empty() == byHand && l.Joins(a, b)) Fill(out, l);
    return out;
}

// --- Saving

Map MapFromJson(const Json& saved, std::vector<std::string>* warnings) {
    Map map;
    const auto warn = [&](const std::string& text) {
        if (warnings) warnings->push_back("networkMap: " + text);
    };
    const Json& devices = saved["devices"];
    std::set<int> ids;
    for (size_t i = 0; devices.isArray() && i < devices.size(); ++i) {
        const Json& j = devices.at(i);
        const double id = j["id"].asNumber();
        if (!(id >= 1 && id <= 1e9) || id != std::floor(id) || !ids.insert(static_cast<int>(id)).second) {
            warn("device " + std::to_string(i + 1) + " needs an \"id\" of its own (a whole number from 1), and was left out");
            continue;
        }
        if (map.devices.size() >= kMostDevices) {
            warn("only the first " + std::to_string(kMostDevices) + " devices are used");
            break;
        }
        Device d;
        d.id = static_cast<int>(id);
        d.lookup = j["lookup"].asString();
        d.name = CleanText(j["name"].asString());
        d.host = CleanText(j["host"].asString(), 253);
        d.mac = CleanMac(j["mac"].asString());
        d.details = CleanText(j["details"].asString(), 200);
        const std::string kind = j["kind"].asString();
        d.kind = KindFromId(kind);
        if (!kind.empty() && d.kind == Kind::Unknown && kind != "unknown")
            warn("\"" + CleanText(kind, 40) + "\" isn't a kind of device");
        d.byHand = j["byHand"].asBool();
        d.nameByHand = j["nameByHand"].asBool();
        d.macByHand = j["macByHand"].asBool();
        d.kindByHand = j["kindByHand"].asBool();
        const double x = j["x"].asNumber(NAN), y = j["y"].asNumber(NAN);
        if (std::abs(x) <= kFarthest && std::abs(y) <= kFarthest) {  // false for a NAN
            d.x = x;
            d.y = y;
            d.positioned = true;
            d.placed = j["placed"].asBool();
        }
        d.hidden = j["hidden"].asBool();
        d.snmp = j["snmp"].asBool();
        const Json& seen = j["seen"];
        for (size_t s = 0; seen.isArray() && s < seen.size() && s < 100; ++s)
            if (const std::string source = seen.at(s).asString(); !source.empty() && !Contains(d.seen, source))
                d.seen.push_back(source);
        if (const double at = j["portsAt"].asNumber(); at >= 1 && at <= 1e11) {  // false for a NAN
            d.portsAt = std::floor(at);
            d.portsOf = d.host;
            const Json& ports = j["ports"];
            for (size_t p = 0; ports.isArray() && p < ports.size() && d.ports.size() < kMostPorts; ++p) {
                const Json& one = ports.at(p);
                const double port = one.isObject() ? one["port"].asNumber() : one.asNumber();
                if (!(port >= 1 && port <= 65535)) continue;
                const std::string web = one["web"].asString();
                d.ports.push_back({static_cast<int>(port), web == "http"    ? scan::Web::Http
                                                           : web == "https" ? scan::Web::Https
                                                           : web == "no"    ? scan::Web::No
                                                                            : scan::Web::NotAsked});
            }
        }
        map.devices.push_back(std::move(d));
    }
    const auto pair = [&](const Json& j, int& a, int& b) {
        const double from = j["from"].asNumber(), to = j["to"].asNumber();
        if (!(from >= 1 && from <= 1e9 && to >= 1 && to <= 1e9)) return false;
        a = static_cast<int>(from);
        b = static_cast<int>(to);
        return a != b && ids.count(a) && ids.count(b) && map.Find(a) && map.Find(b);
    };
    const Json& links = saved["links"];
    size_t lost = 0;
    for (size_t i = 0; links.isArray() && i < links.size() && map.links.size() < kMostLinks; ++i) {
        Link l;
        if (!pair(links.at(i), l.from, l.to)) {
            ++lost;
            continue;
        }
        const Json& j = links.at(i);
        l.port = CleanPort(j["port"].asString());
        l.farPort = CleanPort(j["farPort"].asString());
        const std::string type = j["type"].asString();
        for (const MediumName& m : kMedia)
            if (type == m.id) l.medium = m.medium;
        if (!type.empty() && l.medium == Medium::Unknown) warn("\"" + CleanText(type, 40) + "\" isn't a type of connection");
        if (const double speed = j["speed"].asNumber(); speed >= 1 && speed <= kFastest) l.speed = static_cast<int>(speed);
        l.by = links.at(i)["by"].asString();
        map.links.push_back(std::move(l));
    }
    if (lost) warn(std::to_string(lost) + " connection(s) name a device that isn't there, and were left out");
    const Json& cut = saved["cut"];
    for (size_t i = 0; cut.isArray() && i < cut.size() && map.cut.size() < kMostLinks; ++i) {
        int a = 0, b = 0;
        if (pair(cut.at(i), a, b)) map.cut.emplace_back(a, b);
    }
    return map;
}

void MapToJson(const Map& map, Json& out) {
    Json devices = Json::MakeArray();
    for (const Device& d : map.devices) {
        Json j = Json::MakeObject();
        const auto text = [&](const char* key, const std::string& value) {
            if (!value.empty()) j.set(key, value);
        };
        const auto flag = [&](const char* key, bool value) {
            if (value) j.set(key, true);
        };
        j.set("id", d.id);
        text("lookup", d.lookup);
        text("name", d.name);
        text("host", d.host);
        text("mac", d.mac);
        text("details", d.details);
        if (d.kind != Kind::Unknown || d.kindByHand)
            for (const KindName& k : Kinds())
                if (k.kind == d.kind) j.set("kind", k.id);
        flag("byHand", d.byHand);
        flag("nameByHand", d.nameByHand);
        flag("macByHand", d.macByHand);
        flag("kindByHand", d.kindByHand);
        if (d.positioned) {
            j.set("x", std::round(d.x));
            j.set("y", std::round(d.y));
        }
        flag("placed", d.placed);
        flag("hidden", d.hidden);
        flag("snmp", d.snmp);
        if (!d.seen.empty()) {
            Json seen = Json::MakeArray();
            for (const std::string& s : d.seen) seen.push(s);
            j.set("seen", std::move(seen));
        }
        if (d.portsAt > 0 && d.portsOf == d.host) {
            Json ports = Json::MakeArray();
            for (const scan::OpenPort& p : d.ports) {
                if (p.web == scan::Web::NotAsked) {
                    ports.push(p.port);
                    continue;
                }
                Json one = Json::MakeObject();
                one.set("port", p.port);
                one.set("web", p.web == scan::Web::Http ? "http" : p.web == scan::Web::Https ? "https" : "no");
                ports.push(std::move(one));
            }
            j.set("ports", std::move(ports));
            j.set("portsAt", d.portsAt);
        }
        devices.push(std::move(j));
    }
    Json links = Json::MakeArray();
    for (const Link& l : map.links) {
        Json j = Json::MakeObject();
        j.set("from", l.from);
        j.set("to", l.to);
        if (!l.port.empty()) j.set("port", l.port);
        if (!l.farPort.empty()) j.set("farPort", l.farPort);
        for (const MediumName& m : kMedia)
            if (m.medium == l.medium) j.set("type", m.id);
        if (l.speed) j.set("speed", l.speed);
        if (!l.by.empty()) j.set("by", l.by);
        links.push(std::move(j));
    }
    Json cut = Json::MakeArray();
    for (const auto& c : map.cut) {
        Json j = Json::MakeObject();
        j.set("from", c.first);
        j.set("to", c.second);
        cut.push(std::move(j));
    }
    out.set("devices", std::move(devices));
    out.set("links", std::move(links));
    out.set("cut", std::move(cut));
}

// --- The lookup list

std::vector<LookupHost> LookupHosts(const Json& hostLookup) {
    std::vector<LookupHost> out;
    for (size_t i = 0; hostLookup.isArray() && i < hostLookup.size() && out.size() < kMostDevices; ++i) {
        LookupHost h{hostLookup.at(i)["name"].asString(), hostLookup.at(i)["host"].asString()};
        if (h.name.empty()) h.name = h.host;
        const bool taken = std::any_of(out.begin(), out.end(), [&](const LookupHost& o) { return o.name == h.name; });
        if (!h.name.empty() && !taken) out.push_back(std::move(h));
    }
    return out;
}

bool SyncLookup(Map& map, const std::vector<LookupHost>& hosts) {
    const Map before = map;
    std::set<std::string> names;
    for (const LookupHost& h : hosts) names.insert(h.name);
    std::set<int> used;
    std::vector<const LookupHost*> left;
    for (const LookupHost& h : hosts) {
        const auto it = std::find_if(map.devices.begin(), map.devices.end(),
                                     [&](const Device& d) { return d.lookup == h.name && !used.count(d.id); });
        if (it == map.devices.end()) {
            left.push_back(&h);
            continue;
        }
        it->host = h.host;
        used.insert(it->id);
    }
    for (const LookupHost* h : left) {
        // Renamed in the list, or on the map already as a device that was found or added.
        const auto it = std::find_if(map.devices.begin(), map.devices.end(), [&](const Device& d) {
            return !used.count(d.id) && !h->host.empty() && Lower(d.host) == Lower(h->host) &&
                   (d.lookup.empty() || !names.count(d.lookup));
        });
        if (it != map.devices.end()) {
            it->lookup = h->name;
            used.insert(it->id);
        } else if (map.devices.size() < kMostDevices) {
            Device d;
            d.id = map.NewId();
            d.lookup = h->name;
            d.host = h->host;
            used.insert(d.id);
            map.devices.push_back(std::move(d));
        }
    }
    std::set<int> gone;
    for (Device& d : map.devices) {
        if (d.lookup.empty() || used.count(d.id)) continue;
        // Taken out of the list: it goes, unless it was added to the map by hand too, or something else reports it.
        const std::string itself = SnmpSource(d.id);
        if (d.byHand || std::any_of(d.seen.begin(), d.seen.end(), [&](const std::string& s) { return s != itself; })) {
            if (d.name.empty()) d.name = d.lookup;
            d.lookup.clear();
        } else {
            gone.insert(d.id);
        }
    }
    std::erase_if(map.devices, [&](const Device& d) { return gone.count(d.id) != 0; });
    std::erase_if(map.links, [&](const Link& l) { return gone.count(l.from) || gone.count(l.to); });
    std::erase_if(map.cut, [&](const auto& c) { return gone.count(c.first) || gone.count(c.second); });
    return !(map == before);
}

// --- What the sources report

void Absorb(Map& map, int kept, int gone) {
    Device* a = map.Find(kept);
    Device* b = map.Find(gone);
    if (!a || !b || a == b) return;
    if (a->mac.empty()) a->mac = b->mac;
    if (a->host.empty()) a->host = b->host;
    if (b->portsAt > a->portsAt && b->portsOf == a->host) {
        a->ports = b->ports;
        a->portsAt = b->portsAt;
        a->portsOf = b->portsOf;
    }
    if (a->details.empty()) a->details = b->details;
    if (!a->kindByHand && (b->kindByHand || a->kind == Kind::Unknown)) {
        a->kind = b->kind;
        a->kindByHand = b->kindByHand;
    }
    if (!a->placed && b->placed) {
        a->x = b->x;
        a->y = b->y;
        a->positioned = a->placed = true;
    }
    a->snmp = a->snmp || b->snmp;
    for (const std::string& s : b->seen)
        if (!Contains(a->seen, s)) a->seen.push_back(s);
    for (Link& l : map.links) {
        if (l.from == gone) l.from = kept;
        if (l.to == gone) l.to = kept;
    }
    for (auto& c : map.cut) {
        if (c.first == gone) c.first = kept;
        if (c.second == gone) c.second = kept;
    }
    std::erase_if(map.links, [](const Link& l) { return l.from == l.to; });
    std::erase_if(map.cut, [](const auto& c) { return c.first == c.second; });
    std::erase_if(map.devices, [&](const Device& d) { return d.id == gone; });
}

void Apply(Map& map, const Report& report, const std::map<std::string, std::string>& addresses, bool addClients) {
    std::set<int> before;  // what this source reported last time
    for (Device& d : map.devices)
        if (std::erase(d.seen, report.source)) before.insert(d.id);
    std::erase_if(map.links, [&](const Link& l) { return l.by == report.source; });

    const auto addressOf = [&](const Device& d) {
        const auto it = addresses.find(d.host);
        return Lower(it == addresses.end() ? d.host : it->second);
    };
    std::map<std::string, int> byMac, byAddress;
    for (const Device& d : map.devices) {
        if (!d.mac.empty()) byMac.emplace(d.mac, d.id);
        const std::string address = addressOf(d);
        if (address.empty()) continue;
        const auto [it, added] = byAddress.emplace(address, d.id);
        // Of two at an address, the one from the lookup list.
        if (!added && !d.lookup.empty() && map.Find(it->second)->lookup.empty()) it->second = d.id;
    }

    std::vector<int> ids(report.devices.size(), 0);
    std::set<int> used;
    int next = map.NewId();
    for (size_t i = 0; i < report.devices.size(); ++i) {
        const Seen& s = report.devices[i];
        const std::string address = Lower(s.address);
        const auto find = [&](const std::map<std::string, int>& in, const std::string& key) {
            const auto it = key.empty() ? in.end() : in.find(key);
            return it == in.end() || !map.Find(it->second) ? 0 : it->second;
        };
        const int macId = find(byMac, s.mac);
        int addressId = find(byAddress, address);
        if (addressId && addressId != macId) {
            const Device& d = *map.Find(addressId);
            // The address has passed to another device, if this source knew it under another MAC address.
            if (used.count(addressId) ||
                (!s.mac.empty() && !d.mac.empty() && d.mac != s.mac && d.lookup.empty() && before.count(addressId)))
                addressId = 0;
        }
        int id = i == 0 && report.self && map.Find(report.self) ? report.self : macId ? macId : addressId;
        // Known by its MAC address so far, and now seen to be the device asked, or a host of the list.
        const int really = report.self && id == report.self ? id : addressId && !map.Find(addressId)->lookup.empty() ? addressId : 0;
        if (macId && really && macId != really && map.Find(macId)->lookup.empty() && !used.count(macId)) {
            Absorb(map, really, macId);
            for (auto* known : {&byMac, &byAddress})
                for (auto& [key, at] : *known)
                    if (at == macId) at = really;
            id = really;
        }
        if (!id) {
            if ((s.client && !addClients) || map.devices.size() >= kMostDevices) continue;
            Device d;
            d.id = id = next++;
            map.devices.push_back(std::move(d));
        }
        Device& d = *map.Find(id);
        ids[i] = id;
        used.insert(id);
        if (!Contains(d.seen, report.source)) d.seen.push_back(report.source);
        if (!d.nameByHand && d.lookup.empty() && !s.name.empty()) d.name = s.name;
        if (d.lookup.empty() && !d.byHand && !s.address.empty()) d.host = s.address;
        if (!d.macByHand && !s.mac.empty()) d.mac = s.mac;
        if (!s.details.empty()) d.details = s.details;
        if (!d.kindByHand && s.kind != Kind::Unknown) d.kind = s.kind;
        if (!d.mac.empty()) byMac.emplace(d.mac, id);
        if (!address.empty()) byAddress.emplace(address, id);
    }
    std::set<std::pair<int, int>> joined;
    for (const SeenLink& l : report.links) {
        if (l.from >= ids.size() || l.to >= ids.size() || map.links.size() >= kMostLinks) continue;
        const int from = ids[l.from], to = ids[l.to];
        if (!from || !to || from == to || !joined.insert(std::minmax(from, to)).second) continue;
        map.links.push_back({from, to, l.port, l.farPort, l.medium, l.speed, report.source});
    }
    DropLoose(map);
}

bool StillLoose(const Map& map, const Report& report) {
    const auto idOf = [&](const Seen& s) {
        const auto it = std::find_if(map.devices.begin(), map.devices.end(), [&](const Device& d) { return !s.mac.empty() && d.mac == s.mac; });
        return it == map.devices.end() ? 0 : it->id;
    };
    std::set<int> own, joined;
    for (const Seen& s : report.devices)
        if (!s.client) own.insert(idOf(s));
    for (const Link& l : map.Shown())
        if (own.count(l.from) && own.count(l.to)) joined.insert({l.from, l.to});
    return std::any_of(report.loose.begin(), report.loose.end(),
                       [&](size_t i) { return i < report.devices.size() && !joined.count(idOf(report.devices[i])); });
}

void ApplyPorts(Map& map, const Report& report) {
    if (!map.Find(report.self)) return;
    std::map<std::string, const SeenPort*> at;
    for (const SeenPort& p : report.ports) at.emplace(p.mac, &p);
    std::map<int, bool> joined;  // the devices connected to it, and whether it says so itself
    for (const Link& l : map.links)
        if (l.from == report.self || l.to == report.self) joined[l.from == report.self ? l.to : l.from] |= l.by == report.source;
    for (const auto& [id, said] : joined) {
        const Device* d = map.Find(id);
        const auto it = said || !d || d->mac.empty() ? at.end() : at.find(d->mac);
        if (it == at.end() || map.links.size() >= kMostLinks) continue;
        const SeenPort& p = *it->second;
        map.links.push_back({report.self, id, p.port, "", p.medium, p.speed, report.source});
    }
}

void ForgetSource(Map& map, const std::string& source) {
    for (Device& d : map.devices) std::erase(d.seen, source);
    std::erase_if(map.links, [&](const Link& l) { return l.by == source; });
    DropLoose(map);
}

void ForgetSourcesBut(Map& map, const std::vector<std::string>& sources) {
    std::set<std::string> gone;
    for (const Device& d : map.devices) gone.insert(d.seen.begin(), d.seen.end());
    for (const Link& l : map.links)
        if (!l.by.empty()) gone.insert(l.by);
    for (const std::string& s : sources) gone.erase(s);
    for (const std::string& s : gone) ForgetSource(map, s);
}

// --- By hand

void Connect(Map& map, int a, int b) {
    if (a == b || !map.Find(a) || !map.Find(b)) return;
    Uncut(map, a, b);
    const bool have = std::any_of(map.links.begin(), map.links.end(),
                                  [&](const Link& l) { return l.by.empty() && l.Joins(a, b); });
    if (!have && map.links.size() < kMostLinks) map.links.push_back({a, b, "", "", Medium::Unknown, 0, ""});
}

void Disconnect(Map& map, int a, int b) {
    std::erase_if(map.links, [&](const Link& l) { return l.by.empty() && l.Joins(a, b); });
    const bool reported = std::any_of(map.links.begin(), map.links.end(), [&](const Link& l) { return l.Joins(a, b); });
    if (reported && !map.IsCut(a, b)) map.cut.emplace_back(a, b);
}

void SetConnection(Map& map, const Link& link) {
    if (link.from == link.to || !map.Find(link.from) || !map.Find(link.to)) return;
    const auto it = std::find_if(map.links.begin(), map.links.end(), [&](const Link& l) { return l.by.empty() && l.Joins(link.from, link.to); });
    const bool any = !link.port.empty() || !link.farPort.empty() || link.medium != Medium::Unknown || link.speed;
    Link mine = link;
    mine.by.clear();
    if (it != map.links.end()) *it = mine;
    else if (any && map.links.size() < kMostLinks) map.links.push_back(mine);
}

void Remove(Map& map, int id) {
    Device* d = map.Find(id);
    if (!d) return;
    if (!d->lookup.empty() || !d->seen.empty()) {
        d->hidden = true;
        return;
    }
    std::erase_if(map.devices, [&](const Device& o) { return o.id == id; });
    std::erase_if(map.links, [&](const Link& l) { return l.from == id || l.to == id; });
    std::erase_if(map.cut, [&](const auto& c) { return c.first == id || c.second == id; });
}

// --- Arranging

void Place(Map& map, Arrange which) {
    std::map<int, std::vector<int>> next;
    for (const Link& l : map.Shown()) {
        next[l.from].push_back(l.to);
        next[l.to].push_back(l.from);
    }
    // The devices in the order that trees are begun from: routers, then switches, then those with the most connections.
    std::vector<const Device*> order;
    for (const Device& d : map.devices)
        if (!d.hidden) order.push_back(&d);
    std::stable_sort(order.begin(), order.end(), [&](const Device* a, const Device* b) {
        const size_t na = next.count(a->id) ? next[a->id].size() : 0, nb = next.count(b->id) ? next[b->id].size() : 0;
        if ((na == 0) != (nb == 0)) return na != 0;
        if (Rank(a->kind) != Rank(b->kind)) return Rank(a->kind) < Rank(b->kind);
        return na > nb;
    });

    // Cells, a column and a row each. Breadth first, so that a device hangs from the nearest to the root; then, from
    // the last back, how wide each one's branch is.
    struct Branch {
        std::vector<int> leaves, branches;
        double width = 1;
        int leafColumns = 0, leafRows = 0;
    };
    std::map<int, Branch> tree;
    std::map<int, std::pair<double, double>> cell;
    double left = 0, deepest = 0;
    std::vector<int> alone;
    for (const Device* root : order) {
        if (tree.count(root->id)) continue;
        if (!next.count(root->id)) {
            alone.push_back(root->id);
            continue;
        }
        std::vector<int> queue{root->id};
        std::map<int, std::vector<int>> children;
        tree[root->id];
        for (size_t i = 0; i < queue.size(); ++i)
            for (const int to : next[queue[i]])
                if (tree.emplace(to, Branch{}).second) {
                    children[queue[i]].push_back(to);
                    queue.push_back(to);
                }
        for (size_t i = queue.size(); i-- > 0;) {
            Branch& b = tree[queue[i]];
            double wide = 0;
            for (const int c : children[queue[i]]) {
                if (children[c].empty()) b.leaves.push_back(c);
                else {
                    b.branches.push_back(c);
                    wide += tree[c].width;
                }
            }
            if (!b.leaves.empty()) {
                const size_t columns = b.leaves.size() <= kWidestRow
                                           ? b.leaves.size()
                                           : std::max(kWidestRow, static_cast<size_t>(std::ceil(std::sqrt(b.leaves.size() * 2.0))));
                b.leafColumns = static_cast<int>(columns);
                b.leafRows = static_cast<int>((b.leaves.size() + columns - 1) / columns);
                wide += b.leafColumns;
            }
            b.width = std::max(1.0, wide);
        }
        // From the root down: each branch's left edge and row.
        std::map<int, std::pair<double, double>> edge;
        edge[root->id] = {left, 0};
        for (const int id : queue) {
            if (!edge.count(id)) continue;  // a leaf, placed with its parent
            const auto [x, y] = edge[id];
            const Branch& b = tree[id];
            cell[id] = {x + (b.width - 1) / 2, y};
            double at = x;
            for (const int c : b.branches) {
                edge[c] = {at, y + 1};
                at += tree[c].width;
            }
            for (size_t i = 0; i < b.leaves.size(); ++i)
                cell[b.leaves[i]] = {at + static_cast<double>(i % static_cast<size_t>(b.leafColumns)),
                                     y + 1 + static_cast<double>(i / static_cast<size_t>(b.leafColumns))};
            deepest = std::max(deepest, y + 1 + b.leafRows);
        }
        left += tree[root->id].width + 0.5;
    }
    // Those connected to nothing, in rows underneath.
    const size_t columns = std::max<size_t>(8, static_cast<size_t>(std::ceil(std::sqrt(alone.size() * 2.0))));
    const double top = left > 0 ? deepest + 0.5 : 0;
    for (size_t i = 0; i < alone.size(); ++i)
        cell[alone[i]] = {static_cast<double>(i % columns), top + static_cast<double>(i / columns)};

    if (which == Arrange::All)
        for (Device& d : map.devices) d.placed = false;
    const auto moves = [&](const Device& d) { return !d.hidden && (which == Arrange::Missing ? !d.positioned : !d.placed); };
    // The cells taken by what stays where it is. A device stands across up to four of them.
    std::set<std::pair<int, int>> taken;
    const auto cells = [](double x, double y) {
        const double cx = x / kCellWidth, cy = y / kCellHeight;
        std::vector<std::pair<int, int>> out;
        for (const double a : {std::floor(cx + 0.2), std::ceil(cx - 0.2)})
            for (const double b : {std::floor(cy + 0.2), std::ceil(cy - 0.2)}) out.emplace_back(static_cast<int>(a), static_cast<int>(b));
        return out;
    };
    const auto take = [&](double x, double y) {
        for (const auto& c : cells(x, y)) taken.insert(c);
    };
    const auto isFree = [&](double x, double y) {
        for (const auto& c : cells(x, y))
            if (taken.count(c)) return false;
        return true;
    };
    for (const Device& d : map.devices)
        if (!d.hidden && !moves(d)) take(d.x, d.y);
    const bool obstacles = !taken.empty();
    for (Device& d : map.devices) {
        if (!moves(d)) continue;
        double x = cell[d.id].first * kCellWidth, y = cell[d.id].second * kCellHeight;
        // Next to one placed by hand rather than on it: outward from its own place, a ring of cells at a time.
        for (int ring = 1; obstacles && !isFree(x, y) && ring < 80; ++ring)
            for (int step = 0; step < ring * 8; ++step) {
                const int side = step / (ring * 2), along = step % (ring * 2) - ring;
                const int dx = side == 0 ? along : side == 1 ? ring : side == 2 ? -along : -ring;
                const int dy = side == 0 ? ring : side == 1 ? -along : side == 2 ? -ring : along;
                const double tx = cell[d.id].first * kCellWidth + dx * kCellWidth;
                const double ty = cell[d.id].second * kCellHeight + dy * kCellHeight;
                if (isFree(tx, ty)) {
                    x = tx;
                    y = ty;
                    break;
                }
            }
        d.x = std::clamp(x, -kFarthest, kFarthest);
        d.y = std::clamp(y, -kFarthest, kFarthest);
        d.positioned = true;
        if (obstacles) take(d.x, d.y);
    }
}

}  // namespace tn::netmap
