// SNMP, as much of it as asking devices what they are and what is connected to them takes: versions 2c and 3 (with MD5
// or SHA sign-in, and DES or AES-128 encryption), reading only.
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "Map.h"

namespace tn::netmap {

using Oid = std::vector<uint32_t>;
std::string OidText(const Oid& oid);

struct VarBind {
    Oid oid;
    uint8_t type = 5;     // the BER tag: 2 a number, 4 text, 6 an OID, 0x40 an address, 0x41-0x47 counters, 0x80-0x82 nothing there
    std::string bytes;    // of text and addresses
    int64_t number = 0;
    bool operator==(const VarBind&) const = default;
};

struct Pdu {
    uint8_t type = 0xA0;  // 0xA0 get, 0xA5 get-bulk, 0xA2 the answer, 0xA8 a report
    int32_t id = 0;
    int32_t status = 0, index = 0;  // of a get-bulk: how many aren't repeated, and how often the others are
    std::vector<VarBind> values;
    bool operator==(const Pdu&) const = default;
};

enum class Auth { None, Md5, Sha1, Sha256, Sha512 };
enum class Privacy { None, Des, Aes };

// The map's SNMP sign-in as saved: where its secrets are, never the secrets.
struct SnmpSettings {
    int version = 2;
    int port = 161;
    std::string communityFrom;
    std::string user;
    Auth auth = Auth::None;
    Privacy privacy = Privacy::None;
    std::string authFrom, privacyFrom;
    bool operator==(const SnmpSettings&) const = default;
    bool Set() const { return version == 3 ? !user.empty() : !communityFrom.empty(); }
};
SnmpSettings SnmpSettingsFromJson(const Json& saved, std::vector<std::string>* warnings = nullptr);
Json SnmpSettingsToJson(const SnmpSettings& settings);
std::string SnmpSettingsError(const SnmpSettings& settings);  // empty if nothing is wrong

struct SnmpLogin {
    int version = 2;  // 2 (2c) or 3
    std::string community;
    std::string user;
    Auth auth = Auth::None;
    Privacy privacy = Privacy::None;
    std::string authPassword, privacyPassword;
    void Wipe();
};

// The device's SNMP engine, as version 3 learns it, and the keys for it.
struct Engine {
    std::string id;
    int32_t boots = 0, time = 0;
    std::string authKey, privacyKey;
};

// The key of a password for one engine (RFC 3414, A.2); empty for a password under 8 characters.
std::string PasswordToKey(Auth auth, const std::string& password, const std::string& engineId);
bool MakeKeys(const SnmpLogin& login, Engine& engine, std::string& error);

std::string EncodeV2(const std::string& community, const Pdu& pdu);
bool DecodeV2(std::string_view message, const std::string& community, Pdu& pdu);
// `salt` is a number used once with the key.
std::string EncodeV3(const SnmpLogin& login, const Engine& engine, int32_t messageId, const Pdu& pdu, uint64_t salt);
enum class V3 { Ok, Bad, NotAuthentic };
// `from` gets the engine as the message names it. Authentic if signed with the login's key, when it has one: only a
// report may come without, and `signedMessage` says whether it did.
V3 DecodeV3(std::string_view message, const SnmpLogin& login, const Engine& engine, Pdu& pdu, int32_t& messageId, Engine& from,
            bool& signedMessage);

// What a device said about itself and its neighbours.
struct Neighbour {  // that names itself (LLDP or CDP)
    std::string port;  // of the device asked, that it is connected to
    std::string name, description, mac, address;
    Kind kind = Kind::Unknown;
    std::string farPort;  // its own, at the other end
    Medium medium = Medium::Unknown;
    int speed = 0;
    int vlan = 0;
    bool operator==(const Neighbour&) const = default;
};
struct Learned {  // the only address a switch has seen on a port
    std::string port, mac;
    Medium medium = Medium::Unknown;
    int speed = 0;
    int vlan = 0;
    bool operator==(const Learned&) const = default;
};
struct Facts {
    std::string name, description, mac;
    Kind kind = Kind::Unknown;
    std::vector<Neighbour> neighbours;
    std::vector<Learned> learned;
    std::vector<SeenPort> ports;  // all that a switch sees, and where
    std::map<std::string, std::string> addresses;  // of MAC addresses, from its ARP table
};
// The parts of the tree to ask for, and what was got from them.
const std::vector<Oid>& FactRoots();
// More of them for a TP-Link switch, by the sysObjectID it gives: its VLANs, which it may not have in the standard tables.
const std::vector<Oid>& VendorRoots(const std::vector<VarBind>& system);
Facts ReadFacts(const std::vector<VarBind>& values);
// What a kind of Ethernet runs over, by its number in IANA's list (IANA-MAU-MIB, dot3MauType); Unknown for those that
// say it of neither, such as 1000BASE-X.
Medium MediumOfMau(int64_t type);
// `addresses` is that of all the devices asked together: a switch knows the MAC addresses on its ports, and a router
// which address each has.
Report SnmpReport(int device, const Facts& facts, const std::map<std::string, std::string>& addresses);

// Asks a device for its facts. Blocks for up to some seconds, or until `stop`. False with why; true with an
// `error` if it answered only in part.
bool AskSnmp(const std::string& host, int port, const SnmpLogin& login, const std::atomic<bool>& stop, Facts& facts,
             std::string& error);

}  // namespace tn::netmap
