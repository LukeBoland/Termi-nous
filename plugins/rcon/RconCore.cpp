#include "RconCore.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "SecretVault.h"
#include "Timezone.h"

namespace tn::rcon {

namespace {

void PutLe32(std::string& out, int32_t v) {
    const uint32_t u = static_cast<uint32_t>(v);
    out.push_back(static_cast<char>(u & 0xFFu));
    out.push_back(static_cast<char>((u >> 8) & 0xFFu));
    out.push_back(static_cast<char>((u >> 16) & 0xFFu));
    out.push_back(static_cast<char>((u >> 24) & 0xFFu));
}

int32_t GetLe32(const char* p) {
    const uint32_t u = static_cast<uint8_t>(p[0]) | (static_cast<uint32_t>(static_cast<uint8_t>(p[1])) << 8) |
                       (static_cast<uint32_t>(static_cast<uint8_t>(p[2])) << 16) |
                       (static_cast<uint32_t>(static_cast<uint8_t>(p[3])) << 24);
    return static_cast<int32_t>(u);
}

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ValidHostName(const std::string& h) {
    if (h.empty() || h.size() > 255 || h[0] == '-') return false;
    if (h.front() == '[') {
        if (h.back() != ']' || h.size() < 4) return false;
        return std::all_of(h.begin() + 1, h.end() - 1, [](char c) {
            return std::isxdigit(static_cast<unsigned char>(c)) || c == ':' || c == '.' || c == '%';
        });
    }
    return std::all_of(h.begin(), h.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_';
    });
}

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

}  // namespace

std::string EncodePacket(int32_t id, int32_t type, const std::string& body) {
    const size_t clipped = std::min(body.size(), kMaxPacketSize - 10);
    const int32_t length = static_cast<int32_t>(10 + clipped);
    std::string out;
    out.reserve(static_cast<size_t>(length) + 4);
    PutLe32(out, length);
    PutLe32(out, id);
    PutLe32(out, type);
    out.append(body.data(), clipped);
    out.push_back('\0');
    out.push_back('\0');
    return out;
}

bool PacketDecoder::Feed(const char* data, size_t size, std::vector<Packet>& out) {
    if (failed_) return false;
    if (data && size > 0) {
        if (buf_.size() + size > kMaxPacketSize * 2) {
            failed_ = true;
            error_ = "RCON receive buffer exceeded limit.";
            buf_.clear();
            return false;
        }
        buf_.append(data, size);
    }
    size_t pos = 0;
    while (buf_.size() - pos >= 4) {
        const int32_t len = GetLe32(buf_.data() + pos);
        if (len < 10 || static_cast<size_t>(len) > kMaxPacketSize) {
            failed_ = true;
            error_ = "Invalid RCON packet length (" + std::to_string(len) + ").";
            buf_.clear();
            return false;
        }
        const size_t total = static_cast<size_t>(len) + 4;
        if (buf_.size() - pos < total) break;
        Packet p;
        p.id = GetLe32(buf_.data() + pos + 4);
        p.type = GetLe32(buf_.data() + pos + 8);
        const size_t bodyLen = static_cast<size_t>(len) - 10;
        p.body.assign(buf_.data() + pos + 12, bodyLen);
        // Trim any stray trailing NULs inside the payload.
        while (!p.body.empty() && p.body.back() == '\0') p.body.pop_back();
        out.push_back(std::move(p));
        pos += total;
    }
    if (pos > 0) buf_.erase(0, pos);
    return true;
}

std::string TranslateGameColors(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 32);
    bool styled = false;
    for (size_t i = 0; i < text.size(); ++i) {
        if (static_cast<unsigned char>(text[i]) == 0xC2 && i + 2 < text.size() &&
            static_cast<unsigned char>(text[i + 1]) == 0xA7) {
            const char code = static_cast<char>(std::tolower(static_cast<unsigned char>(text[i + 2])));
            // Extended hex colour format: §x§R§R§G§G§B§B
            if (code == 'x' && i + 2 + 18 < text.size()) {
                int hex[6] = {};
                bool ok = true;
                for (int k = 0; k < 6; ++k) {
                    const size_t at = i + 3 + static_cast<size_t>(k) * 3;
                    if (static_cast<unsigned char>(text[at]) != 0xC2 ||
                        static_cast<unsigned char>(text[at + 1]) != 0xA7) {
                        ok = false;
                        break;
                    }
                    hex[k] = HexDigit(text[at + 2]);
                    if (hex[k] < 0) {
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    char seq[32];
                    snprintf(seq, sizeof(seq), "\x1b[38;2;%d;%d;%dm", hex[0] * 16 + hex[1], hex[2] * 16 + hex[3],
                             hex[4] * 16 + hex[5]);
                    out += seq;
                    styled = true;
                    i += 20;
                    continue;
                }
            }
            const char* ansi = nullptr;
            switch (code) {
                case '0': ansi = "\x1b[30m"; break;        // black
                case '1': ansi = "\x1b[34m"; break;        // dark blue
                case '2': ansi = "\x1b[32m"; break;        // dark green
                case '3': ansi = "\x1b[36m"; break;        // dark aqua
                case '4': ansi = "\x1b[31m"; break;        // dark red
                case '5': ansi = "\x1b[35m"; break;        // dark purple
                case '6': ansi = "\x1b[33m"; break;        // gold
                case '7': ansi = "\x1b[37m"; break;        // gray
                case '8': ansi = "\x1b[90m"; break;        // dark gray
                case '9': ansi = "\x1b[94m"; break;        // blue
                case 'a': ansi = "\x1b[92m"; break;        // green
                case 'b': ansi = "\x1b[96m"; break;        // aqua
                case 'c': ansi = "\x1b[91m"; break;        // red
                case 'd': ansi = "\x1b[95m"; break;        // light purple
                case 'e': ansi = "\x1b[93m"; break;        // yellow
                case 'f': ansi = "\x1b[97m"; break;        // white
                case 'l': ansi = "\x1b[1m"; break;         // bold
                case 'm': ansi = "\x1b[9m"; break;         // strikethrough
                case 'n': ansi = "\x1b[4m"; break;         // underline
                case 'o': ansi = "\x1b[3m"; break;         // italic
                case 'r': ansi = "\x1b[0m"; break;         // reset
                case 'k': ansi = ""; break;                // obfuscated: strip marker
                default: break;
            }
            if (ansi) {
                out += ansi;
                styled = (code != 'r');
                i += 2;
                continue;
            }
        }
        out.push_back(text[i]);
    }
    if (styled) out += "\x1b[0m";
    return out;
}

int DefaultPortForGame(const std::string& game) {
    const std::string g = LowerAscii(game);
    if (g == "source" || g == "cs2" || g == "factorio" || g == "ark") return 27015;
    return 25575;
}

std::string ValidateRconServer(const RconServer& s) {
    auto control = [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; };
    if (s.name.empty()) return "Enter a name.";
    if (s.name.size() > 100 || std::any_of(s.name.begin(), s.name.end(), control))
        return "The name is too long or has characters that can't be used.";
    if (s.host.empty()) return "Enter the server's host name or IP address.";
    if (!ValidHostName(s.host))
        return "The host must be a host name or IP address (IPv6 in brackets), without spaces.";
    if (s.port < 1 || s.port > 65535) return "The port must be between 1 and 65535.";
    if (std::string bad = ValidateCredentialRef(s.passwordFrom); !bad.empty()) return bad;
    if (!ValidateTimezone(s.timezone))
        return "The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.";
    return {};
}

Json RconServerToJson(const RconServer& s) {
    Json j = Json::MakeObject();
    j.set("name", s.name);
    j.set("host", s.host);
    j.set("port", s.port);
    if (!s.game.empty() && s.game != "minecraft") j.set("game", s.game);
    if (!s.passwordFrom.empty()) j.set("passwordFrom", s.passwordFrom);
    if (!s.colorCodes) j.set("colorCodes", false);
    if (s.production) j.set("production", true);
    if (!s.timezone.empty()) j.set("timezone", s.timezone);
    return j;
}

std::vector<RconServer> LoadRconServers(const Json& list, std::vector<std::string>* warnings) {
    std::vector<RconServer> out;
    for (size_t i = 0; list.isArray() && i < list.size(); ++i) {
        const Json& j = list.at(i);
        if (!j.isObject()) continue;
        RconServer s;
        s.host = j["host"].asString();
        s.name = j["name"].asString(s.host);
        s.game = LowerAscii(j["game"].asString("minecraft"));
        s.port = j["port"].asInt(DefaultPortForGame(s.game));
        s.passwordFrom = j["passwordFrom"].asString();
        s.colorCodes = j["colorCodes"].asBool(true);
        s.production = j["production"].asBool(false);
        s.timezone = j["timezone"].asString();
        std::string err = ValidateRconServer(s);
        if (err.empty() && std::any_of(out.begin(), out.end(), [&](const RconServer& o) { return o.name == s.name; }))
            err = "The name is used more than once.";
        if (!err.empty()) {
            if (warnings) warnings->push_back("RCON server " + s.name + " was skipped: " + err);
            continue;
        }
        out.push_back(std::move(s));
    }
    return out;
}

}  // namespace tn::rcon
