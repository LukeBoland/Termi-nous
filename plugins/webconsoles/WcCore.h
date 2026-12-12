// Web Consoles: saved web pages ("webConsoles" in settings.json) for quick access to the management pages of
// routers, NAS boxes, hypervisors, iLO/iDRAC and the like. Address checks, the settings format, moving over the
// old Home Assistant dashboards, and the rule for when an untrusted server certificate may be accepted.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Json.h"

namespace tn::wc {

// The settings.json key the pages are saved under, and the one the Home Assistant plugin used before.
inline constexpr char kSettingsKey[] = "webConsoles";
inline constexpr char kLegacySettingsKey[] = "homeAssistantDashboards";

struct WebConsole {
    std::string name;
    std::string url;  // the page to open, http:// or https://, with any path and query
    bool production = false;
    std::string timezone;
    // Accept this page's own server's certificate even when Windows doesn't trust it (self-signed, expired, wrong
    // name). Only the page's host and port are excused, never other servers the page loads from.
    bool acceptUntrustedCertificate = false;

    bool operator==(const WebConsole&) const = default;
};

struct UrlParts {
    bool https = false;
    std::string host;  // lower case; an IPv6 address without its brackets
    uint16_t port = 80;
};

// Splits an http:// or https:// address into its parts. Refuses other schemes, user names or passwords in the
// address, spaces, control characters and bad ports.
bool ParseUrl(const std::string& url, UrlParts& out, std::string* error = nullptr);

// The address with surrounding spaces removed.
std::string NormalizeUrl(const std::string& url);

// Empty if the page can be saved, otherwise why not.
std::string ValidateWebConsole(const WebConsole& page);

Json WebConsoleToJson(const WebConsole& page);
std::vector<WebConsole> LoadWebConsoles(const Json& list, std::vector<std::string>* warnings = nullptr);

// Turns the old "homeAssistantDashboards" list into pages: the base address, dashboard path and kiosk option
// become one address. Access tokens aren't carried over.
std::vector<WebConsole> MigrateHomeAssistantDashboards(const Json& list, std::vector<std::string>* warnings = nullptr);

// Whether a certificate error for `requestUri` may be ignored for `page`: only when the page allows it, and only
// for an https address on the page's own host and port.
bool MayAcceptUntrustedCertificate(const WebConsole& page, const std::string& requestUri);

}  // namespace tn::wc
