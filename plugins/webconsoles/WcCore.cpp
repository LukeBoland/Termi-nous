#include "WcCore.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "Timezone.h"

namespace tn::wc {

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

// Adds the page to `out` unless it is invalid or its name is taken.
void AddChecked(WebConsole page, std::vector<WebConsole>& out, std::vector<std::string>* warnings) {
    if (page.name.empty() && !page.url.empty()) page.name = page.url;
    const std::string err = ValidateWebConsole(page);
    if (!err.empty()) {
        if (warnings) warnings->push_back("Skipped web console \"" + page.name + "\": " + err);
        return;
    }
    for (const WebConsole& existing : out) {
        if (existing.name == page.name) {
            if (warnings) warnings->push_back("Skipped a second web console called \"" + page.name + "\".");
            return;
        }
    }
    out.push_back(std::move(page));
}

}  // namespace

bool ParseUrl(const std::string& raw, UrlParts& out, std::string* error) {
    out = {};
    const std::string url = Trim(raw);
    if (url.empty()) {
        if (error) *error = "Enter the page's address (such as https://192.168.1.1).";
        return false;
    }
    if (HasWhitespaceOrControl(url)) {
        if (error) *error = "The address can't contain spaces or control characters.";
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
        if (error) *error = "The address must start with http:// or https://.";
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
        if (error) *error = "The address is missing a host name.";
        return false;
    }
    if (authority.find('@') != std::string::npos) {
        if (error) *error = "Don't put a user name or password in the address; sign in on the page instead.";
        return false;
    }

    std::string host;
    if (authority.front() == '[') {
        const size_t close = authority.find(']');
        if (close == std::string::npos || close == 1) {
            if (error) *error = "The IPv6 address in brackets isn't complete.";
            return false;
        }
        host = authority.substr(1, close - 1);
        if (close + 1 < authority.size()) {
            if (authority[close + 1] != ':') {
                if (error) *error = "Only a :port can follow an IPv6 address in brackets.";
                return false;
            }
            const std::string portStr = authority.substr(close + 2);
            if (portStr.empty() || portStr.size() > 5) {
                if (error) *error = "The port in the address isn't a number.";
                return false;
            }
            for (char c : portStr) {
                if (c < '0' || c > '9') {
                    if (error) *error = "The port in the address isn't a number.";
                    return false;
                }
            }
            const int p = std::atoi(portStr.c_str());
            if (p < 1 || p > 65535) {
                if (error) *error = "The port must be between 1 and 65535.";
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
                if (error) *error = "The port in the address isn't a number.";
                return false;
            }
            for (char c : portStr) {
                if (c < '0' || c > '9') {
                    if (error) *error = "The port in the address isn't a number.";
                    return false;
                }
            }
            const int p = std::atoi(portStr.c_str());
            if (p < 1 || p > 65535) {
                if (error) *error = "The port must be between 1 and 65535.";
                return false;
            }
            out.port = static_cast<uint16_t>(p);
        } else {
            host = authority;
        }
    }

    if (host.empty()) {
        if (error) *error = "The address is missing a host name.";
        return false;
    }
    for (unsigned char c : host) {
        if (!(std::isalnum(c) || c == '.' || c == '-' || c == ':' || c == '_')) {
            if (error) *error = "The host name contains a character it can't have.";
            return false;
        }
    }
    out.host = ToLowerAscii(host);

    return true;
}

std::string NormalizeUrl(const std::string& url) { return Trim(url); }

std::string ValidateWebConsole(const WebConsole& page) {
    if (page.name.empty()) return "Give this web console a name.";
    if (HasControlChars(page.name)) return "The name can't contain control characters.";
    UrlParts parts;
    std::string urlErr;
    if (!ParseUrl(page.url, parts, &urlErr)) return urlErr;
    if (page.acceptUntrustedCertificate && !parts.https)
        return "Only an https:// address has a certificate to accept.";
    if (!page.timezone.empty() && !ValidateTimezone(page.timezone))
        return "The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.";
    return {};
}

Json WebConsoleToJson(const WebConsole& page) {
    Json o = Json::MakeObject();
    o.set("name", Json(page.name));
    o.set("url", Json(NormalizeUrl(page.url)));
    if (page.acceptUntrustedCertificate) o.set("acceptUntrustedCertificate", Json(true));
    if (page.production) o.set("production", Json(true));
    if (!page.timezone.empty()) o.set("timezone", Json(page.timezone));
    return o;
}

std::vector<WebConsole> LoadWebConsoles(const Json& list, std::vector<std::string>* warnings) {
    std::vector<WebConsole> out;
    if (list.isNull()) return out;
    if (!list.isArray()) {
        if (warnings) warnings->push_back("\"webConsoles\" in settings.json should be a list.");
        return out;
    }
    for (size_t i = 0; i < list.size(); ++i) {
        const Json& item = list.at(i);
        if (!item.isObject()) {
            if (warnings) warnings->push_back("Skipped a web console entry that isn't an object.");
            continue;
        }
        WebConsole page;
        page.name = item["name"].asString();
        page.url = NormalizeUrl(item["url"].asString());
        page.acceptUntrustedCertificate = item["acceptUntrustedCertificate"].asBool(false);
        page.production = item["production"].asBool(false);
        page.timezone = item["timezone"].asString();
        AddChecked(std::move(page), out, warnings);
    }
    return out;
}

namespace {

bool EndsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// "a.b.c.d" with each part 0-255, as four numbers.
bool ParseIpv4(const std::string& s, int out[4]) {
    size_t pos = 0;
    for (int i = 0; i < 4; ++i) {
        size_t end = i < 3 ? s.find('.', pos) : s.size();
        if (end == std::string::npos || end == pos || end - pos > 3) return false;
        int value = 0;
        for (size_t k = pos; k < end; ++k) {
            if (s[k] < '0' || s[k] > '9') return false;
            value = value * 10 + (s[k] - '0');
        }
        if (value > 255) return false;
        out[i] = value;
        pos = end + 1;
    }
    return true;
}

bool IsLocalIpv4(const int a[4]) {
    return a[0] == 127 || a[0] == 10 || (a[0] == 172 && a[1] >= 16 && a[1] <= 31) || (a[0] == 192 && a[1] == 168) ||
           (a[0] == 169 && a[1] == 254);
}

}  // namespace

bool IsLocalNetworkHost(const std::string& rawHost) {
    const std::string host = ToLowerAscii(rawHost);
    if (host.empty()) return false;
    int v4[4];
    if (ParseIpv4(host, v4)) return IsLocalIpv4(v4);
    if (host.find(':') != std::string::npos) {  // IPv6
        if (host == "::1") return true;
        const std::string mapped = "::ffff:";
        if (host.rfind(mapped, 0) == 0) return ParseIpv4(host.substr(mapped.size()), v4) && IsLocalIpv4(v4);
        const size_t colon = host.find(':');
        if (colon == 0 || colon > 4) return false;
        unsigned first = 0;
        for (size_t i = 0; i < colon; ++i) {
            const char c = host[i];
            if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
            first = first * 16 + static_cast<unsigned>(std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : c - 'a' + 10);
        }
        return (first & 0xFE00) == 0xFC00 || (first & 0xFFC0) == 0xFE80;
    }
    // A name made only of digits and dots that isn't an address (such as 1.2.3) is refused, as browsers read it oddly.
    if (host.find_first_not_of("0123456789.") == std::string::npos) return false;
    std::string name = host;
    if (!name.empty() && name.back() == '.') name.pop_back();
    if (name.empty() || name.front() == '.') return false;
    if (name.find('.') == std::string::npos) return true;  // "nas", "localhost": only an intranet can resolve these
    for (const char* suffix : {".localhost", ".local", ".lan", ".home.arpa", ".internal", ".localdomain"})
        if (EndsWith(name, suffix)) return true;
    return false;
}

CertificateDecision DecideUntrustedCertificate(const WebConsole& page, const std::string& requestUri,
                                               bool acceptLocalNetwork) {
    UrlParts request;
    if (!ParseUrl(requestUri, request) || !request.https) return CertificateDecision::Refuse;
    UrlParts own;
    if (!ParseUrl(page.url, own)) return CertificateDecision::Refuse;
    // For a page on the local network itself, not for one on the internet that asks for something from here.
    if (acceptLocalNetwork && IsLocalNetworkHost(request.host) && IsLocalNetworkHost(own.host))
        return CertificateDecision::LocalNetwork;
    if (!page.acceptUntrustedCertificate || !own.https) return CertificateDecision::Refuse;
    return own.host == request.host && own.port == request.port ? CertificateDecision::AllowedByPage
                                                                 : CertificateDecision::Refuse;
}

std::string FaviconFileName(const WebConsole& page) {
    uint64_t hash = 14695981039346656037ull;  // FNV-1a
    for (unsigned char c : NormalizeUrl(page.url)) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    static const char kHex[] = "0123456789abcdef";
    std::string name(16, '0');
    for (int i = 15; i >= 0; --i, hash >>= 4) name[static_cast<size_t>(i)] = kHex[hash & 0xF];
    return name + ".png";
}

}  // namespace tn::wc
