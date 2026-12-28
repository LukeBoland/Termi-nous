#include "Controllers.h"

#include <windows.h>
#include <wincrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>

#include "SecretVault.h"
#include "Utf.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "crypt32.lib")

namespace tn::netmap {

namespace {

constexpr size_t kMostAnswer = 16 * 1024 * 1024;
constexpr size_t kMostPages = 200;
constexpr size_t kMostSites = 100;

// An id from an answer or the settings, that goes into a path: letters, digits, '-' and '_' only.
bool SafeId(const std::string& id) {
    return !id.empty() && id.size() <= 100 &&
           std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_'; });
}

bool HasControl(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; });
}

size_t Count(const Json& j) {
    const double n = j.asNumber();
    return n > 0 && n < 1e9 ? static_cast<size_t>(n) : 0;
}

bool UnifiPage(const std::string& body, Json& root, Page& page, std::string& error) {
    if (!Json::Parse(body, root) || !root["data"].isArray()) {
        error = "its answer wasn't a list as the UniFi Network API gives it. Check the address.";
        return false;
    }
    page = {root["data"].size(), Count(root["totalCount"])};
    return true;
}

bool OmadaResult(const std::string& body, Json& root, std::string& error) {
    if (!Json::Parse(body, root) || !root["errorCode"].isNumber()) {
        error = "its answer wasn't one of the Omada Open API. Check the address and port.";
        return false;
    }
    const int code = root["errorCode"].asInt();
    if (code == 0) return true;
    switch (code) {
        case -44106: case -44116: error = "it refused the client ID or client secret."; break;
        case -44211: error = "it refused the API key."; break;
        case -44212: error = "the API key has expired. Make a new one on the controller."; break;
        case -44112: case -44113: error = "it no longer accepts the sign-in. Refresh again."; break;
        case -1005: case -1007: error = "this API key or client may not read that. Give it a role that can view the sites."; break;
        case -7131: error = "it doesn't have that Omada ID. Check it on the controller's Open API page."; break;
        case -7132: error = "it has been asked too much. Try again in a while."; break;
        default: error = "it answered: " + CleanText(root["msg"].asString(), 200) + " (error " + std::to_string(code) + ").";
    }
    return false;
}

bool OmadaPage(const std::string& body, Json& root, Page& page, std::string& error) {
    if (!OmadaResult(body, root, error)) return false;
    if (!root["result"]["data"].isArray()) {
        error = "its answer wasn't a list as the Omada Open API gives it.";
        return false;
    }
    page = {root["result"]["data"].size(), Count(root["result"]["totalRows"])};
    return true;
}

// A port as a number or text.
std::string PortName(const Json& j) {
    if (j.isNumber()) return j.asNumber() > 0 && j.asNumber() < 10000 ? "port " + std::to_string(j.asInt()) : std::string();
    return CleanPort(j.asString());
}

// Omada's numbers for speeds, in Mbps.
int OmadaSpeed(const Json& j) {
    static const int speeds[] = {0, 10, 100, 1000, 2500, 10000, 5000, 25000, 100000};
    const double n = j.asNumber();
    return n >= 1 && n < static_cast<double>(std::size(speeds)) ? speeds[static_cast<size_t>(n)] : 0;
}

std::string Fingerprint(const CERT_CONTEXT* certificate) {
    BYTE hash[32];
    DWORD size = sizeof(hash);
    if (!CryptHashCertificate2(BCRYPT_SHA256_ALGORITHM, 0, nullptr, certificate->pbCertEncoded, certificate->cbCertEncoded, hash, &size) ||
        size != sizeof(hash))
        return {};
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    for (const BYTE b : hash) {
        if (!out.empty()) out.push_back(':');
        out.push_back(hex[b >> 4]);
        out.push_back(hex[b & 15]);
    }
    return out;
}

}  // namespace

// --- Settings

bool ParseControllerAddress(const std::string& text, Controller::Type type, Address& out, std::string& error) {
    out = {};
    out.port = type == Controller::Type::Omada ? 8043 : 443;
    std::string s = text;
    std::string scheme = s.substr(0, 8);
    for (char& c : scheme) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (scheme == "https://") {
        s = s.substr(8);
        out.port = 443;
    } else if (scheme.rfind("http://", 0) == 0) {
        error = "The address has to be an https:// one: over http, the key could be read on the way.";
        return false;
    }
    if (const size_t slash = s.find('/'); slash != std::string::npos) {
        out.path = s.substr(slash);
        s = s.substr(0, slash);
        while (!out.path.empty() && out.path.back() == '/') out.path.pop_back();
    }
    if (const size_t colon = s.rfind(':'); colon != std::string::npos) {
        const std::string port = s.substr(colon + 1);
        const bool digits = !port.empty() && port.size() <= 5 && std::all_of(port.begin(), port.end(), [](unsigned char c) { return std::isdigit(c); });
        out.port = digits ? std::stoi(port) : 0;
        s = s.substr(0, colon);
        if (out.port < 1 || out.port > 65535) {
            error = "The port after the ':' has to be a number from 1 to 65535.";
            return false;
        }
    }
    const auto plain = [](const std::string& part, const char* also) {
        return std::all_of(part.begin(), part.end(), [&](unsigned char c) { return std::isalnum(c) || (c && std::strchr(also, c)); });
    };
    if (s.empty() || s.size() > 253 || !plain(s, ".-_")) {
        error = "Type the controller's address, such as 192.168.1.1 or omada.lan:8043.";
        return false;
    }
    if (out.path.size() > 200 || !plain(out.path, "/.-_") || out.path.find("..") != std::string::npos ||
        (type == Controller::Type::Omada && !out.path.empty())) {
        error = type == Controller::Type::Omada ? "An Omada controller's address has nothing after the port."
                                                : "The path in the address can only have letters, digits, '/', '.', '-' and '_'.";
        return false;
    }
    out.host = s;
    return true;
}

std::string ControllerError(const Controller& c, const std::vector<Controller>& others) {
    if (c.name.empty() || c.name != CleanText(c.name)) return "Give the controller a name.";
    for (const Controller& o : others)
        if (o.name == c.name) return "There is a controller called " + c.name + " already.";
    Address address;
    std::string error;
    if (!ParseControllerAddress(c.address, c.type, address, error)) return error;
    if (c.type == Controller::Type::Omada && !SafeId(c.omadacId))
        return "Type the Omada ID, as the controller shows it on its Open API page (letters and digits).";
    if (HasControl(c.clientId) || c.clientId.size() > 200) return "The client ID isn't one.";
    if (c.secretFrom.empty()) return "Choose the saved password that holds the API key or client secret.";
    return ValidateCredentialRef(c.secretFrom);
}

std::vector<Controller> ControllersFromJson(const Json& saved, std::vector<std::string>* warnings) {
    std::vector<Controller> out;
    for (size_t i = 0; saved.isArray() && i < saved.size() && out.size() < 100; ++i) {
        const Json& j = saved.at(i);
        Controller c;
        const std::string type = j["type"].asString();
        c.type = type == "omada" ? Controller::Type::Omada : Controller::Type::UniFi;
        c.name = j["name"].asString();
        c.address = j["address"].asString();
        c.omadacId = j["omadacId"].asString();
        c.clientId = j["clientId"].asString();
        c.secretFrom = j["secretFrom"].asString();
        c.certificate = j["certificate"].asString();
        const std::string why = type != "unifi" && type != "omada" ? "\"type\" has to be \"unifi\" or \"omada\"." : ControllerError(c, out);
        if (why.empty()) out.push_back(std::move(c));
        else if (warnings) warnings->push_back("networkMap: controller " + std::to_string(i + 1) + " was left out. " + why);
    }
    return out;
}

Json ControllersToJson(const std::vector<Controller>& controllers) {
    Json out = Json::MakeArray();
    for (const Controller& c : controllers) {
        Json j = Json::MakeObject();
        j.set("type", c.type == Controller::Type::Omada ? "omada" : "unifi");
        j.set("name", c.name);
        j.set("address", c.address);
        if (!c.omadacId.empty()) j.set("omadacId", c.omadacId);
        if (!c.clientId.empty()) j.set("clientId", c.clientId);
        j.set("secretFrom", c.secretFrom);
        if (!c.certificate.empty()) j.set("certificate", c.certificate);
        out.push(std::move(j));
    }
    return out;
}

// --- UniFi

bool ReadUnifiSites(const std::string& body, Sites& out, Page& page, std::string& error) {
    Json root;
    if (!UnifiPage(body, root, page, error)) return false;
    for (size_t i = 0; i < page.count; ++i) {
        const Json& j = root["data"].at(i);
        if (SafeId(j["id"].asString())) out.emplace_back(j["id"].asString(), CleanText(j["name"].asString()));
    }
    return true;
}

bool ReadUnifiDevices(const std::string& body, std::vector<Listed>& out, Page& page, std::string& error) {
    Json root;
    if (!UnifiPage(body, root, page, error)) return false;
    for (size_t i = 0; i < page.count; ++i) {
        const Json& j = root["data"].at(i);
        Listed d;
        d.key = d.detail = j["id"].asString();
        if (!SafeId(d.key)) continue;
        d.seen.name = CleanText(j["name"].asString());
        d.seen.mac = CleanMac(j["macAddress"].asString());
        d.seen.address = CleanText(j["ipAddress"].asString(), 60);
        d.seen.details = CleanText(j["model"].asString());
        bool gateway = false, accessPoint = false, switching = false;
        const Json& features = j["features"];
        for (size_t f = 0; features.isArray() && f < features.size(); ++f) {
            const std::string name = features.at(f).asString();
            gateway = gateway || name == "gateway";
            accessPoint = accessPoint || name == "accessPoint";
            switching = switching || name == "switching";
        }
        const Kind byModel = KindFromText(d.seen.details);
        d.seen.kind = gateway || byModel == Kind::Router ? Kind::Router
                      : accessPoint                      ? Kind::AccessPoint
                      : switching                        ? Kind::Switch
                                                         : byModel;
        out.push_back(std::move(d));
    }
    return true;
}

bool ReadUnifiUplink(const std::string& body, Listed& device) {
    Json root;
    if (!Json::Parse(body, root)) return false;
    device.uplink = root["uplink"]["deviceId"].asString();
    // It doesn't say which port that is on: only with a single one in use is it known.
    const Json& ports = root["interfaces"]["ports"];
    const Json* used = nullptr;
    size_t count = 0;
    for (size_t i = 0; ports.isArray() && i < ports.size(); ++i)
        if (ports.at(i)["state"].asString() == "UP") {
            used = &ports.at(i);
            ++count;
        }
    if (count != 1 || device.uplink.empty()) return true;
    device.ownPort = PortName((*used)["idx"]);
    if (const double speed = (*used)["speedMbps"].asNumber(); speed >= 1 && speed <= kFastest) device.speed = static_cast<int>(speed);
    // An SFP port takes fibre and copper alike.
    if ((*used)["connector"].asString() == "RJ45") device.medium = Medium::Copper;
    return true;
}

bool ReadUnifiClients(const std::string& body, std::vector<Listed>& out, Page& page, std::string& error) {
    Json root;
    if (!UnifiPage(body, root, page, error)) return false;
    for (size_t i = 0; i < page.count; ++i) {
        const Json& j = root["data"].at(i);
        const std::string type = j["type"].asString();
        if (type != "WIRED" && type != "WIRELESS") continue;  // VPN and Teleport clients aren't connected to anything here
        Listed d;
        d.key = "client:" + j["id"].asString();
        d.uplink = j["uplinkDeviceId"].asString();
        if (type == "WIRELESS") d.medium = Medium::Wireless;
        d.seen.client = true;
        d.seen.name = CleanText(j["name"].asString());
        d.seen.mac = CleanMac(j["macAddress"].asString());
        d.seen.address = CleanText(j["ipAddress"].asString(), 60);
        d.seen.kind = KindFromText(d.seen.name);
        if (!d.seen.mac.empty() || !d.seen.address.empty()) out.push_back(std::move(d));
    }
    return true;
}

// --- Omada

bool ReadOmadaToken(const std::string& body, std::string& token, std::string& error) {
    Json root;
    if (!OmadaResult(body, root, error)) return false;
    token = root["result"]["accessToken"].asString();
    if (!token.empty() && token.size() < 8192 && !HasControl(token)) return true;
    error = "its answer to the sign-in had no access token.";
    return false;
}

namespace {
std::string DashedMac(std::string mac) {  // as Omada writes them
    for (char& c : mac) c = c == ':' ? '-' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return mac;
}
}  // namespace

bool ReadOmadaSites(const std::string& body, Sites& out, Page& page, std::string& error) {
    Json root;
    if (!OmadaPage(body, root, page, error)) return false;
    for (size_t i = 0; i < page.count; ++i) {
        const Json& j = root["result"]["data"].at(i);
        if (SafeId(j["siteId"].asString())) out.emplace_back(j["siteId"].asString(), CleanText(j["name"].asString()));
    }
    return true;
}

bool ReadOmadaDevices(const std::string& body, std::vector<Listed>& out, Page& page, std::string& error) {
    Json root;
    if (!OmadaPage(body, root, page, error)) return false;
    for (size_t i = 0; i < page.count; ++i) {
        const Json& j = root["result"]["data"].at(i);
        Listed d;
        d.key = d.seen.mac = CleanMac(j["mac"].asString());
        if (d.key.empty()) continue;
        d.uplink = CleanMac(j["uplinkDeviceMac"].asString());
        d.port = PortName(j["uplinkDevicePort"]);
        d.speed = OmadaSpeed(j["linkSpeed"]);
        d.offline = j["status"].isNumber() && j["status"].asInt() == 0;
        d.seen.name = CleanText(j["name"].asString());
        d.seen.address = CleanText(j["ip"].asString(), 60);
        d.seen.details = CleanText(j["modelName"].asString().empty() ? j["model"].asString() : j["modelName"].asString());
        const std::string type = j["type"].asString();
        d.seen.kind = type == "gateway"                   ? Kind::Router
                      : type == "ap"                      ? Kind::AccessPoint
                      : type == "switch" || type == "olt" ? Kind::Switch
                                                          : KindFromText(d.seen.details);
        out.push_back(std::move(d));
    }
    return true;
}

bool ReadOmadaUplinks(const std::string& body, std::vector<Listed>& devices) {
    Json root;
    std::string error;
    if (!OmadaResult(body, root, error)) return false;
    const Json& rows = root["result"];
    for (size_t i = 0; rows.isArray() && i < rows.size(); ++i) {
        const std::string mac = CleanMac(rows.at(i)["deviceMac"].asString());
        for (Listed& d : devices) {
            if (mac.empty() || d.key != mac) continue;
            if (d.uplink.empty()) d.uplink = CleanMac(rows.at(i)["uplinkDeviceMac"].asString());
            if (d.port.empty()) d.port = PortName(rows.at(i)["uplinkDevicePort"]);
            if (!d.speed) d.speed = OmadaSpeed(rows.at(i)["linkSpeed"]);
        }
    }
    return true;
}

void ReadOmadaApUplink(const Json& result, Listed& device) {
    const Json& wired = result["wiredUplink"];
    const Json& mesh = result["wirelessUplink"].isObject() ? result["wirelessUplink"] : result["wireless uplink info"];  // as 5.15 documents it
    device.uplink = CleanMac(wired["uplinkMac"].asString());
    if (!device.uplink.empty()) {
        if (device.port.empty()) device.port = PortName(wired["uplinkPort"]);
        if (wired["portType"].isNumber() && wired["portType"].asInt() == 0) device.medium = Medium::Copper;
        const int rate = std::atoi(wired["rate"].asString().c_str());  // "1000", in Mbps
        if (!device.speed && rate > 0 && rate <= kFastest) device.speed = rate;
        return;
    }
    device.uplink = CleanMac(mesh["uplinkMac"].asString());
    if (!device.uplink.empty()) device.medium = Medium::Wireless;
}

void ReadOmadaSwitch(const Json& result, Listed& device, std::vector<Wire>& wires) {
    if (device.uplink.empty()) device.uplink = CleanMac(result["uplink"]["mac"].asString());
    const size_t most = wires.size() + 1024;  // more than a stack of switches has
    const auto add = [&](const Json& mac, const Json& port) {
        const std::string there = CleanMac(mac.asString());
        if (!there.empty() && there != device.key && wires.size() < most) wires.push_back({device.key, there, PortName(port)});
    };
    const Json &ports = result["ports"], &neighbours = result["data"];
    for (size_t i = 0; ports.isArray() && i < ports.size(); ++i) add(ports.at(i)["downlink"]["mac"], ports.at(i)["port"]);
    for (size_t i = 0; neighbours.isArray() && i < neighbours.size(); ++i) add(neighbours.at(i)["deviceId"], neighbours.at(i)["portId"]);
}

namespace {

int OmadaVlan(const Json& j) {
    int vlan = j.isNumber() && j.asNumber() >= 1 && j.asNumber() <= kMostVlan ? static_cast<int>(j.asNumber()) : 0;
    if (j.isString() && (!ParseVlan(j.asString(), vlan) || vlan == kTrunk)) vlan = 0;
    return vlan;
}

// What the ports of Omada's switches carry, and its networks: for the connections whose VLAN its lists don't say.
// `rows` gives each row of a list, or false.
using Rows = std::function<bool(const std::string& path, const std::function<void(const Json&)>& each)>;
void FillOmadaVlans(const Rows& rows, std::vector<Listed>& devices, std::vector<Listed>& clients, std::vector<Wire>& wires) {
    const auto lacks = [](const Listed& d) { return !d.vlan && !d.uplink.empty(); };
    if (std::none_of(devices.begin(), devices.end(), lacks) && std::none_of(clients.begin(), clients.end(), lacks) && wires.empty()) return;
    std::map<std::string, int> byId, byName, bySsid;
    if (!rows("/lan-networks", [&](const Json& j) {
            const int vlan = OmadaVlan(j["vlan"]);
            byId[j["id"].asString()] = vlan;
            if (const auto [it, added] = byName.emplace(j["name"].asString(), vlan); !added && it->second != vlan) it->second = 0;
        }))
        return;
    struct Carried {
        int native = 0;
        bool several = false;
        int Vlan() const { return several ? kTrunk : native; }
    };
    const auto idOf = [&](const Json& network) {
        const auto it = byId.find(network.asString());
        return it == byId.end() ? 0 : it->second;
    };
    std::map<std::pair<std::string, std::string>, Carried> ports;  // by switch and port, by number and by name
    const auto put = [&](const std::string& mac, const Json& j, const Carried& c) {
        for (const char* key : {"port", "portName", "name"})
            if (const std::string port = PortName(j[key]); !port.empty()) ports.emplace(std::pair(mac, port), c);
    };
    std::set<std::string> said;
    const auto overview = [&](const Json& j) {  // from 6.0
        const std::string mac = CleanMac(j["switchMac"].asString());
        if (mac.empty() || j["nativeNetworkId"].asString().empty()) return;
        Carried c;
        c.native = OmadaVlan(j["nativeBridgeVlan"]);
        if (!c.native) c.native = idOf(j["nativeNetworkId"]);
        const bool access = j["networkMode"].isNumber() && j["networkMode"].asInt() == 1, blocked = j["networkTagsSetting"].isNumber() && j["networkTagsSetting"].asInt() == 1;
        c.several = byId.size() > 1 && !access && !blocked;
        said.insert(mac);
        put(mac, j, c);
    };
    rows("/switches/ports/overview", overview);
    // Before that, a port has a profile, and that has the networks.
    std::map<std::string, Carried> profiles;
    bool asked = false;
    for (const Listed& d : devices) {
        if (d.seen.kind != Kind::Switch || d.offline || said.count(d.key)) continue;
        if (!asked && !rows("/lan-profiles", [&](const Json& j) { profiles[j["id"].asString()] = {idOf(j["nativeNetworkId"]), j["tagNetworkIds"].isArray() && j["tagNetworkIds"].size() > 0}; })) break;
        asked = true;
        rows("/switches/" + DashedMac(d.key), [&](const Json& j) {
            if (const auto it = profiles.find(j["profileId"].asString()); it != profiles.end()) put(d.key, j, it->second);
        });
    }
    const auto at = [&](const std::string& mac, const std::string& port) {
        const auto it = port.empty() ? ports.end() : ports.find({mac, port});
        return it == ports.end() ? Carried{} : it->second;
    };
    for (Listed& d : devices)
        if (lacks(d) && d.medium != Medium::Wireless) d.vlan = at(d.uplink, d.port).Vlan();
    for (Wire& w : wires) w.vlan = at(w.key, w.port).Vlan();
    const auto wireless = [&](const Listed& d) { return lacks(d) && d.medium == Medium::Wireless && !d.network.empty(); };
    if (std::any_of(clients.begin(), clients.end(), wireless)) {
        std::vector<std::string> groups;
        rows("/wireless-network/wlans", [&](const Json& j) {
            if (const std::string id = j["wlanId"].asString(); SafeId(id) && groups.size() < 64) groups.push_back(id);
        });
        for (const std::string& id : groups)
            rows("/wireless-network/wlans/" + id + "/ssids", [&](const Json& j) {
                const int vlan = !j["vlanEnable"].asBool(false) ? 0 : j["vlanId"].isNull() || !j["vlanPoolIds"].asString().empty() ? -2 : OmadaVlan(j["vlanId"]);
                // The same Wi-Fi can be in another VLAN elsewhere: which one a client is in isn't known then.
                if (const auto [it, added] = bySsid.emplace(j["name"].asString(), vlan); !added && it->second != vlan) it->second = -2;
            });
    }
    for (Listed& d : clients) {
        if (!lacks(d)) continue;
        if (d.medium == Medium::Wireless) {
            const auto it = bySsid.find(d.network);
            if (it == bySsid.end() || it->second < 0) continue;
            d.vlan = it->second;
            if (d.vlan) continue;
            // A Wi-Fi without a VLAN of its own is in that of the access point's port.
            const auto ap = std::find_if(devices.begin(), devices.end(), [&](const Listed& o) { return o.key == d.uplink; });
            if (ap != devices.end() && ap->medium != Medium::Wireless) d.vlan = at(ap->uplink, ap->port).native;
        } else if (const auto it = byName.find(d.network); it != byName.end() && it->second) {
            d.vlan = it->second;
        } else {
            d.vlan = at(d.uplink, d.port).Vlan();
        }
    }
}

}  // namespace

bool ReadOmadaClients(const std::string& body, std::vector<Listed>& out, Page& page, std::string& error) {
    Json root;
    if (!OmadaPage(body, root, page, error)) return false;
    for (size_t i = 0; i < page.count; ++i) {
        const Json& j = root["result"]["data"].at(i);
        if (!j["active"].asBool(true)) continue;
        Listed d;
        d.seen.mac = CleanMac(j["mac"].asString());
        if (d.seen.mac.empty()) continue;
        d.key = "client:" + d.seen.mac;
        const std::string to = j["connectDevType"].asString();
        d.uplink = CleanMac(j[to == "ap" ? "apMac" : to == "switch" ? "switchMac" : "gatewayMac"].asString());
        const bool wireless = j["wireless"].asBool(to == "ap");
        if (wireless) d.medium = Medium::Wireless;
        else d.port = PortName(j["portName"].asString().empty() ? j["port"] : j["portName"]);
        d.vlan = OmadaVlan(j["vid"]);
        d.network = j[wireless ? "ssid" : "networkName"].asString();
        d.seen.client = true;
        d.seen.name = CleanText(j["name"].asString());
        const std::string hostName = CleanText(j["hostName"].asString());
        // Without a name of its own, a client's name is its MAC address.
        if (d.seen.name.empty() || !CleanMac(d.seen.name).empty()) d.seen.name = hostName == "--" ? std::string() : hostName;
        if (hostName != "--") d.seen.called = hostName;
        d.seen.address = CleanText(j["ip"].asString(), 60);
        d.seen.kind = KindFromText(j["deviceCategory"].asString() + " " + j["deviceType"].asString() + " " + d.seen.name);
        out.push_back(std::move(d));
    }
    return true;
}

// --- Reading it all

bool ReadController(const Controller& controller, const std::string& secret, const Ask& ask, Report& report, std::string& error) {
    report = {};
    report.source = "controller:" + controller.name;
    if (secret.empty() || HasControl(secret)) {
        error = "the saved API key or client secret is empty, or has a line break in it.";
        return false;
    }
    Address address;
    if (!ParseControllerAddress(controller.address, controller.type, address, error)) return false;
    const bool unifi = controller.type == Controller::Type::UniFi;
    const std::string base = unifi ? (address.path.empty() ? "/proxy/network/integration" : address.path) + "/v1"
                                   : "/openapi/v1/" + controller.omadacId;
    std::string headers = "Accept: application/json\r\n";
    struct Wiped {
        std::string& s;
        ~Wiped() { WipeString(s); }
    } wiped{headers};

    bool gone = false;
    const auto get = [&](const std::string& path, std::string& answer) {
        int status = 0;
        gone = false;
        if (!ask("GET", path, headers, "", status, answer, error)) return false;
        if (status == 200) return true;
        gone = status == 404;
        switch (status) {
            case 401: error = unifi ? "it refused the API key." : "it refused the API key or access token."; break;
            case 403: error = "this API key may not read that."; break;
            case 404: error = unifi ? "it has no UniFi Network API there. It needs UniFi Network 9 or later, and the address of the console itself."
                                    : "it has no Omada Open API there. It needs Omada Controller 5.13 or later."; break;
            case 429: error = "it has been asked too much. Try again in a while."; break;
            default:
                error = status >= 300 && status < 400 ? "it sent the request on to another address, which isn't followed. Type the address it uses."
                                                      : "it answered with HTTP error " + std::to_string(status) + ".";
        }
        return false;
    };
    // All the pages of a list.
    const auto list = [&](const std::string& path, const auto& read) {
        size_t have = 0;
        for (size_t number = 0; number < kMostPages; ++number) {
            const std::string page = unifi ? "?offset=" + std::to_string(have) + "&limit=200"
                                           : "?page=" + std::to_string(number + 1) + "&pageSize=100";
            std::string answer;
            Page got;
            if (!get(path + page, answer) || !read(answer, got)) return false;
            have += got.count;
            if (got.count == 0 || have >= got.total) break;
        }
        return true;
    };

    if (unifi) {
        headers += "X-API-KEY: " + secret + "\r\n";
    } else if (controller.clientId.empty()) {
        headers += "Authorization: Bearer " + secret + "\r\n";
    } else {
        Json sign = Json::MakeObject();
        sign.set("omadacId", controller.omadacId);
        sign.set("client_id", controller.clientId);
        sign.set("client_secret", secret);
        std::string body = sign.Dump(0), answer, token;
        int status = 0;
        const bool asked = ask("POST", "/openapi/authorize/token?grant_type=client_credentials", headers + "Content-Type: application/json\r\n",
                               body, status, answer, error);
        WipeString(body);
        if (!asked) return false;
        if (status == 404) {
            error = "it has no Omada Open API there. It needs Omada Controller 5.13 or later.";
            return false;
        }
        const bool ok = ReadOmadaToken(answer, token, error);
        WipeString(answer);
        if (!ok) return false;
        headers += "Authorization: AccessToken=" + token + "\r\n";
        WipeString(token);
    }

    Sites sites;
    if (!list(base + "/sites", [&](const std::string& body, Page& page) {
            return unifi ? ReadUnifiSites(body, sites, page, error) : ReadOmadaSites(body, sites, page, error);
        }))
        return false;
    if (sites.size() > kMostSites) sites.resize(kMostSites);
    std::vector<Listed> all;
    std::vector<Wire> wires;
    std::string unsaid;  // why something wasn't said of Omada's devices
    for (const auto& [site, name] : sites) {
        std::vector<Listed> devices, clients;
        const std::string path = base + "/sites/" + site;
        if (!list(path + "/devices", [&](const std::string& body, Page& page) {
                return unifi ? ReadUnifiDevices(body, devices, page, error) : ReadOmadaDevices(body, devices, page, error);
            }) ||
            !list(path + "/clients", [&](const std::string& body, Page& page) {
                return unifi ? ReadUnifiClients(body, clients, page, error) : ReadOmadaClients(body, clients, page, error);
            }))
            return false;
        // UniFi says what a device is connected to only when asked about that device.
        for (Listed& d : devices) {
            if (!unifi) break;
            std::string answer;
            if (get(path + "/devices/" + d.detail, answer)) ReadUnifiUplink(answer, d);
            else if (!gone) return false;  // unless it was removed since the list was read
        }
        // Omada's list may have it. From 6.0 it says it of them all at once, and what is still missing is
        // asked of each: access points say it in all versions, switches from 6.0. A controller that can't is left at that.
        if (!unifi && !devices.empty()) {
            bool lost = false;
            const auto more = [&](const char* method, const std::string& what, const std::string& body, std::string& answer, Json& root) {
                if (lost) return false;
                std::string why;
                int status = 0;
                root = Json();
                lost = !ask(method, path + what, body.empty() ? headers : headers + "Content-Type: application/json\r\n", body, status, answer, why);
                if (!lost && status != 200) why = "it answered with HTTP error " + std::to_string(status) + ".";
                const bool ok = !lost && status == 200 && OmadaResult(answer, root, why);
                if (status == 404 || (!ok && root["errorCode"].asInt() == -1600)) why = "its version can't. Omada Controller 6.0 or later can.";
                if (!ok && unsaid.empty()) unsaid = why;
                return ok;
            };
            Json macs = Json::MakeArray(), question = Json::MakeObject(), root;
            for (const Listed& d : devices) macs.push(DashedMac(d.key));
            question.set("deviceMacs", std::move(macs));
            std::string answer;
            if (more("POST", "/devices/uplink-info", question.Dump(0), answer, root)) ReadOmadaUplinks(answer, devices);
            for (Listed& d : devices) {
                if (!d.uplink.empty() || d.offline) continue;
                const std::string mac = DashedMac(d.key);
                if (d.seen.kind == Kind::AccessPoint) {
                    if (more("GET", "/aps/" + mac + "/wired-uplink", "", answer, root)) ReadOmadaApUplink(root["result"], d);
                    if (d.uplink.empty() && more("GET", "/aps/" + mac, "", answer, root)) ReadOmadaApUplink(root["result"], d);
                } else if (d.seen.kind == Kind::Switch) {
                    const size_t before = wires.size();
                    if (more("GET", "/stat/switches/" + mac, "", answer, root)) ReadOmadaSwitch(root["result"], d, wires);
                    const bool found = std::any_of(wires.begin() + static_cast<std::ptrdiff_t>(before), wires.end(), [&](const Wire& w) {
                        return std::any_of(devices.begin(), devices.end(), [&](const Listed& o) { return o.key == w.mac; });
                    });
                    if (d.uplink.empty() && !found && more("GET", "/switches/" + mac + "/lldp-neighbors?page=1&pageSize=100", "", answer, root))
                        ReadOmadaSwitch(root["result"], d, wires);
                }
            }
        }
        if (!unifi) {
            const Rows rows = [&](const std::string& what, const std::function<void(const Json&)>& each) {
                size_t have = 0;
                for (size_t number = 0; number < kMostPages; ++number) {
                    std::string answer, why;
                    int status = 0;
                    Json root;
                    bool ok = ask("GET", path + what + "?page=" + std::to_string(number + 1) + "&pageSize=100", headers, "", status, answer, why);
                    if (ok && status != 200) why = "HTTP error " + std::to_string(status);
                    ok = ok && status == 200 && OmadaResult(answer, root, why);
                    if (!ok) {
                        report.unsaid.push_back(what.substr(0, what.find('/', 1)) + ": " + why);
                        return false;
                    }
                    const Json& result = root["result"];
                    const Json& data = result.isArray() ? result : result["ports"].isArray() ? result["ports"]
                                       : result["gridWlanGroup"]["data"].isArray() ? result["gridWlanGroup"]["data"] : result["data"];
                    for (size_t i = 0; data.isArray() && i < data.size(); ++i) each(data.at(i));
                    have += data.isArray() ? data.size() : 0;
                    if (!result["totalRows"].isNumber() || !data.isArray() || data.size() == 0 || static_cast<double>(have) >= result["totalRows"].asNumber()) break;
                }
                return true;
            };
            FillOmadaVlans(rows, devices, clients, wires);
            const auto known = [](const Listed& d) { return d.vlan || d.uplink.empty(); };
            if (std::all_of(devices.begin(), devices.end(), known) && std::all_of(clients.begin(), clients.end(), known)) report.unsaid.clear();
        }
        all.insert(all.end(), devices.begin(), devices.end());
        all.insert(all.end(), clients.begin(), clients.end());
        if (all.size() > kMostDevices * 2) break;
    }
    std::map<std::string, size_t> at;
    for (const Listed& d : all)
        if (at.emplace(d.key, report.devices.size()).second) report.devices.push_back(d.seen);
    std::set<std::string> done;
    for (const Listed& d : all) {
        const auto to = d.uplink.empty() ? at.end() : at.find(d.uplink);
        if (to != at.end() && done.insert(d.key).second) report.links.push_back({to->second, at[d.key], d.port, d.ownPort, d.medium, d.speed, d.vlan});
    }
    if (unifi) return true;
    for (const Wire& w : wires) {
        const auto a = at.find(w.key), b = at.find(w.mac);
        if (a == at.end() || b == at.end()) continue;
        const auto have = std::find_if(report.links.begin(), report.links.end(), [&](const SeenLink& l) {
            return (l.from == a->second && l.to == b->second) || (l.from == b->second && l.to == a->second);
        });
        if (have == report.links.end()) {
            report.links.push_back({a->second, b->second, w.port, "", Medium::Unknown, 0, w.vlan});
        } else {
            std::string& port = have->from == a->second ? have->port : have->farPort;
            if (port.empty()) port = w.port;
            if (!have->vlan) have->vlan = w.vlan;
        }
    }
    // Said when devices are left with no connection to another and there was something it couldn't answer.
    std::set<size_t> joined;
    for (const SeenLink& l : report.links)
        if (!report.devices[l.from].client && !report.devices[l.to].client) joined.insert({l.from, l.to});
    std::set<std::string> loose;
    size_t devices = 0;
    for (const Listed& d : all) {
        if (d.seen.client || d.offline) continue;
        ++devices;
        if (!joined.count(at[d.key])) loose.insert(d.key);
    }
    if (devices > 1 && !loose.empty() && (!unsaid.empty() || joined.empty())) {
        for (const std::string& key : loose) report.loose.push_back(at[key]);
        report.note = "it didn't say what " + std::to_string(loose.size()) + " of its " + std::to_string(devices) + " devices are connected to" +
                      (unsaid.empty() ? "." : ": " + unsaid) + " Connect them by hand, or ask the switches with SNMP.";
    }
    return true;
}

// --- HTTPS

namespace {

struct Handle {
    HINTERNET h = nullptr;
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
};

std::string WinHttpError(DWORD code) {
    switch (code) {
        case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "its name wasn't found. Check the address.";
        case ERROR_WINHTTP_CANNOT_CONNECT: return "nothing accepts connections there. Check the address and port, and that it is running.";
        case ERROR_WINHTTP_TIMEOUT: return "it didn't answer in time.";
        case ERROR_WINHTTP_SECURE_FAILURE: return "the secure connection to it failed. Is the port an https one?";
        default: return "the connection to it was lost (Windows error " + std::to_string(code) + ").";
    }
}

// For WinHTTP's callback, which comes on this thread, once the server has shown its certificate and before the request
// is sent.
struct Watch {
    std::string mustBe;  // the fingerprint to accept; empty for any
    std::string got;
    std::function<void()> refuse;
    bool refused = false;
};

void CALLBACK OnStatus(HINTERNET handle, DWORD_PTR context, DWORD status, LPVOID, DWORD) {
    auto* watch = reinterpret_cast<Watch*>(context);
    if (!watch || status != WINHTTP_CALLBACK_STATUS_SENDING_REQUEST || watch->refused) return;
    PCCERT_CONTEXT certificate = nullptr;
    DWORD size = sizeof(certificate);
    watch->got.clear();
    if (WinHttpQueryOption(handle, WINHTTP_OPTION_SERVER_CERT_CONTEXT, &certificate, &size) && certificate) {
        watch->got = Fingerprint(certificate);
        CertFreeCertificateContext(certificate);
    }
    if (watch->mustBe.empty() || watch->got == watch->mustBe) return;
    watch->refused = true;
    watch->refuse();
}

}  // namespace

PinnedHttps::PinnedHttps(std::string host, int port, std::string fingerprint)
    : host_(std::move(host)), fingerprint_(std::move(fingerprint)), port_(port) {}

void PinnedHttps::CloseRequest() {
    std::lock_guard<std::mutex> hold(lock_);
    if (request_) WinHttpCloseHandle(static_cast<HINTERNET>(request_));
    request_ = nullptr;
}

void PinnedHttps::Stop() {
    {
        std::lock_guard<std::mutex> hold(lock_);
        stopped_ = true;
    }
    CloseRequest();
}

bool PinnedHttps::Send(const std::string& method, const std::string& path, const std::string& headers, const std::string& body, bool lenient,
                       const std::string& mustBe, std::string* fingerprint, int& status, std::string& answer, unsigned long& code) {
    status = 0;
    answer.clear();
    code = ERROR_WINHTTP_OPERATION_CANCELLED;
    Handle session, connection;
    // No proxy: it is on the user's own network, and none should see where the key goes.
    session.h = WinHttpOpen(L"Termi-nous", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session.h) {
        WinHttpSetTimeouts(session.h, 5000, 5000, 10000, 20000);
        connection.h = WinHttpConnect(session.h, Utf8ToWide(host_).c_str(), static_cast<INTERNET_PORT>(port_), 0);
    }
    const HINTERNET request = connection.h ? WinHttpOpenRequest(connection.h, Utf8ToWide(method).c_str(), Utf8ToWide(path).c_str(), nullptr,
                                                                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                                           : nullptr;
    if (!request) {
        code = GetLastError();
        return false;
    }
    Watch watch;
    watch.mustBe = mustBe;
    watch.refuse = [this] { CloseRequest(); };
    // A redirect could take the key elsewhere.
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    DWORD_PTR context = reinterpret_cast<DWORD_PTR>(&watch);
    bool ready = WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof(off)) &&
                 WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)) &&
                 WinHttpSetStatusCallback(request, OnStatus, WINHTTP_CALLBACK_FLAG_SEND_REQUEST, 0) != WINHTTP_INVALID_STATUS_CALLBACK;
    if (lenient) {
        DWORD ignore = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                       SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
        ready = ready && WinHttpSetOption(request, WINHTTP_OPTION_SECURITY_FLAGS, &ignore, sizeof(ignore));
    }
    {
        std::lock_guard<std::mutex> hold(lock_);
        if (stopped_ || !ready) {
            if (!ready) code = GetLastError();
            WinHttpCloseHandle(request);
            return false;
        }
        request_ = request;
    }
    std::wstring wide = Utf8ToWide(headers);
    bool ok = WinHttpSendRequest(request, wide.c_str(), static_cast<DWORD>(wide.size()), const_cast<char*>(body.data()),
                                 static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) != FALSE;
    if (!ok) code = GetLastError();
    SecureZeroMemory(wide.data(), wide.size() * sizeof(wchar_t));
    // Once refused or stopped, the request is closed, and its handle may be another's by now.
    const auto closed = [&] {
        std::lock_guard<std::mutex> hold(lock_);
        return request_ == nullptr;
    };
    if (ok && !closed() && !WinHttpReceiveResponse(request, nullptr)) {
        code = GetLastError();
        ok = false;
    }
    if (ok && !closed()) {
        DWORD number = 0, size = sizeof(number);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &number, &size,
                            WINHTTP_NO_HEADER_INDEX);
        status = static_cast<int>(number);
    }
    char buffer[16384];
    while (ok && !closed()) {
        DWORD got = 0;
        if (!WinHttpReadData(request, buffer, sizeof(buffer), &got)) {
            code = GetLastError();
            ok = false;
        } else if (got == 0) {
            break;
        } else if (answer.size() + got > kMostAnswer) {
            code = ERROR_FILE_TOO_LARGE;
            ok = false;
        } else {
            answer.append(buffer, got);
        }
    }
    if (closed()) {
        ok = false;
        code = watch.refused ? ERROR_WINHTTP_SECURE_FAILURE : ERROR_WINHTTP_OPERATION_CANCELLED;
    }
    if (fingerprint) *fingerprint = watch.got;
    CloseRequest();
    return ok;
}

bool PinnedHttps::Check(std::string& untrusted, std::string& error) {
    int status = 0;
    std::string answer, got;
    unsigned long code = 0;
    untrusted.clear();
    pinned_ = false;
    if (Send("GET", "/", "", "", false, "", nullptr, status, answer, code) || status != 0) return true;
    if (code != ERROR_WINHTTP_SECURE_FAILURE) {
        error = code == ERROR_WINHTTP_OPERATION_CANCELLED ? "stopped." : WinHttpError(code);
        return false;
    }
    // Windows doesn't trust it, or it isn't TLS at all: which certificate is it? None has the fingerprint "none", so the
    // connection is closed before the request is sent.
    if (!Send("GET", "/", "", "", true, "none", &got, status, answer, code) && got.empty()) {
        error = code == ERROR_WINHTTP_OPERATION_CANCELLED ? "stopped." : WinHttpError(code);
        return false;
    }
    if (!fingerprint_.empty() && got == fingerprint_) {
        pinned_ = true;
        return true;
    }
    untrusted = got;
    error = fingerprint_.empty() ? "Windows doesn't trust its certificate, which is usual for one that a controller made itself."
                                 : "its certificate isn't the one you trusted before.";
    return false;
}

bool PinnedHttps::Request(const std::string& method, const std::string& path, const std::string& headers, const std::string& body,
                          int& status, std::string& answer, std::string& error) {
    unsigned long code = 0;
    if (Send(method, path, headers, body, pinned_, pinned_ ? fingerprint_ : std::string(), nullptr, status, answer, code)) return true;
    error = code == ERROR_WINHTTP_OPERATION_CANCELLED ? "stopped."
            : code == ERROR_FILE_TOO_LARGE            ? "its answer was too long."
            : code == ERROR_WINHTTP_SECURE_FAILURE    ? "its certificate changed while it was being read. Nothing more was sent."
                                                      : WinHttpError(code);
    return false;
}

}  // namespace tn::netmap
