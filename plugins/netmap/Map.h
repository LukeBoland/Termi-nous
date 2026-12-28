// The network map itself: the devices, what kind each is and where it stands, and what is connected to what. Kept in
// settings.json under "networkMap", and brought up to date from the host lookup list and from what SNMP and the
// controllers report, without touching what the user set by hand.
#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Json.h"
#include "Scan.h"

namespace tn::netmap {

inline constexpr char kMapKey[] = "networkMap";
inline constexpr size_t kMostDevices = 3000;
inline constexpr size_t kMostLinks = 12000;
inline constexpr double kCellWidth = 150, kCellHeight = 120;  // the room a device is given when the map is arranged

enum class Kind { Unknown, Router, Switch, AccessPoint, Server, Storage, Computer, Phone, Printer, Camera, Tv, Other };
struct KindName {
    Kind kind;
    const char* id;     // in settings.json
    const char* label;  // shown
};
const std::vector<KindName>& Kinds();
const char* KindLabel(Kind kind);
Kind KindFromId(const std::string& id);
// What a description ("HP LaserJet", "Linux nas 5.10", "EAP650") is likely to be of; Unknown if nothing says so.
Kind KindFromText(const std::string& text);

// Text from the network as it can be shown and saved: valid UTF-8 on one line, no control characters, not too long.
std::string CleanText(const std::string& text, size_t most = 100);
// "aa:bb:cc:dd:ee:ff" from any usual way to write it; empty if it isn't the address of one device.
std::string CleanMac(const std::string& text);
std::string MacFromBytes(const std::string& bytes);

struct Device {
    int id = 0;
    std::string lookup;  // its name in the host lookup list; empty for one that is only on the map
    std::string name;    // for those
    std::string host;    // its address or name; may be empty
    std::vector<std::string> aliases;  // what else the lookup list calls that address, such as its name
    std::string mac;
    std::string details;  // the model or description reported
    Kind kind = Kind::Unknown;
    bool byHand = false;  // added by hand
    bool nameByHand = false, macByHand = false, kindByHand = false;
    double x = 0, y = 0;
    bool positioned = false;  // x and y are set
    bool placed = false;      // by hand
    bool hidden = false;
    bool snmp = false;               // to be asked with SNMP
    std::vector<std::string> seen;   // the sources that report it
    std::vector<scan::OpenPort> ports;  // that answered when it was last looked at
    double portsAt = 0;                 // when that was, in seconds since 1970; 0 for never
    std::string portsOf;                // the host then: they aren't those of another
    std::map<int, std::string> portNames;  // what the user calls them, found or not
    bool operator==(const Device&) const = default;
    std::string Name() const;  // as shown
};

enum class Medium { Unknown, Copper, Fibre, Wireless };
const char* MediumLabel(Medium medium);
// Speeds are in Mbps, 0 if not known. The class is what a speed is drawn as: 0 not known, then 1 to 5 from slow to fast.
inline constexpr int kFastest = 1000000;
inline constexpr int kSpeedClasses = 6;
int SpeedClass(int mbps);
const char* SpeedClassLabel(int speedClass);
std::string SpeedText(int mbps);  // "2.5 Gbps"; empty if not known
// A port as it is shown and saved: "4" is "port 4".
std::string CleanPort(const std::string& text);
// As short as it can be on the map: "4" of "port 4", "Gi1/0/4" of "GigabitEthernet1/0/4".
std::string ShortPort(const std::string& port);
// Its number on the front of the switch: 4 of "port 4" and of "GigabitEthernet1/0/4"; 0 if that isn't known.
int PortNumber(const std::string& port);

// The VLAN of a connection: its number, 0 if not known, or kTrunk if it carries several.
inline constexpr int kTrunk = -1;
inline constexpr int kMostVlan = 4094;
std::string VlanText(int vlan);  // "VLAN 20"; empty if not known
// "20", "trunk", or nothing for not known, as typed. False if it is something else.
bool ParseVlan(const std::string& text, int& vlan);

struct Link {
    int from = 0, to = 0;
    std::string port, farPort;  // of `from`, and of `to`
    Medium medium = Medium::Unknown;
    int speed = 0;
    std::string by;  // the source that reports it; empty for one made by hand
    int vlan = 0;
    bool operator==(const Link&) const = default;
    const std::string& PortOf(int id) const { return id == from ? port : farPort; }
    bool Joins(int a, int b) const { return (from == a && to == b) || (from == b && to == a); }
};

struct Map {
    std::vector<Device> devices;
    std::vector<Link> links;
    std::vector<std::pair<int, int>> cut;  // connections taken away by hand, whatever a source reports
    bool operator==(const Map&) const = default;

    Device* Find(int id);
    const Device* Find(int id) const;
    int NewId() const;
    bool IsCut(int a, int b) const;
    // Those to draw: one for each two devices that are both shown, with all that is known of it. What was set by hand
    // goes before what is reported.
    std::vector<Link> Shown() const;
    // What is known of the connection of two devices, from `a`: what was set by hand, or what is reported.
    Link Between(int a, int b, bool byHand) const;
};

// "devices", "links" and "cut" of the saved map. What can't be used is left out, and said in `warnings`.
Map MapFromJson(const Json& saved, std::vector<std::string>* warnings = nullptr);
void MapToJson(const Map& map, Json& out);

struct LookupHost {
    std::string name, host;
    std::string type, mac;  // set by hand, as the port names are
    std::map<int, std::string> portNames;
};
std::vector<LookupHost> LookupHosts(const Json& hostLookup);
// Puts the hosts of the lookup list on the map, those at one address as one device, and takes off those no longer there
// that nothing else keeps on it. True if that changed anything.
bool SyncLookup(Map& map, const std::vector<LookupHost>& hosts);
// Gives the hosts' devices the types, MAC addresses and port names of their records, which is where those set by hand are
// kept (HostLookup.h); in the map only for a device that has none. True if that changed anything.
bool UseDetails(Map& map, const std::vector<LookupHost>& hosts);

// What a source calls itself when it is a device asked with SNMP.
std::string SnmpSource(int id);

// What a source (a device asked with SNMP, or a controller) reports.
struct Seen {
    std::string name, address, mac, details;
    Kind kind = Kind::Unknown;
    bool client = false;  // not one of the network's own devices: only shown if wanted
    std::string called;   // what it calls itself, if `name` is one that was given to it
};
struct SeenLink {
    size_t from = 0, to = 0;  // places in `devices`
    std::string port, farPort;
    Medium medium = Medium::Unknown;
    int speed = 0;
    int vlan = 0;
};
struct SeenPort {  // a MAC address that a switch sees on a port, straight there or further on
    std::string mac, port;
    Medium medium = Medium::Unknown;
    int speed = 0;
    int vlan = 0;
    bool operator==(const SeenPort&) const = default;
};
struct Report {
    std::string source;  // "snmp:12" or "controller:Home"
    int self = 0;        // the device that devices[0] is, if known
    std::vector<Seen> devices;
    std::vector<SeenLink> links;
    std::vector<SeenPort> ports;
    std::string note;  // what it couldn't say, and why
    std::vector<std::string> unsaid;  // of less weight: only for the error log
    std::vector<size_t> loose;  // the devices that is about, places in `devices`
};
// The address of each host known by name, of those that `found` has for it: one that is on the map or is reported, so that
// they become one device. For a name of the local network that wasn't found, that of the only device reported to be called so.
std::map<std::string, std::string> ChooseAddresses(const Map& map, const std::vector<Report>& reports, const std::vector<std::string>& names,
                                                   const std::map<std::string, std::vector<std::string>>& found);
// Replaces what the source reported before. `addresses` gives the addresses of hosts known by name. Clients that aren't
// on the map already are only added if `addClients`. Returns which device each of `report.devices` is, 0 for none.
std::vector<int> Apply(Map& map, const Report& report, const std::map<std::string, std::string>& addresses, bool addClients);
// A report that has been applied, and what Apply returned for it.
struct Applied {
    const Report* report;
    std::vector<int> ids;
};
// Moves clients that a controller has on a port leading to another switch to that switch, or the one that it is seen on
// from there. After all reports are applied, and before ApplyPorts.
void FollowUplinks(Map& map, const std::vector<Applied>& reports);
// The ports and speeds of connections that are known already, by hand or from another source, from what a switch sees on
// its ports. After all reports are applied.
void ApplyPorts(Map& map, const Report& report);
// Whether a device that `report.note` is about is on the map without a connection to another of the network's own
// devices that it reports. After all reports are applied: by hand or from another source counts too.
bool StillLoose(const Map& map, const Report& report);
// Forgets what a source reported, such as a controller that has been removed.
void ForgetSource(Map& map, const std::string& source);
// Forgets what came from controllers and SNMP hosts that are no longer asked.
void ForgetSourcesBut(Map& map, const std::vector<std::string>& sources);

// Changes by hand.
void Connect(Map& map, int a, int b);
void Disconnect(Map& map, int a, int b);
// Sets the ports, kind, speed and VLAN of a connection by hand. What is empty or not known in `link` is left to the sources.
void SetConnection(Map& map, const Link& link);
// Takes a device off the map; one that a source or the lookup list would bring back is hidden instead.
void Remove(Map& map, int id);
// Makes `gone` part of `kept`: they turned out to be the same device.
void Absorb(Map& map, int kept, int gone);
// Makes one device of those at the same IP address. `addresses` is that of hosts known by name: an alias that turns out to
// be at another one is dropped, and SyncLookup then gives it a device of its own.
void Unite(Map& map, const std::map<std::string, std::string>& addresses = {});

// What a device takes up on the map, around its place. A switch is as wide as its ports need; the rest are square.
inline constexpr int kMostSockets = 64;
inline constexpr double kPortPitch = 24, kPlateHeader = 32;  // of a switch: from port to port, and its name above them
struct Box {
    double x = 0, y = 0;
    double halfWidth = 23, up = 23, down = 23;
    double under = 66;       // to below its name, address and ports, where its lines part
    int ports = 0, rows = 0;  // of a switch
};
std::map<int, Box> Boxes(const Map& map, const std::vector<Link>& shown);
struct Spot {
    double x = 0, y = 0;
};
// The line of a connection, from `link.from`: across and down only.
struct Route {
    Link link;
    std::vector<Spot> points;
    Spot portAt, farPortAt;  // the middle of where each port is written
    bool shared = false;     // its beginning is that of others too
};
// Those of `shown`. The lines from a device to those below it don't cross each other. `lanes`: how many go across below
// each device, one under another.
std::vector<Route> RouteLinks(const std::map<int, Box>& boxes, const std::vector<Link>& shown, std::map<int, int>* lanes = nullptr);
std::vector<Route> Routes(const Map& map);

enum class Arrange { Missing, Automatic, All };
// Places devices as a tree under the routers: those without a place, those not placed by hand, or all of them. With all
// of them, no lines cross but those that make a ring.
void Place(Map& map, Arrange which);

}  // namespace tn::netmap
