#include "HaCore.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "SecretVault.h"
#include "Timezone.h"

namespace tn::ha {

namespace {

bool HasControlChars(const std::string& s) {
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F) return true;
    }
    return false;
}

bool HasWhitespaceOrControl(const std::string& s) {
    for (unsigned char c : s) {
        if (c <= 0x20 || c == 0x7F) return true;
    }
    return false;
}

std::string ToLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Trim(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}

}  // namespace

bool ParseUrlComponents(const std::string& raw, HaUrlParts& out, std::string* error) {
    out = {};
    const std::string url = Trim(raw);
    if (url.empty()) {
        if (error) *error = "Enter a Home Assistant URL (such as http://homeassistant.local:8123).";
        return false;
    }
    if (HasWhitespaceOrControl(url)) {
        if (error) *error = "The URL cannot contain spaces or control characters.";
        return false;
    }

    size_t pos = 0;
    const std::string lower = ToLowerAscii(url);
    if (lower.rfind("https://", 0) == 0) {
        out.https = true;
        out.port = 443;
        pos = 8;
    } else if (lower.rfind("http://", 0) == 0) {
        out.https = false;
        out.port = 80;
        pos = 7;
    } else {
        if (error) *error = "Home Assistant URLs must start with http:// or https://.";
        return false;
    }

    const size_t slash = url.find('/', pos);
    const size_t query = url.find('?', pos);
    const size_t hash = url.find('#', pos);
    size_t authorityEnd = url.size();
    if (slash != std::string::npos) authorityEnd = std::min(authorityEnd, slash);
    if (query != std::string::npos) authorityEnd = std::min(authorityEnd, query);
    if (hash != std::string::npos) authorityEnd = std::min(authorityEnd, hash);

    const std::string authority = url.substr(pos, authorityEnd - pos);
    if (authority.empty()) {
        if (error) *error = "The URL is missing a hostname.";
        return false;
    }
    if (authority.find('@') != std::string::npos) {
        if (error) *error = "Do not put usernames or passwords in the URL; use a Long-Lived Access Token instead.";
        return false;
    }

    std::string host;
    if (authority.front() == '[') {
        const size_t close = authority.find(']');
        if (close == std::string::npos || close == 1) {
            if (error) *error = "Invalid IPv6 host in URL.";
            return false;
        }
        host = authority.substr(1, close - 1);
        if (close + 1 < authority.size()) {
            if (authority[close + 1] != ':') {
                if (error) *error = "Invalid port syntax after IPv6 address.";
                return false;
            }
            const std::string portStr = authority.substr(close + 2);
            if (portStr.empty() || portStr.size() > 5) {
                if (error) *error = "Invalid port number in URL.";
                return false;
            }
            for (char c : portStr) {
                if (c < '0' || c > '9') {
                    if (error) *error = "Invalid port number in URL.";
                    return false;
                }
            }
            const int p = std::atoi(portStr.c_str());
            if (p < 1 || p > 65535) {
                if (error) *error = "Port number must be between 1 and 65535.";
                return false;
            }
            out.port = static_cast<uint16_t>(p);
        }
    } else {
        const size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            if (authority.find(':') != colon) {
                if (error) *error = "Wrap IPv6 addresses in [brackets].";
                return false;
            }
            host = authority.substr(0, colon);
            const std::string portStr = authority.substr(colon + 1);
            if (portStr.empty() || portStr.size() > 5) {
                if (error) *error = "Invalid port number in URL.";
                return false;
            }
            for (char c : portStr) {
                if (c < '0' || c > '9') {
                    if (error) *error = "Invalid port number in URL.";
                    return false;
                }
            }
            const int p = std::atoi(portStr.c_str());
            if (p < 1 || p > 65535) {
                if (error) *error = "Port number must be between 1 and 65535.";
                return false;
            }
            out.port = static_cast<uint16_t>(p);
        } else {
            host = authority;
        }
    }

    if (host.empty()) {
        if (error) *error = "The URL is missing a hostname.";
        return false;
    }
    for (unsigned char c : host) {
        if (!(std::isalnum(c) || c == '.' || c == '-' || c == ':' || c == '_')) {
            if (error) *error = "The hostname contains an invalid character.";
            return false;
        }
    }
    out.host = host;

    if (authorityEnd < url.size() && url[authorityEnd] == '/') {
        const size_t pathEnd = std::min(query, hash);
        std::string path = url.substr(authorityEnd, pathEnd == std::string::npos ? std::string::npos
                                                                                 : pathEnd - authorityEnd);
        while (!path.empty() && path.back() == '/') path.pop_back();
        out.basePath = path;
    }
    return true;
}

std::string NormalizeBaseUrl(const std::string& url) {
    std::string out = Trim(url);
    while (out.size() > 8 && out.back() == '/') out.pop_back();
    return out;
}

std::string BuildDashboardUrl(const HaDashboard& d) {
    std::string base = NormalizeBaseUrl(d.url);
    std::string path = Trim(d.dashboardPath);
    if (path.empty()) {
        path = "/lovelace/0";
    } else if (path.front() != '/') {
        path = "/" + path;
    }
    std::string full = base + path;
    if (d.kioskMode) {
        const size_t hashPos = full.find('#');
        const std::string beforeHash = hashPos == std::string::npos ? full : full.substr(0, hashPos);
        const std::string hashPart = hashPos == std::string::npos ? std::string() : full.substr(hashPos);
        if (beforeHash.find("kiosk") == std::string::npos) {
            const char sep = (beforeHash.find('?') == std::string::npos) ? '?' : '&';
            full = beforeHash + sep + "kiosk" + hashPart;
        }
    }
    return full;
}

std::string ValidateHaDashboard(const HaDashboard& d) {
    if (d.name.empty()) return "Give this Home Assistant dashboard a name.";
    if (HasControlChars(d.name)) return "The dashboard name cannot contain control characters.";
    HaUrlParts parts;
    std::string urlErr;
    if (!ParseUrlComponents(d.url, parts, &urlErr)) return urlErr;
    const std::string path = Trim(d.dashboardPath);
    if (!path.empty()) {
        if (HasWhitespaceOrControl(path))
            return "The dashboard path cannot contain spaces or control characters.";
        if (path.find("://") != std::string::npos)
            return "The dashboard path should be relative (such as /lovelace/0), not a full URL.";
        if (path.find("..") != std::string::npos)
            return "The dashboard path cannot contain '..'.";
    }
    if (!d.token.empty() && HasWhitespaceOrControl(d.token)) {
        return "The Long-Lived Access Token cannot contain spaces or line breaks.";
    }
    if (!d.tokenFrom.empty()) {
        const std::string err = ValidateCredentialRef(d.tokenFrom);
        if (!err.empty()) return err;
    }
    if (!d.timezone.empty() && !ValidateTimezone(d.timezone)) {
        return "The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.";
    }
    return {};
}

Json HaDashboardToJson(const HaDashboard& d) {
    Json o = Json::MakeObject();
    o.set("name", Json(d.name));
    o.set("url", Json(NormalizeBaseUrl(d.url)));
    if (!d.dashboardPath.empty() && d.dashboardPath != "/lovelace/0")
        o.set("dashboardPath", Json(d.dashboardPath));
    if (!d.token.empty()) o.set("token", Json(d.token));
    if (!d.tokenFrom.empty()) o.set("tokenFrom", Json(d.tokenFrom));
    if (d.kioskMode) o.set("kioskMode", Json(true));
    if (d.production) o.set("production", Json(true));
    if (!d.timezone.empty()) o.set("timezone", Json(d.timezone));
    return o;
}

std::vector<HaDashboard> LoadHaDashboards(const Json& list, std::vector<std::string>* warnings) {
    std::vector<HaDashboard> out;
    if (list.isNull()) return out;
    if (!list.isArray()) {
        if (warnings) warnings->push_back("\"homeAssistantDashboards\" in settings.json should be a list.");
        return out;
    }
    for (size_t i = 0; i < list.size(); ++i) {
        const Json& item = list.at(i);
        if (!item.isObject()) {
            if (warnings) warnings->push_back("Skipped a Home Assistant dashboard entry that isn't an object.");
            continue;
        }
        HaDashboard d;
        d.name = item["name"].asString();
        d.url = NormalizeBaseUrl(item["url"].asString());
        d.dashboardPath = item["dashboardPath"].asString("/lovelace/0");
        if (d.dashboardPath.empty()) d.dashboardPath = "/lovelace/0";
        d.token = Trim(item["token"].asString());
        d.tokenFrom = item["tokenFrom"].asString();
        d.kioskMode = item["kioskMode"].asBool(false);
        d.production = item["production"].asBool(false);
        d.timezone = item["timezone"].asString();
        if (d.name.empty() && !d.url.empty()) d.name = d.url;
        const std::string err = ValidateHaDashboard(d);
        if (!err.empty()) {
            if (warnings) warnings->push_back("Skipped Home Assistant dashboard \"" + d.name + "\": " + err);
            continue;
        }
        bool dup = false;
        for (const HaDashboard& existing : out) {
            if (existing.name == d.name) {
                dup = true;
                break;
            }
        }
        if (dup) {
            if (warnings) warnings->push_back("Skipped duplicate Home Assistant dashboard \"" + d.name + "\".");
            continue;
        }
        out.push_back(std::move(d));
    }
    return out;
}

std::string ParseHaEntityDomain(const std::string& entityId) {
    const size_t dot = entityId.find('.');
    if (dot == std::string::npos || dot == 0) return {};
    return entityId.substr(0, dot);
}

bool ValidateHaEntityId(const std::string& entityId) {
    const size_t dot = entityId.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= entityId.size()) return false;
    if (entityId.find('.', dot + 1) != std::string::npos) return false;
    auto validPart = [](const std::string& s) {
        for (unsigned char c : s) {
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
        }
        return !s.empty();
    };
    return validPart(entityId.substr(0, dot)) && validPart(entityId.substr(dot + 1));
}

bool IsControllableDomain(const std::string& domain) {
    static const char* const kDomains[] = {
        "light", "switch", "fan", "cover", "lock", "climate", "media_player",
        "scene", "script", "automation", "input_boolean", "button", "vacuum", "humidifier",
    };
    for (const char* d : kDomains) {
        if (domain == d) return true;
    }
    return false;
}

std::string ServiceForAction(const std::string& domain, const std::string& action) {
    if (domain == "button") return (action == "toggle" || action == "on" || action == "press") ? "press" : "";
    if (domain == "scene") return (action == "toggle" || action == "on") ? "turn_on" : "";
    if (domain == "script") {
        if (action == "off") return "turn_off";
        if (action == "toggle" || action == "on") return "turn_on";
        return "";
    }
    if (domain == "lock") {
        if (action == "on") return "lock";
        if (action == "off") return "unlock";
        return "";
    }
    if (domain == "cover") {
        if (action == "on") return "open_cover";
        if (action == "off") return "close_cover";
        if (action == "toggle") return "toggle";
        return "";
    }
    if (domain == "vacuum") {
        if (action == "on") return "start";
        if (action == "off") return "return_to_base";
        return "";
    }
    if (domain == "light" || domain == "switch" || domain == "fan" || domain == "input_boolean" ||
        domain == "automation" || domain == "humidifier" || domain == "media_player") {
        if (action == "toggle") return "toggle";
        if (action == "on") return "turn_on";
        if (action == "off") return "turn_off";
        return "";
    }
    if (domain == "climate") {
        if (action == "on") return "turn_on";
        if (action == "off") return "turn_off";
        return "";
    }
    return {};
}

std::string BuildHaServicePayload(const std::string& entityId) {
    Json o = Json::MakeObject();
    o.set("entity_id", Json(entityId));
    return o.Dump(0);
}

std::vector<HaEntity> ParseHaStates(const std::string& jsonText, std::string* error) {
    std::vector<HaEntity> out;
    Json root;
    std::string parseErr;
    if (!Json::Parse(jsonText, root, &parseErr)) {
        if (error) *error = "Invalid JSON from Home Assistant: " + parseErr;
        return out;
    }
    if (!root.isArray()) {
        if (error) *error = "Expected a JSON array from /api/states.";
        return out;
    }
    out.reserve(root.size());
    for (size_t i = 0; i < root.size(); ++i) {
        const Json& item = root.at(i);
        if (!item.isObject()) continue;
        const std::string id = item["entity_id"].asString();
        if (!ValidateHaEntityId(id)) continue;
        HaEntity e;
        e.entityId = id;
        e.domain = ParseHaEntityDomain(id);
        e.state = item["state"].asString();
        e.lastChanged = item["last_changed"].asString();
        const Json& attrs = item["attributes"];
        if (attrs.isObject()) {
            e.friendlyName = attrs["friendly_name"].asString();
            e.unit = attrs["unit_of_measurement"].asString();
        }
        if (e.friendlyName.empty()) e.friendlyName = e.entityId;
        out.push_back(std::move(e));
    }
    std::sort(out.begin(), out.end(), [](const HaEntity& a, const HaEntity& b) {
        const bool ac = IsControllableDomain(a.domain);
        const bool bc = IsControllableDomain(b.domain);
        if (ac != bc) return ac > bc;
        return a.entityId < b.entityId;
    });
    return out;
}

}  // namespace tn::ha
