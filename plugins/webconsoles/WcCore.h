// Web Consoles: saved web pages ("webConsoles" in settings.json) for quick access to the management pages of
// routers, NAS boxes, hypervisors, iLO/iDRAC and the like. Address checks, the settings format, and the rules for
// when an untrusted server certificate is accepted.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Json.h"

namespace tn::wc {

// The settings.json key the pages are saved under, and the one that turns off accepting untrusted certificates from
// servers on the local network (true, the default, accepts them).
inline constexpr char kSettingsKey[] = "webConsoles";
inline constexpr char kAcceptLocalNetworkKey[] = "webConsolesAcceptLocalNetworkCertificates";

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

// Whether a host is on the local network, by its name or address alone (nothing is looked up): loopback, private
// IPv4 (10/8, 172.16/12, 192.168/16), link-local (169.254/16, fe80::/10), unique local IPv6 (fc00::/7), and names
// that only exist on a local network (one label such as "nas", localhost, .local, .lan, .home.arpa, .internal,
// .localdomain). `host` as ParseUrl gives it: lower case, IPv6 without brackets.
bool IsLocalNetworkHost(const std::string& host);

enum class CertificateDecision {
    Refuse,           // the browser's usual refusal
    LocalNetwork,     // accepted without a warning, only a note: page and server are on the local network (unless turned off)
    AllowedByPage,    // accepted because the page allows its own server's certificate; the toolbar says so
};

// What to do about a certificate Windows doesn't trust for a request to `requestUri` from `page`'s pane: accept it
// for an https address on the local network (when `acceptLocalNetwork`), or on the page's own host and port when the
// page allows it.
CertificateDecision DecideUntrustedCertificate(const WebConsole& page, const std::string& requestUri,
                                               bool acceptLocalNetwork = true);

// The file name a page's favicon is cached under: from its address, so renaming the page keeps it, and two pages
// with one address share it. 16 hex digits and ".png".
std::string FaviconFileName(const WebConsole& page);

}  // namespace tn::wc
