#include "Map.h"

#include "HostLookup.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <tuple>

#include "HostLookup.h"
#include "Utf.h"

namespace tn::netmap {

namespace {

constexpr double kFarthest = 100000;  // from the middle, in either direction
constexpr size_t kMostPorts = 1000;   // of one device
constexpr size_t kWidestRow = 4;      // of devices with nothing beyond them; more are in columns
// A line is up to 16 wide, and lines beside each other have a gap between them.
constexpr double kSlotPitch = 20;     // between the lines out of a device
constexpr double kLanePitch = 20;     // and where they go across
constexpr double kBeforeLanes = 24;   // to the first of those
// From the middle of a device to the first of them: below what is written under one beside it too.
double FirstLane(double under) {
    return std::max(under + kBeforeLanes, Box().under + 9);
}
constexpr double kBeside = 19;        // nearer than this, two lines down would touch
constexpr double kGutter = 60, kGutterPitch = 20;  // from a device to the lines down beside its column, past its name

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
    if (!have.vlan) have.vlan = same.vlan;
}

// The IP address of a host, if it is known; otherwise what it is called.
std::string AddressOf(const std::map<std::string, std::string>& addresses, const std::string& host) {
    const auto it = addresses.find(host);
    return Lower(it == addresses.end() ? host : it->second);
}

// What one port is called alike by a controller ("port 6") and by the switch ("Port6", "ten-gigabitEthernet 1/0/6").
std::string PortKey(const std::string& port) {
    const std::string text = Lower(port);
    const size_t slash = text.rfind('/'), end = text.find_last_not_of("0123456789");
    const std::string number = end == std::string::npos ? text : text.substr(end + 1);
    if (number.empty()) return text;
    const std::string before = end == std::string::npos ? "" : text.substr(0, end + 1);
    if (before.empty() || before == "port" || before == "port ") return number;
    // The first of a stack only: 2/0/6 is another port.
    const size_t unit = before.find_first_of("0123456789");
    return slash == end && unit != std::string::npos && (before.compare(unit, 2, "1/") == 0 || before.compare(unit, 2, "0/") == 0) ? number : text;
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
    static const std::vector<KindName> kinds = [] {
        std::vector<KindName> out;  // Kind is in the order of the hosts' types
        for (const HostType& t : HostTypes()) out.push_back({static_cast<Kind>(out.size()), t.id, t.label});
        return out;
    }();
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
        if (c == 0xFFFD || (high(c) && !(i + 1 < in.size() && low(in[i + 1]))) || (low(c) && !(i > 0 && high(in[i - 1])))) continue;  // not a character, or half of one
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

std::string VlanText(int vlan) { return !vlan ? "" : vlan == kTrunk ? "several VLANs" : "VLAN " + std::to_string(vlan); }

bool ParseVlan(const std::string& text, int& vlan) {
    const std::string typed = Lower(CleanText(text, 40));
    vlan = 0;
    if (typed.empty()) return true;
    if (typed == "trunk") {
        vlan = kTrunk;
        return true;
    }
    if (typed.size() > 4 || typed.find_first_not_of("0123456789") != std::string::npos) return false;
    const int number = std::stoi(typed);
    if (number < 1 || number > kMostVlan) return false;
    vlan = number;
    return true;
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

int PortNumber(const std::string& port) {
    const std::string key = PortKey(port);
    const bool digits = !key.empty() && key.size() <= 3 && key.find_first_not_of("0123456789") == std::string::npos;
    return digits ? std::stoi(key) : 0;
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
        const Json& aliases = j["aliases"];
        for (size_t a = 0; aliases.isArray() && a < aliases.size() && a < 100; ++a)
            if (const std::string alias = CleanText(aliases.at(a).asString(), 253); !alias.empty() && !Contains(d.aliases, alias))
                d.aliases.push_back(alias);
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
        const Json& names = j["portNames"];
        for (size_t p = 0; names.isArray() && p < names.size() && d.portNames.size() < kMostPorts; ++p) {
            const double port = names.at(p)["port"].asNumber();
            const std::string name = CleanText(names.at(p)["name"].asString());
            if (port >= 1 && port <= 65535 && !name.empty()) d.portNames.emplace(static_cast<int>(port), name);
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
        if (const Json& vlan = j["vlan"]; vlan.isString() ? vlan.asString() == "trunk" : vlan.asNumber() >= 1 && vlan.asNumber() <= kMostVlan)
            l.vlan = vlan.isString() ? kTrunk : static_cast<int>(vlan.asNumber());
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
        if (!d.aliases.empty()) {
            Json aliases = Json::MakeArray();
            for (const std::string& a : d.aliases) aliases.push(a);
            j.set("aliases", std::move(aliases));
        }
        text("mac", d.mac);
        text("details", d.details);
        if (d.kind != Kind::Unknown || d.kindByHand)
            for (const KindName& k : Kinds())
                if (k.kind == d.kind) j.set("kind", k.id);
        flag("byHand", d.byHand);
        flag("nameByHand", d.nameByHand);
        flag("macByHand", d.macByHand && d.lookup.empty());  // otherwise its record has them
        flag("kindByHand", d.kindByHand && d.lookup.empty());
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
        if (!d.portNames.empty() && d.lookup.empty()) {
            Json names = Json::MakeArray();
            for (const auto& [port, name] : d.portNames) {
                Json one = Json::MakeObject();
                one.set("port", port);
                one.set("name", name);
                names.push(std::move(one));
            }
            j.set("portNames", std::move(names));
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
        if (l.vlan) j.set("vlan", l.vlan == kTrunk ? Json("trunk") : Json(l.vlan));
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
    Json settings = Json::MakeObject();
    settings.set(kHostLookupKey, hostLookup);
    std::set<std::string> names;
    for (const HostRecord& r : AllHosts(settings)) {
        if (out.size() >= kMostDevices) break;
        if (!r.seenBy.count(kMapPlugin)) continue;
        LookupHost h{r.name.empty() ? r.host : r.name, r.host, r.type, CleanMac(r.mac), {}};
        for (const auto& [port, name] : r.portNames)
            if (const std::string clean = CleanText(name); !clean.empty() && h.portNames.size() < kMostPorts) h.portNames.emplace(port, clean);
        if (!h.host.empty() && names.count(h.name)) h.name += " (" + h.host + ")";
        if (!h.name.empty() && names.insert(h.name).second) out.push_back(std::move(h));
    }
    return out;
}

bool SyncLookup(Map& map, const std::vector<LookupHost>& hosts) {
    const Map before = map;
    Unite(map);  // as saved by a version that had a device for each entry
    // The entries at one address are one machine, whatever each is called.
    using Machine = std::vector<const LookupHost*>;
    std::vector<std::pair<std::string, Machine>> machines;
    std::map<std::string, size_t> at;
    for (const LookupHost& h : hosts) {
        const std::string host = Lower(h.host);
        const auto [it, added] = at.emplace(host.empty() ? "\n" + h.name : host, machines.size());
        if (added) machines.push_back({host, {}});
        machines[it->second].second.push_back(&h);
    }
    // Which device each is: by its address; or by its name, at another address since; or found or added before.
    std::map<int, Machine> used;
    std::set<size_t> known;
    const auto match = [&](const auto& same) {
        for (size_t i = 0; i < machines.size(); ++i) {
            if (known.count(i)) continue;
            const auto it = std::find_if(map.devices.begin(), map.devices.end(), [&](const Device& d) { return same(d, machines[i].first, machines[i].second); });
            if (it == map.devices.end()) continue;
            Machine& all = used[it->id];
            all.insert(all.end(), machines[i].second.begin(), machines[i].second.end());
            known.insert(i);
        }
    };
    const auto atHost = [](const Device& d, const std::string& host) {
        return !host.empty() && (Lower(d.host) == host || std::any_of(d.aliases.begin(), d.aliases.end(), [&](const std::string& a) { return Lower(a) == host; }));
    };
    match([&](const Device& d, const std::string& host, const Machine&) { return !d.lookup.empty() && atHost(d, host); });
    match([&](const Device& d, const std::string&, const Machine& entries) {
        return !used.count(d.id) && std::any_of(entries.begin(), entries.end(), [&](const LookupHost* h) { return h->name == d.lookup; });
    });
    match([&](const Device& d, const std::string& host, const Machine&) { return d.lookup.empty() && atHost(d, host); });
    for (size_t i = 0; i < machines.size() && map.devices.size() < kMostDevices; ++i) {
        if (known.count(i)) continue;
        Device d;
        d.id = map.NewId();
        used[d.id] = machines[i].second;
        map.devices.push_back(std::move(d));
    }
    for (auto& [id, entries] : used) {
        Device& d = *map.Find(id);
        std::sort(entries.begin(), entries.end());  // in the order of the list
        // Another port of a machine is added as "nas (192.168.1.20:8080)": not what to call the machine, if it can be helped.
        const auto added = [](const LookupHost* h) { return h->name.find(" (" + h->host + ":") != std::string::npos; };
        const auto named = std::find_if_not(entries.begin(), entries.end(), added);
        d.lookup = (named == entries.end() ? entries.front() : *named)->name;
        const auto same = std::find_if(entries.begin(), entries.end(), [&](const LookupHost* h) { return Lower(h->host) == Lower(d.host); });
        d.host = (same == entries.end() ? entries.front() : *same)->host;
        d.aliases.clear();
        for (const LookupHost* h : entries)
            if (Lower(h->host) != Lower(d.host) && !Contains(d.aliases, h->host)) d.aliases.push_back(h->host);
    }
    std::set<int> gone;
    for (Device& d : map.devices) {
        if (d.lookup.empty() || used.count(d.id)) continue;
        // Taken out of the list: it goes, unless it was added to the map by hand too, or something else reports it.
        const std::string itself = SnmpSource(d.id);
        if (d.byHand || std::any_of(d.seen.begin(), d.seen.end(), [&](const std::string& s) { return s != itself; })) {
            if (d.name.empty()) d.name = d.lookup;
            d.lookup.clear();
            d.aliases.clear();
            d.portNames.clear();  // they went with its record
            d.kindByHand = d.macByHand = false;
        } else {
            gone.insert(d.id);
        }
    }
    std::erase_if(map.devices, [&](const Device& d) { return gone.count(d.id) != 0; });
    std::erase_if(map.links, [&](const Link& l) { return gone.count(l.from) || gone.count(l.to); });
    std::erase_if(map.cut, [&](const auto& c) { return gone.count(c.first) || gone.count(c.second); });
    Unite(map);  // one that has moved to the address of a device that was found
    return !(map == before);
}

bool UseDetails(Map& map, const std::vector<LookupHost>& hosts) {
    std::map<std::string, const LookupHost*> byHost, byName;
    for (const LookupHost& h : hosts) {
        if (!h.host.empty()) byHost.emplace(Lower(h.host), &h);
        byName.emplace(h.name, &h);
    }
    bool changed = false;
    for (Device& d : map.devices) {
        if (d.lookup.empty()) continue;
        std::vector<const LookupHost*> records;
        const auto add = [&](const std::map<std::string, const LookupHost*>& in, const std::string& key) {
            if (const auto it = in.find(key); it != in.end() && std::find(records.begin(), records.end(), it->second) == records.end()) records.push_back(it->second);
        };
        if (d.host.empty()) add(byName, d.lookup);
        else add(byHost, Lower(d.host));
        for (const std::string& alias : d.aliases) add(byHost, Lower(alias));
        const Device before = d;
        std::string type, mac;
        d.portNames.clear();
        for (const LookupHost* h : records) {
            if (type.empty()) type = h->type;
            if (mac.empty()) mac = h->mac;
            d.portNames.insert(h->portNames.begin(), h->portNames.end());
        }
        const Kind kind = KindFromId(type);
        // No longer set by hand: what it is, is for the sources to say again.
        if (kind != Kind::Unknown || d.kindByHand) d.kind = kind;
        d.kindByHand = kind != Kind::Unknown;
        if (!mac.empty() || d.macByHand) d.mac = mac;
        d.macByHand = !mac.empty();
        changed = changed || !(d == before);
    }
    return changed;
}

// --- What the sources report

void Absorb(Map& map, int kept, int gone) {
    Device* a = map.Find(kept);
    Device* b = map.Find(gone);
    if (!a || !b || a == b) return;
    if (!b->lookup.empty()) {
        if (a->lookup.empty()) {
            a->lookup = b->lookup;
            a->host = b->host;
        } else if (Lower(a->host) != Lower(b->host) && !Contains(a->aliases, b->host)) {
            a->aliases.push_back(b->host);
        }
        for (const std::string& alias : b->aliases)
            if (Lower(alias) != Lower(a->host) && !Contains(a->aliases, alias)) a->aliases.push_back(alias);
    }
    if (a->name.empty() || (b->nameByHand && !a->nameByHand)) {
        a->name = b->name;
        a->nameByHand = b->nameByHand;
    }
    if (a->mac.empty() || (b->macByHand && !a->macByHand)) {
        a->mac = b->mac;
        a->macByHand = b->macByHand;
    }
    if (a->host.empty()) a->host = b->host;
    if (b->portsAt > a->portsAt && b->portsOf == a->host) {
        a->ports = b->ports;
        a->portsAt = b->portsAt;
        a->portsOf = b->portsOf;
    }
    a->portNames.insert(b->portNames.begin(), b->portNames.end());
    if (a->details.empty()) a->details = b->details;
    if (!a->kindByHand && (b->kindByHand || a->kind == Kind::Unknown)) {
        a->kind = b->kind;
        a->kindByHand = b->kindByHand;
    }
    if (!a->placed && b->positioned && (b->placed || !a->positioned)) {
        a->x = b->x;
        a->y = b->y;
        a->positioned = true;
        a->placed = b->placed;
    }
    a->byHand = a->byHand || b->byHand;
    a->hidden = a->hidden && b->hidden;
    a->snmp = a->snmp || b->snmp;
    for (const std::string& s : b->seen)
        if (!Contains(a->seen, s)) a->seen.push_back(s);
    // One taken away by hand from the one of them, but not from the other, is there.
    const Map was = map;
    std::erase_if(map.cut, [&](const auto& c) {
        for (const int mine : {kept, gone}) {
            const int other = mine == kept ? gone : kept;
            const int far = c.first == mine ? c.second : c.second == mine ? c.first : 0;
            if (far && !was.IsCut(other, far) && std::any_of(was.links.begin(), was.links.end(), [&](const Link& l) { return l.Joins(other, far); }))
                return true;
        }
        return false;
    });
    for (auto& c : map.cut) {
        if (c.first == gone) c.first = kept;
        if (c.second == gone) c.second = kept;
    }
    // What was asked of the one was asked of the other.
    const std::string before = SnmpSource(gone), now = SnmpSource(kept);
    for (Device& d : map.devices)
        if (std::erase(d.seen, before) && !Contains(d.seen, now)) d.seen.push_back(now);
    map.links.clear();
    std::map<std::pair<std::string, int>, size_t> have;  // those of `kept`, by source and the other end
    for (Link l : was.links) {
        if (l.by == before) l.by = now;
        if (l.from == gone) l.from = kept;
        if (l.to == gone) l.to = kept;
        if (l.from == l.to) continue;
        if (l.from == kept || l.to == kept)
            if (const auto [it, added] = have.emplace(std::pair(l.by, l.from == kept ? l.to : l.from), map.links.size()); !added) {
                Fill(map.links[it->second], l);
                continue;
            }
        map.links.push_back(std::move(l));
    }
    std::erase_if(map.cut, [](const auto& c) { return c.first == c.second; });
    std::erase_if(map.devices, [&](const Device& d) { return d.id == gone; });
}

void Unite(Map& map, const std::map<std::string, std::string>& addresses) {
    const auto known = [&](const std::string& host) { return addresses.count(host) || host.find_first_not_of("0123456789.") == std::string::npos; };
    for (Device& d : map.devices)
        if (!d.aliases.empty() && known(d.host))
            std::erase_if(d.aliases, [&](const std::string& a) { return known(a) && AddressOf(addresses, a) != AddressOf(addresses, d.host); });
    // What stays of several: the one of the lookup list, that is shown, that was placed, the oldest.
    std::vector<const Device*> order;
    for (const Device& d : map.devices) order.push_back(&d);
    const auto rank = [](const Device* d) { return std::tuple(d->lookup.empty(), d->hidden, !d->placed, d->id); };
    std::sort(order.begin(), order.end(), [&](const Device* a, const Device* b) { return rank(a) < rank(b); });
    std::map<std::string, int> at;
    std::vector<std::pair<int, int>> same;
    for (const Device* d : order) {
        const std::string address = AddressOf(addresses, d->host);
        if (address.empty() || address == "0.0.0.0") continue;
        if (const auto [it, added] = at.emplace(address, d->id); !added) same.emplace_back(it->second, d->id);
    }
    for (const auto& [kept, gone] : same) {
        Device &a = *map.Find(kept), &b = *map.Find(gone);
        if (b.portsOf == b.host) b.portsOf = a.host;
        Absorb(map, kept, gone);
    }
}

std::map<std::string, std::string> ChooseAddresses(const Map& map, const std::vector<Report>& reports, const std::vector<std::string>& names,
                                                   const std::map<std::string, std::vector<std::string>>& found) {
    std::set<std::string> known;
    std::map<std::string, std::set<std::string>> called;  // the addresses of those called so
    for (const Device& d : map.devices)
        if (!d.host.empty()) known.insert(Lower(d.host));
    const auto label = [](const std::string& name) { return Lower(name.substr(0, name.find('.'))); };
    for (const Report& r : reports)
        for (const Seen& s : r.devices) {
            if (s.address.empty() || s.address == "0.0.0.0") continue;
            known.insert(Lower(s.address));
            for (const std::string& name : {s.name, s.called})
                if (!name.empty()) called[label(name)].insert(Lower(s.address));
        }
    std::map<std::string, std::string> out;
    for (const std::string& name : names) {
        if (const auto it = found.find(name); it != found.end() && !it->second.empty()) {
            const auto best = std::find_if(it->second.begin(), it->second.end(), [&](const std::string& a) { return known.count(Lower(a)) != 0; });
            out[name] = best == it->second.end() ? it->second.front() : *best;
            continue;
        }
        const size_t dot = name.find('.');
        const std::string domain = dot == std::string::npos ? "" : Lower(name.substr(dot));
        if (!domain.empty() && domain != ".local" && domain != ".lan" && domain != ".home" && domain != ".internal" && domain != ".home.arpa") continue;
        if (const auto it = called.find(label(name)); it != called.end() && it->second.size() == 1) out[name] = *it->second.begin();
    }
    return out;
}

std::vector<int> Apply(Map& map, const Report& report, const std::map<std::string, std::string>& addresses, bool addClients) {
    for (Device& d : map.devices) std::erase(d.seen, report.source);
    std::erase_if(map.links, [&](const Link& l) { return l.by == report.source; });

    std::map<std::string, std::string> reported;  // where each MAC address is now
    for (const Seen& s : report.devices)
        if (!s.mac.empty() && !s.address.empty()) reported.emplace(s.mac, Lower(s.address));
    std::map<std::string, int> byMac, byAddress;
    for (const Device& d : map.devices) {
        if (!d.mac.empty()) byMac.emplace(d.mac, d.id);
        const std::string address = AddressOf(addresses, d.host);
        if (address.empty() || address == "0.0.0.0") continue;
        const auto [it, added] = byAddress.emplace(address, d.id);
        // Of two at an address, the one from the lookup list.
        if (!added && !d.lookup.empty() && map.Find(it->second)->lookup.empty()) it->second = d.id;
    }
    std::map<std::string, int> byName;  // 0 if there are several
    for (const Device& d : map.devices)
        if (d.id != report.self && (!d.mac.empty() || !d.host.empty()))
            if (const auto [it, added] = byName.emplace(Lower(d.Name()), d.id); !added) it->second = 0;

    std::vector<int> ids(report.devices.size(), 0);
    int next = map.NewId();
    for (size_t i = 0; i < report.devices.size(); ++i) {
        const Seen& s = report.devices[i];
        const std::string address = Lower(s.address);
        const auto find = [&](const std::map<std::string, int>& in, const std::string& key) {
            const auto it = key.empty() ? in.end() : in.find(key);
            return it == in.end() || !map.Find(it->second) ? 0 : it->second;
        };
        int macId = find(byMac, s.mac), addressId = find(byAddress, address);
        // Another has that MAC address since, or had only that address and is at another one now: it has passed on.
        if (macId && map.Find(macId)->mac != s.mac) macId = 0;
        if (addressId && addressId != macId) {
            const Device& d = *map.Find(addressId);
            const auto now = d.mac.empty() || d.mac == s.mac || !d.lookup.empty() || d.byHand ? reported.end() : reported.find(d.mac);
            if (now != reported.end() && now->second != address) addressId = 0;
        }
        const int self = i == 0 && report.self && map.Find(report.self) ? report.self : 0;
        int id = self ? self : macId ? macId : addressId;
        // Some neighbours say their name and nothing else to know them by.
        const bool nameOnly = !id && s.mac.empty() && address.empty();
        if (nameOnly) id = find(byName, Lower(s.name));
        const bool byNameOnly = nameOnly && id;
        // With this MAC address and at this address: one device. The one asked stays, or else that of the lookup list.
        for (const int other : {macId, addressId}) {
            if (!other || other == id || !map.Find(other)) continue;
            const bool listed = !map.Find(other)->lookup.empty();
            if (listed && (self || !map.Find(id)->lookup.empty())) continue;
            const int kept = listed || (!self && other == report.self) ? other : id, gone = kept == id ? other : id;
            Absorb(map, kept, gone);
            for (auto* known : {&byMac, &byAddress})
                for (auto& [key, at] : *known)
                    if (at == gone) at = kept;
            for (int& done : ids)
                if (done == gone) done = kept;
            id = kept;
        }
        if (!id) {
            if ((s.client && !addClients) || map.devices.size() >= kMostDevices) continue;
            Device d;
            d.id = id = next++;
            map.devices.push_back(std::move(d));
        }
        Device& d = *map.Find(id);
        ids[i] = id;
        if (!Contains(d.seen, report.source)) d.seen.push_back(report.source);
        if (!d.nameByHand && d.lookup.empty() && !s.name.empty()) d.name = s.name;
        if (d.lookup.empty() && !d.byHand && !s.address.empty()) d.host = s.address;
        if (!d.macByHand && !s.mac.empty()) d.mac = s.mac;
        // What a neighbour says of one known by its name alone is less than what is known already.
        if (!s.details.empty() && (!byNameOnly || d.details.empty())) d.details = s.details;
        if (!d.kindByHand && s.kind != Kind::Unknown && (!byNameOnly || d.kind == Kind::Unknown)) d.kind = s.kind;
        if (!d.mac.empty()) byMac.insert_or_assign(d.mac, id);
        if (!address.empty() && address != "0.0.0.0") byAddress.insert_or_assign(address, id);
    }
    std::set<std::pair<int, int>> joined;
    for (const SeenLink& l : report.links) {
        if (l.from >= ids.size() || l.to >= ids.size() || map.links.size() >= kMostLinks) continue;
        const int from = ids[l.from], to = ids[l.to];
        if (!from || !to || from == to || !joined.insert(std::minmax(from, to)).second) continue;
        map.links.push_back({from, to, l.port, l.farPort, l.medium, l.speed, report.source, l.vlan});
    }
    DropLoose(map);
    return ids;
}

void FollowUplinks(Map& map, const std::vector<Applied>& reports) {
    const auto isSwitch = [&](int id) {
        const Device* d = map.Find(id);
        return d && d->kind == Kind::Switch;
    };
    std::map<int, std::map<std::string, int>> uplinks;  // of each switch, by port: the switch there, 0 if several are
    std::map<int, std::map<std::string, std::string>> seenAt;  // on each switch, by MAC address: the port
    for (const auto& [report, ids] : reports) {
        for (const SeenPort& p : report->ports) seenAt[report->self].emplace(p.mac, p.port);
        for (const SeenLink& l : report->links) {
            if (l.from >= ids.size() || l.to >= ids.size() || report->devices[l.from].client || report->devices[l.to].client) continue;
            const int from = ids[l.from], to = ids[l.to];
            if (from == to || !isSwitch(from) || !isSwitch(to)) continue;
            const auto leads = [&](int a, const std::string& port, int b) {
                if (port.empty()) return;
                if (const auto [it, added] = uplinks[a].emplace(PortKey(port), b); !added && it->second != b) it->second = 0;
            };
            leads(from, l.port, to);
            leads(to, l.farPort, from);
        }
    }
    for (const auto& [report, ids] : reports) {
        if (report->self) continue;  // a switch says itself what is next to it
        std::set<int> clients;
        for (size_t i = 0; i < ids.size(); ++i)
            if (ids[i] && report->devices[i].client) clients.insert(ids[i]);
        for (Link& l : map.links) {
            const Device* client = map.Find(l.to);
            if (l.by != report->source || !clients.count(l.to) || !client) continue;
            if (std::any_of(map.links.begin(), map.links.end(), [&](const Link& hand) { return hand.by.empty() && hand.Joins(l.from, l.to); })) continue;
            int at = l.from;
            std::string port = l.port;
            std::set<int> passed = {at};
            while (!port.empty()) {
                const auto it = uplinks[at].find(PortKey(port));
                if (it == uplinks[at].end() || !it->second) break;
                // Two switches that each have it behind the other: as the controller says, then.
                if (it->second == l.to || !passed.insert(it->second).second) {
                    at = l.from;
                    break;
                }
                at = it->second;
                const auto seen = seenAt[at].find(client->mac);
                port = client->mac.empty() || seen == seenAt[at].end() ? "" : seen->second;
            }
            if (at != l.from) l = {at, l.to, port, "", Medium::Unknown, 0, l.by, l.vlan};
        }
    }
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
        map.links.push_back({report.self, id, p.port, "", p.medium, p.speed, report.source, p.vlan});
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
    const bool any = !link.port.empty() || !link.farPort.empty() || link.medium != Medium::Unknown || link.speed || link.vlan;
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

// --- How it is drawn

// How many ports a description says: 28 for "24-Port 2.5GBASE-T Switch with 4 10GE SFP+ Slots"; 0 if it doesn't.
int PortsIn(const std::string& details) {
    std::vector<std::string> words(1);
    for (const char c : Lower(details)) {
        if (c == ' ' || c == '-') words.emplace_back();
        else words.back() += c;
    }
    const auto count = [&](size_t i) {
        const std::string& w = words[i];
        const bool digits = !w.empty() && w.size() <= 2 && w.find_first_not_of("0123456789") == std::string::npos;
        return digits ? std::stoi(w) : 0;
    };
    int ports = 0, slots = 0;
    for (size_t i = 1; i < words.size(); ++i) {
        if (!ports && (words[i] == "port" || words[i] == "ports")) ports = count(i - 1);
        // "4 SFP", or with a speed between: "4 10GE SFP+".
        if (!slots && words[i].rfind("sfp", 0) == 0) slots = count(i - 1) || i < 2 ? count(i - 1) : count(i - 2);
    }
    return ports ? ports + slots : 0;
}

std::map<int, Box> Boxes(const Map& map, const std::vector<Link>& shown) {
    std::map<int, Box> boxes;
    for (const Device& d : map.devices) {
        if (d.hidden) continue;
        Box& b = boxes[d.id];
        b.x = d.x;
        b.y = d.y;
        if (d.kind == Kind::Switch) b.ports = PortsIn(d.details);
    }
    std::map<int, int> joined, highest;
    std::map<int, std::set<std::tuple<int, int, int>>> kinds;  // of lines, as they look
    for (const Link& l : shown)
        for (const int id : {l.from, l.to}) {
            ++joined[id];
            kinds[id].emplace(static_cast<int>(l.medium), SpeedClass(l.speed), l.vlan);
            highest[id] = std::max(highest[id], PortNumber(l.PortOf(id)));
        }
    for (const Device& d : map.devices) {
        if (d.hidden) continue;
        Box& b = boxes[d.id];
        if (d.kind != Kind::Switch) {  // two of each: to those with more beyond them, and to the others
            b.halfWidth = std::max(b.halfWidth, 10 + static_cast<double>(std::min<size_t>(kinds[d.id].size() * 2, static_cast<size_t>(joined[d.id])) - (joined[d.id] ? 1 : 0)) * kGutterPitch / 2);
            continue;
        }
        if (!b.ports) {  // not said: the usual size that has the highest port in use
            for (const int size : {8, 10, 16, 18, 24, 28, 48, 52})
                if (b.ports = size; size >= highest[d.id]) break;
        }
        b.ports = std::clamp(std::max(b.ports, highest[d.id]), 1, kMostSockets);
        b.rows = b.ports > 10 ? 2 : 1;
        const int columns = (b.ports + b.rows - 1) / b.rows;
        b.halfWidth = std::max({75.0, columns * kPortPitch / 2 + 8, std::min(joined[d.id], 60) * kSlotPitch / 2 + 10});
        b.up = b.down = b.under = (kPlateHeader + b.rows * kPortPitch + 6) / 2;
    }
    return boxes;
}

std::vector<Route> RouteLinks(const std::map<int, Box>& boxes, const std::vector<Link>& shown, std::map<int, int>* lanesOf) {
    std::vector<Route> routes(shown.size());
    std::map<int, int> joined;
    std::map<int, std::vector<size_t>> fans;  // of each device, the lines to those below it
    for (size_t i = 0; i < shown.size(); ++i) {
        const Link& l = shown[i];
        Route& r = routes[i];
        r.link = l;
        ++joined[l.from];
        ++joined[l.to];
        const Box &a = boxes.at(l.from), &b = boxes.at(l.to);
        const bool down = a.y < b.y;
        const Box &upper = down ? a : b, &lower = down ? b : a;
        if (lower.y - lower.up - upper.y - upper.under >= 24) {
            fans[down ? l.from : l.to].push_back(i);
            continue;
        }
        // Beside each other: out of the side of one and into the side of the other.
        const double way = a.x < b.x ? 1 : -1, from = a.x + way * a.halfWidth, to = b.x - way * b.halfWidth;
        const auto between = [&](const auto& other) {
            const auto& [id, o] = other;
            return id != l.from && id != l.to && (o.x - from) * way > -o.halfWidth && (to - o.x) * way > -o.halfWidth &&
                   std::max(a.y, b.y) > o.y - o.up && std::min(a.y, b.y) < o.y + o.under;
        };
        if ((to - from) * way > 0 && std::any_of(boxes.begin(), boxes.end(), between)) {
            // Under those between them.
            const double out = from - way * 3, in = to + way * 3, below = std::max(a.y + a.under, b.y + b.under) + 14;
            r.points = {{out, a.y + a.down}, {out, below}, {in, below}, {in, b.y + b.down}};
            r.portAt = {out, a.y + a.under + 7};
            r.farPortAt = {in, b.y + b.under + 7};
        } else if ((to - from) * way > 0) {
            const double middle = (from + to) / 2;
            r.points = {{from, a.y}};
            if (a.y != b.y) r.points.insert(r.points.end(), {{middle, a.y}, {middle, b.y}});
            r.points.push_back({to, b.y});
            r.portAt = {from + way * 16, a.y - 9};
            r.farPortAt = {to - way * 16, b.y - 9};
        } else {
            r.points = {{a.x, a.y}, {b.x, a.y}, {b.x, b.y}};
            r.portAt = r.farPortAt = {(a.x + b.x) / 2, (a.y + b.y) / 2};
        }
    }
    // Lines from several devices down into one go in beside each other, in the order of where they come from.
    std::map<int, std::vector<std::pair<double, size_t>>> into;
    std::vector<double> beside(shown.size());
    for (const auto& [id, lines] : fans)
        for (const size_t i : lines) into[shown[i].from == id ? shown[i].to : shown[i].from].emplace_back(boxes.at(id).x, i);
    for (auto& [id, lines] : into) {
        std::sort(lines.begin(), lines.end());
        const double n = static_cast<double>(lines.size()) - 1, pitch = n > 0 ? std::min(kSlotPitch, (boxes.at(id).halfWidth - 10) * 2 / n) : 0;
        for (size_t i = 0; i < lines.size(); ++i) beside[lines[i].second] = (static_cast<double>(i) - n / 2) * pitch;
    }
    using Key = std::tuple<int, int, int, size_t>;  // the same for lines that are drawn as one
    struct Way {  // to one below
        size_t route = 0;
        int id = 0;
        double x = 0;       // where it goes down
        bool side = false;  // and into the side of it, past those above
        Key key;
    };
    for (const auto& [id, lines] : fans) {
        const Box& top = boxes.at(id);
        std::vector<Way> ways;
        for (const size_t i : lines) {
            const Link& l = shown[i];
            const int to = l.from == id ? l.to : l.from;
            // Each port of a switch has a line of its own. Of other devices, those that look the same are one that branches.
            ways.push_back({i, to, boxes.at(to).x + beside[i], false,
                            top.ports ? Key(0, 0, 0, i + 1)
                                      : Key(static_cast<int>(l.medium) * 2 + (joined[to] > 1 || boxes.at(to).ports ? 1 : 0), SpeedClass(l.speed), l.vlan, 0)});
        }
        std::sort(ways.begin(), ways.end(), [&](const Way& a, const Way& b) { return std::tuple(a.x, boxes.at(a.id).y, a.id) < std::tuple(b.x, boxes.at(b.id).y, b.id); });
        // One with another right above it is gone to along the left of their column: the lowest furthest out.
        std::vector<double> down(ways.size());
        for (size_t i = 0; i < ways.size(); ++i) {
            const Box& box = boxes.at(ways[i].id);
            std::vector<std::pair<double, size_t>> above;
            const auto look = [&](size_t j) {
                if (const Box& b = boxes.at(ways[j].id); b.y < box.y - 40) above.emplace_back(b.y, j);
            };
            for (size_t j = i; j-- > 0 && box.x - ways[j].x < 70;) look(j);
            for (size_t j = i + 1; j < ways.size() && ways[j].x - box.x < 70; ++j) look(j);
            down[i] = ways[i].x;
            if (above.empty()) continue;
            std::sort(above.begin(), above.end());
            std::vector<Key> keys;
            for (size_t j = 1; j < above.size(); ++j)
                if (const auto& key = ways[above[j].second].key; std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
            const auto own = std::find(keys.begin(), keys.end(), ways[i].key) - keys.begin();
            down[i] = box.x - box.halfWidth - kGutter - static_cast<double>(own) * kGutterPitch;
            ways[i].side = true;
        }
        struct Group {
            double least = 0, most = 0, slot = 0;
            int lane = 0;
            std::vector<size_t> ways;
        };
        std::map<Key, Group> byKey;
        for (size_t i = 0; i < ways.size(); ++i) {
            ways[i].x = down[i];
            Group& g = byKey[ways[i].key];
            g.least = g.ways.empty() ? down[i] : std::min(g.least, down[i]);
            g.most = g.ways.empty() ? down[i] : std::max(g.most, down[i]);
            g.ways.push_back(i);
        }
        std::vector<Group> groups;
        for (auto& [key, g] : byKey) groups.push_back(std::move(g));
        std::stable_sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return std::pair(a.least, a.most) < std::pair(b.least, b.most); });
        // Where each comes out: in the order of where they go, straight above it if there is room.
        const size_t n = groups.size();
        const double low = top.x - top.halfWidth + 10, high = top.x + top.halfWidth - 10;
        const double pitch = n > 1 ? std::min(top.ports ? kSlotPitch : kGutterPitch, (high - low) / static_cast<double>(n - 1)) : 0;
        for (size_t i = 0; i < n; ++i) {
            Group& g = groups[i];
            g.slot = std::clamp(g.ways.size() == 1 ? g.least : std::clamp(top.x, g.least, g.most), low + pitch * static_cast<double>(i),
                                std::max(low + pitch * static_cast<double>(i), high - pitch * static_cast<double>(n - 1 - i)));
            if (i) g.slot = std::max(g.slot, groups[i - 1].slot + pitch);
        }
        // How far down each goes across. Of two that would cross, the one that goes further is above, and none does.
        int lanes = 0;
        for (size_t i = 1; i < n; ++i)
            if (groups[i].least < groups[i - 1].slot + kBeside) groups[i].lane = groups[i - 1].lane + 1;
        for (size_t i = n - 1, lane = 0; i-- > 0;) {
            lane = groups[i].most > groups[i + 1].slot - kBeside ? lane + 1 : 0;
            groups[i].lane = std::max(groups[i].lane, static_cast<int>(lane));
        }
        double room = 1e9;
        for (const Group& g : groups) lanes = std::max(lanes, g.lane + 1);
        for (const Way& w : ways) room = std::min(room, boxes.at(w.id).y - boxes.at(w.id).up - top.y - top.under);
        if (lanesOf) (*lanesOf)[id] = lanes;
        const double first = std::min(FirstLane(top.under) - top.under, room / 3), between = std::min(kLanePitch, (room - first) / (lanes + 1));
        for (const Group& g : groups) {
            const double across = top.y + top.under + first + g.lane * between;
            for (const size_t i : g.ways) {
                const Way& w = ways[i];
                const Box& to = boxes.at(w.id);
                Route& r = routes[w.route];
                const bool straight = std::abs(g.slot - w.x) < 0.5;
                r.points = {{straight ? w.x : g.slot, top.y + top.down}};
                if (!straight) r.points.insert(r.points.end(), {{g.slot, across}, {w.x, across}});
                if (w.side) r.points.insert(r.points.end(), {{w.x, to.y}, {to.x - to.halfWidth, to.y}});
                else r.points.push_back({w.x, to.y - to.up});
                r.portAt = {g.slot, top.y + top.under + 8};
                r.farPortAt = w.side ? Spot{to.x - to.halfWidth - 24, to.y - 9} : Spot{w.x, to.y - to.up - 9};
                r.shared = g.ways.size() > 1;
                if (r.link.from != id) {
                    std::reverse(r.points.begin(), r.points.end());
                    std::swap(r.portAt, r.farPortAt);
                }
            }
        }
    }
    return routes;
}

std::vector<Route> Routes(const Map& map) {
    const std::vector<Link> shown = map.Shown();
    return RouteLinks(Boxes(map, shown), shown);
}

// --- Arranging

void Place(Map& map, Arrange which) {
    struct Next {
        int id = 0, port = 0;  // the port here
        std::tuple<int, int, int> looks;
    };
    const std::vector<Link> shown = map.Shown();
    std::map<int, Box> boxes = Boxes(map, shown);
    std::map<int, std::vector<Next>> next;
    for (const Link& l : shown) {
        const std::tuple<int, int, int> looks{static_cast<int>(l.medium), SpeedClass(l.speed), l.vlan};
        next[l.from].push_back({l.to, PortNumber(l.port), looks});
        next[l.to].push_back({l.from, PortNumber(l.farPort), looks});
    }
    // Along a switch by port; from other devices, those whose lines are drawn as one together.
    for (auto& [id, to] : next)
        std::stable_sort(to.begin(), to.end(), [&, byPort = boxes[id].ports > 0](const Next& a, const Next& b) {
            return byPort ? std::pair(!a.port, a.port) < std::pair(!b.port, b.port) : a.looks < b.looks;
        });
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

    // Each device has a strip of the map to itself and all that hangs from it, so that no line has to cross into
    // another's. Breadth first, so that it hangs from the nearest to the root; then, from the last back, how wide.
    struct Branch {
        std::vector<int> leaves, branches;
        double width = 0, below = 0;  // with its strip, and what the strips of those below take
        size_t rows = 0;
        double column = 0;  // of the leaves
        size_t level = 0;
    };
    std::map<int, Branch> tree;
    std::map<int, size_t> row;  // of a leaf, in its column
    double left = 0;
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
            for (const Next& to : next[queue[i]])
                if (tree.emplace(to.id, Branch{}).second) {
                    tree[to.id].level = tree[queue[i]].level + 1;
                    children[queue[i]].push_back(to.id);
                    queue.push_back(to.id);
                }
        for (size_t i = queue.size(); i-- > 0;) {
            Branch& b = tree[queue[i]];
            for (const int c : children[queue[i]]) {
                if (children[c].empty() && !boxes[c].ports) b.leaves.push_back(c);
                else {
                    b.branches.push_back(c);
                    b.below += tree[c].width;
                }
            }
            if (const size_t n = b.leaves.size()) {
                b.rows = n <= kWidestRow ? 1 : static_cast<size_t>(std::ceil(std::sqrt(static_cast<double>(n))));
                // With room for the lines that go down beside it.
                b.column = kCellWidth + (b.rows > 1 ? kGutterPitch * static_cast<double>(b.rows) : 0);
                b.below += b.column * static_cast<double>((n + b.rows - 1) / b.rows);
            }
            b.width = std::max({kCellWidth, boxes[queue[i]].halfWidth * 2 + 20, b.below});
        }
        std::map<int, double> edge{{root->id, left}};
        for (const int id : queue) {
            if (!edge.count(id)) continue;  // a leaf, placed with its parent
            const Branch& b = tree[id];
            boxes[id].x = edge[id] + b.width / 2;
            double at = edge[id] + (b.width - b.below) / 2;
            for (const int c : b.branches) {
                edge[c] = at;
                at += tree[c].width;
            }
            for (size_t i = 0; i < b.leaves.size(); ++i) {
                const size_t column = i / b.rows, inColumn = std::min(b.rows, b.leaves.size() - column * b.rows);
                row[b.leaves[i]] = inColumn - 1 - i % b.rows;  // the first at the bottom, as its line is furthest left
                boxes[b.leaves[i]].x = at + b.column * static_cast<double>(column + 1) - kCellWidth / 2;
            }
        }
        left += tree[root->id].width + kCellWidth / 2;
    }
    // Then how far apart the levels are, for the lines between them: far apart first, to see how many go across.
    std::vector<double> up, under;
    for (const auto& [id, b] : tree) {
        Box& box = boxes[id];
        box.y = static_cast<double>(b.level) * 1e6 + static_cast<double>(row[id]) * kCellHeight;
        if (up.size() <= b.level) {
            up.resize(b.level + 1);
            under.resize(b.level + 1);
        }
        up[b.level] = std::max(up[b.level], box.up);
        under[b.level] = std::max(under[b.level], box.under);
    }
    std::vector<int> lanes(up.size());
    std::map<int, int> lanesOf;
    RouteLinks(boxes, shown, &lanesOf);
    for (const auto& [id, n] : lanesOf) lanes[tree[id].level] = std::max(lanes[tree[id].level], n);
    std::vector<double> level(up.size());
    for (size_t i = 1; i < level.size(); ++i)
        level[i] = level[i - 1] + std::max(kCellHeight, FirstLane(under[i - 1]) + (lanes[i - 1] + 1) * kLanePitch + up[i]);
    double deepest = -kCellHeight * 1.5;
    for (const auto& [id, b] : tree) {
        boxes[id].y = level[b.level] + static_cast<double>(row[id]) * kCellHeight;
        deepest = std::max(deepest, boxes[id].y);
    }
    // Those connected to nothing, in rows underneath.
    const size_t columns = std::max<size_t>(8, static_cast<size_t>(std::ceil(std::sqrt(static_cast<double>(alone.size()) * 2.0))));
    double along = 0;
    for (size_t i = 0; i < alone.size(); ++i) {
        if (i % columns == 0) along = 0;
        Box& box = boxes[alone[i]];
        const double width = std::max(kCellWidth, box.halfWidth * 2 + 20);
        box.x = along + width / 2;
        box.y = deepest + kCellHeight * (1.5 + static_cast<double>(i / columns));
        along += width;
    }

    if (which == Arrange::All)
        for (Device& d : map.devices) d.placed = false;
    const auto moves = [&](const Device& d) { return !d.hidden && (which == Arrange::Missing ? !d.positioned : !d.placed); };
    // What is taken by what stays where it is, in small squares: the gap left around each is wider than one.
    std::set<std::pair<int, int>> taken;
    const auto squares = [&](int id, double x, double y, const auto& each) {
        constexpr double size = 25;
        const double wide = std::max(kCellWidth / 2, boxes[id].halfWidth) - 13, high = kCellHeight / 2 - 13;
        for (int a = static_cast<int>(std::floor((x - wide) / size)); a <= static_cast<int>(std::floor((x + wide) / size)); ++a)
            for (int b = static_cast<int>(std::floor((y - high) / size)); b <= static_cast<int>(std::floor((y + high) / size)); ++b)
                if (!each(std::pair(a, b))) return false;
        return true;
    };
    const auto take = [&](const Device& d) { squares(d.id, d.x, d.y, [&](const auto& s) { return taken.insert(s), true; }); };
    const auto isFree = [&](int id, double x, double y) { return squares(id, x, y, [&](const auto& s) { return !taken.count(s); }); };
    for (const Device& d : map.devices)
        if (!d.hidden && !moves(d)) take(d);
    const bool obstacles = !taken.empty();
    for (Device& d : map.devices) {
        if (!moves(d)) continue;
        const Box& own = boxes[d.id];
        double x = own.x, y = own.y;
        // Next to one placed by hand rather than on it: outward from its own place, a ring of cells at a time.
        for (int ring = 1; obstacles && !isFree(d.id, x, y) && ring < 80; ++ring)
            for (int step = 0; step < ring * 8; ++step) {
                const int side = step / (ring * 2), beside = step % (ring * 2) - ring;
                const int dx = side == 0 ? beside : side == 1 ? ring : side == 2 ? -beside : -ring;
                const int dy = side == 0 ? ring : side == 1 ? -beside : side == 2 ? -ring : beside;
                const double tx = own.x + dx * kCellWidth, ty = own.y + dy * kCellHeight;
                if (isFree(d.id, tx, ty)) {
                    x = tx;
                    y = ty;
                    break;
                }
            }
        d.x = std::clamp(x, -kFarthest, kFarthest);
        d.y = std::clamp(y, -kFarthest, kFarthest);
        d.positioned = true;
        if (obstacles) take(d);
    }
}

}  // namespace tn::netmap
