// Source RCON (Valve Source, Minecraft Java, Factorio, CS2, Ark, Palworld, etc.) portable protocol codec,
// game colour-code translator, and saved RCON server configuration ("rconServers" in settings.json).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "Json.h"

namespace tn::rcon {

// Source RCON packet types (little-endian int32 on the wire).
enum PacketType : int32_t {
    kResponseValue = 0,
    kExecCommand = 2,
    kAuthResponse = 2,
    kAuth = 3,
};

// Maximum accepted RCON packet body size (1 MiB) so malformed or hostile servers can never exhaust memory.
constexpr size_t kMaxPacketSize = 1024 * 1024;

struct Packet {
    int32_t id = 0;
    int32_t type = 0;
    std::string body;
    bool operator==(const Packet&) const = default;
};

// Encodes one Source RCON packet: [int32 length][int32 id][int32 type][body\0][\0].
std::string EncodePacket(int32_t id, int32_t type, const std::string& body);

// Streaming TCP decoder: feed incoming bytes and drain complete Packet structs.
// Sets error() if the peer sends an invalid length (< 10 or > kMaxPacketSize).
class PacketDecoder {
public:
    bool Feed(const char* data, size_t size, std::vector<Packet>& out);
    bool failed() const { return failed_; }
    const std::string& error() const { return error_; }
    void Reset() { buf_.clear(); failed_ = false; error_.clear(); }

private:
    std::string buf_;
    bool failed_ = false;
    std::string error_;
};

// Translates Minecraft / game section-sign (§, UTF-8 0xC2 0xA7) colour and formatting codes into ANSI SGR sequences.
std::string TranslateGameColors(const std::string& text);

// A saved game server under "rconServers" in settings.json. Passwords are never saved in settings.json; they come
// from `passwordFrom` (Secret Vault, Credential Manager, or password manager) or are asked for on connect.
struct RconServer {
    std::string name;
    std::string host;
    int port = 25575;           // 25575 (Minecraft/Palworld), 27015 (Source/CS2/Factorio)
    std::string game = "minecraft";  // "minecraft", "source", "factorio", "other"
    std::string passwordFrom;   // "vault:<name>", "cred:<target>", password manager ref, or empty to ask
    bool colorCodes = true;     // translate § colour codes to ANSI colours
    bool production = false;
    std::string timezone;

    bool operator==(const RconServer&) const = default;
};

// Default RCON port for a game preset.
int DefaultPortForGame(const std::string& game);

// Validates a server entry; returns empty string if valid, or a user-facing reason if not.
std::string ValidateRconServer(const RconServer& s);
Json RconServerToJson(const RconServer& s);
std::vector<RconServer> LoadRconServers(const Json& list, std::vector<std::string>* warnings = nullptr);

}  // namespace tn::rcon
