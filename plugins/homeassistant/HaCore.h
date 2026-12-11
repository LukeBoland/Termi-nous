// Home Assistant dashboard configuration ("homeAssistantDashboards" in settings.json), strict URL validation,
// Lovelace dashboard URL construction, and Home Assistant REST API state/service JSON helpers.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Json.h"

namespace tn::ha {

// A saved Home Assistant dashboard under "homeAssistantDashboards" in settings.json.
// Supports either a direct Long-Lived Access Token (`token`) saved in settings.json or an optional
// Secret Vault / Credential Manager / password manager reference (`tokenFrom`).
struct HaDashboard {
    std::string name;
    std::string url;                      // e.g. "http://homeassistant.local:8123" or "https://ha.example.com"
    std::string dashboardPath = "/lovelace/0";
    std::string token;                    // optional direct Long-Lived Access Token saved in settings.json
    std::string tokenFrom;                // optional credential reference (vault:/cred:/manager) for Quick Control
    bool kioskMode = false;               // appends ?kiosk (or &kiosk) to the dashboard URL
    bool production = false;
    std::string timezone;

    bool operator==(const HaDashboard&) const = default;
};

struct HaUrlParts {
    bool https = false;
    std::string host;
    uint16_t port = 80;
    std::string basePath;  // empty or starts with '/' and has no trailing '/'
};

struct HaEntity {
    std::string entityId;
    std::string domain;
    std::string friendlyName;
    std::string state;
    std::string unit;
    std::string lastChanged;

    bool operator==(const HaEntity&) const = default;
};

// Parses an http:// or https:// base URL into WinHTTP-friendly parts. Rejects other schemes, credentials in URL,
// whitespace, control chars, or invalid ports.
bool ParseUrlComponents(const std::string& url, HaUrlParts& out, std::string* error = nullptr);

// Removes trailing slashes from a base URL.
std::string NormalizeBaseUrl(const std::string& url);

// Builds the full Lovelace dashboard URL from a validated HaDashboard.
std::string BuildDashboardUrl(const HaDashboard& d);

// Validates a dashboard entry; returns empty string if valid, or a user-facing reason if not.
std::string ValidateHaDashboard(const HaDashboard& d);

Json HaDashboardToJson(const HaDashboard& d);
std::vector<HaDashboard> LoadHaDashboards(const Json& list, std::vector<std::string>* warnings = nullptr);

// --- Home Assistant REST API helpers ---

std::string ParseHaEntityDomain(const std::string& entityId);
bool ValidateHaEntityId(const std::string& entityId);
bool IsControllableDomain(const std::string& domain);

// Maps a UI action ("toggle", "on", "off") to the appropriate Home Assistant service name for `domain`.
// Returns empty string if the action is not applicable to `domain`.
std::string ServiceForAction(const std::string& domain, const std::string& action);

// Builds the JSON request body `{"entity_id":"<id>"}` for POST /api/services/<domain>/<service>.
std::string BuildHaServicePayload(const std::string& entityId);

// Parses the JSON array returned by GET /api/states into sorted HaEntity rows.
std::vector<HaEntity> ParseHaStates(const std::string& jsonText, std::string* error = nullptr);

}  // namespace tn::ha
