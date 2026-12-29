// UniFi and Omada controllers: what they say about their devices and clients, through the APIs their makers document
// (UniFi's Network Integration API and TP-Link's Omada Open API). Reading only.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "Json.h"
#include "Map.h"

namespace tn::netmap {

struct Controller {
    enum class Type { UniFi, Omada };
    Type type = Type::UniFi;
    std::string name;
    std::string address;      // "192.168.1.1", "omada.lan:8043", or with "https://" and, for UniFi, the path of its API
    std::string omadacId;     // Omada's own ID of the controller
    std::string clientId;     // Omada's, with a client secret; empty for an API key
    std::string secretFrom;   // the saved API key or client secret: a reference, never the secret
    std::string certificate;  // the SHA-256 fingerprint trusted for it, if Windows doesn't trust its certificate
    bool operator==(const Controller&) const = default;
};
// "networkMap"'s "controllers", without those that can't be used.
std::vector<Controller> ControllersFromJson(const Json& saved, std::vector<std::string>* warnings = nullptr);
Json ControllersToJson(const std::vector<Controller>& controllers);
// What is wrong with it; empty if nothing. `others` are those it is added to.
std::string ControllerError(const Controller& controller, const std::vector<Controller>& others);

struct Address {
    std::string host;
    int port = 443;
    std::string path;  // without a '/' at its end; empty for the usual one
};
bool ParseControllerAddress(const std::string& text, Controller::Type type, Address& out, std::string& error);

// A device or client as a controller lists it. `key` and `uplink` are the controller's own ids, or MAC addresses.
struct Listed {
    std::string key, uplink, port;  // `port` is the uplink's
    std::string ownPort;            // that it is connected with itself
    std::string detail;             // the id to ask for its uplink with, if the list doesn't have it
    Medium medium = Medium::Unknown;
    int speed = 0;
    int vlan = 0;
    std::string network;  // that its VLAN can be known by: of a wireless client the name of its Wi-Fi, of others that of the LAN
    bool offline = false;
    Seen seen;
    bool operator==(const Listed& o) const { return key == o.key; }
};
// One page of a list. False with why if it isn't one.
struct Page {
    size_t count = 0, total = 0;
};
using Sites = std::vector<std::pair<std::string, std::string>>;  // ids and names
bool ReadUnifiSites(const std::string& body, Sites& out, Page& page, std::string& error);
bool ReadUnifiDevices(const std::string& body, std::vector<Listed>& out, Page& page, std::string& error);
// What one device is connected to, and how, if it has only one port in use.
bool ReadUnifiUplink(const std::string& body, Listed& device);
bool ReadUnifiClients(const std::string& body, std::vector<Listed>& out, Page& page, std::string& error);
bool ReadOmadaToken(const std::string& body, std::string& token, std::string& error);
bool ReadOmadaSites(const std::string& body, Sites& out, Page& page, std::string& error);
bool ReadOmadaDevices(const std::string& body, std::vector<Listed>& out, Page& page, std::string& error);
// The same of several devices, for what their list doesn't say.
bool ReadOmadaUplinks(const std::string& body, std::vector<Listed>& devices);
// What one access point is connected to, from what is said of its cable or, for a mesh, of itself.
void ReadOmadaApUplink(const Json& result, Listed& device);
// `mac` is on `port` of the switch `key`.
struct Wire {
    std::string key, mac, port;
    int vlan = 0;
};
// What one switch is connected to, and what is on its ports: from its statistics, or its LLDP neighbours.
void ReadOmadaSwitch(const Json& result, Listed& device, std::vector<Wire>& wires);
bool ReadOmadaClients(const std::string& body, std::vector<Listed>& out, Page& page, std::string& error);

// Asks a controller something: gives the answer's status and body, or false with why.
using Ask = std::function<bool(const std::string& method, const std::string& path, const std::string& headers,
                               const std::string& body, int& status, std::string& answer, std::string& error)>;
// All its devices and clients. `secret` is what secretFrom names.
bool ReadController(const Controller& controller, const std::string& secret, const Ask& ask, Report& report, std::string& error);

// HTTPS to one server, whose certificate is either trusted by Windows or the one with the fingerprint given. It is
// checked before anything is sent, on every connection.
class PinnedHttps {
public:
    PinnedHttps(std::string host, int port, std::string fingerprint);
    ~PinnedHttps();
    PinnedHttps(const PinnedHttps&) = delete;
    PinnedHttps& operator=(const PinnedHttps&) = delete;
    // Looks at the certificate, sending nothing of the user's. False with why: `untrusted` gets its fingerprint if that
    // is what is wrong.
    bool Check(std::string& untrusted, std::string& error);
    bool Request(const std::string& method, const std::string& path, const std::string& headers, const std::string& body,
                 int& status, std::string& answer, std::string& error);
    void Stop();  // from any thread: ends what is under way, and all that comes after

private:
    bool Send(const std::string& method, const std::string& path, const std::string& headers, const std::string& body, bool lenient,
              const std::string& mustBe, std::string* fingerprint, int& status, std::string& answer, unsigned long& code);
    std::string host_, fingerprint_;
    int port_;
    bool pinned_ = false;
    void* stop_;  // an event
};

}  // namespace tn::netmap
