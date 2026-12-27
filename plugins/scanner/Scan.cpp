#include "Scan.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <windns.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <utility>

#include "ErrorLog.h"
#include "Utf.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "dnsapi.lib")
#pragma comment(lib, "winhttp.lib")

namespace tn::scan {

namespace {

constexpr DWORD kTimeoutMs = 700;  // for an answer from one port, or to a ping
constexpr DWORD kNameMs = 3000;    // for a name
constexpr DWORD kWebMs = 2000;     // for a web page, all in all
constexpr int kMostAsked = 100;    // ports of one computer asked for a web page: with more, something answers for them all

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool Digits(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); });
}

bool ParseNumber(const std::string& s, int most, int& out) {
    if (!Digits(s) || s.size() > 5) return false;
    out = std::atoi(s.c_str());
    return out <= most;
}

bool ParseAddress(const std::string& s, uint32_t& out) {
    uint32_t address = 0;
    size_t at = 0;
    for (int part = 0; part < 4; ++part) {
        const size_t dot = part < 3 ? s.find('.', at) : s.size();
        int n = 0;
        if (dot == std::string::npos || !ParseNumber(s.substr(at, dot - at), 255, n)) return false;
        address = address << 8 | static_cast<uint32_t>(n);
        at = dot + 1;
    }
    out = address;
    return true;
}

// What is between commas and spaces; a '-' may have spaces around it.
std::vector<std::string> Words(const std::string& text) {
    std::vector<std::string> out;
    bool joins = false;  // a '-' came last, so the next word goes on from it
    for (size_t i = 0; i < text.size();) {
        const auto separates = [&](char c) { return c == ',' || c == ';' || std::isspace(static_cast<unsigned char>(c)); };
        if (separates(text[i])) {
            if (text[i] == ',' || text[i] == ';') joins = false;
            ++i;
            continue;
        }
        size_t end = i;
        while (end < text.size() && !separates(text[end])) ++end;
        const std::string word = text.substr(i, end - i);
        if (!out.empty() && (joins || word[0] == '-') && (i == 0 || std::isspace(static_cast<unsigned char>(text[i - 1])))) out.back() += word;
        else out.push_back(word);
        joins = word.back() == '-';
        i = end;
    }
    return out;
}

// A name looked up in the DNS (and what Windows adds to it, such as the hosts file and mDNS), given up when `stop` is
// set. An address for DNS_TYPE_A, a name for DNS_TYPE_PTR; empty if there is none.
std::wstring Lookup(const std::wstring& name, WORD type, const std::atomic<bool>& stop) {
    const HANDLE answered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!answered) return {};
    DNS_QUERY_REQUEST request{};
    request.Version = DNS_QUERY_REQUEST_VERSION1;
    request.QueryName = name.c_str();
    request.QueryType = type;
    request.QueryOptions = DNS_QUERY_STANDARD;
    request.pQueryCompletionCallback = [](void* event, DNS_QUERY_RESULT*) { SetEvent(event); };
    request.pQueryContext = answered;
    DNS_QUERY_RESULT result{};
    result.Version = DNS_QUERY_RESULTS_VERSION1;
    DNS_QUERY_CANCEL cancel{};
    DNS_STATUS status = DnsQueryEx(&request, &result, &cancel);
    if (status == DNS_REQUEST_PENDING) {
        for (DWORD waited = 0; WaitForSingleObject(answered, 100) == WAIT_TIMEOUT;) {
            waited += 100;
            if (!stop && waited < kNameMs) continue;
            DnsCancelQuery(&cancel);
            WaitForSingleObject(answered, INFINITE);  // it is told of the cancelling at once
            break;
        }
        status = result.QueryStatus;
    }
    std::wstring out;
    for (const DNS_RECORDW* r = result.pQueryRecords; status == ERROR_SUCCESS && r && out.empty(); r = r->pNext) {
        if (r->wType != type) continue;
        if (type == DNS_TYPE_A) out = Utf8ToWide(AddressText(ntohl(r->Data.A.IpAddress)));
        else if (r->Data.PTR.pNameHost) out = r->Data.PTR.pNameHost;
    }
    if (result.pQueryRecords) DnsRecordListFree(result.pQueryRecords, DnsFreeRecordList);
    CloseHandle(answered);
    return out;
}

bool Pings(uint32_t address) {
    const HANDLE icmp = IcmpCreateFile();
    if (icmp == INVALID_HANDLE_VALUE) return false;
    char data[] = "Termi-nous";
    alignas(ICMP_ECHO_REPLY) char reply[sizeof(ICMP_ECHO_REPLY) + sizeof(data) + 64];
    const DWORD replies = IcmpSendEcho(icmp, htonl(address), data, sizeof(data), nullptr, reply, sizeof(reply), kTimeoutMs);
    IcmpCloseHandle(icmp);
    return replies > 0 && reinterpret_cast<const ICMP_ECHO_REPLY*>(reply)->Status == IP_SUCCESS;
}

// One request for a web page, on WinHTTP's threads.
struct Request {
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE closed = CreateEventW(nullptr, TRUE, FALSE, nullptr);  // WinHTTP is through with this
    std::atomic<DWORD> status{0};
    ~Request() {
        if (done) CloseHandle(done);
        if (closed) CloseHandle(closed);
    }
    static void CALLBACK Told(HINTERNET h, DWORD_PTR context, DWORD what, void*, DWORD) {
        auto* self = reinterpret_cast<Request*>(context);
        if (!self) return;
        if (what == WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE) {
            if (!WinHttpReceiveResponse(h, nullptr)) SetEvent(self->done);
        } else if (what == WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE) {
            DWORD status = 0, size = sizeof(status);
            WinHttpQueryHeaders(h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                                WINHTTP_NO_HEADER_INDEX);
            self->status = status;
            SetEvent(self->done);
        } else if (what == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) {
            SetEvent(self->done);
        } else if (what == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
            SetEvent(self->closed);
        }
    }
};

// The status a web server there gives "/", or 0 if none answers in time. Only the headers are read. The certificate
// isn't checked, for this request alone: nothing is sent but the request, and what comes back is only that it came.
DWORD WebStatus(const std::wstring& host, int port, bool https, const std::atomic<bool>& stop) {
    Request r;
    const HINTERNET session = WinHttpOpen(L"Termi-nous", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS,
                                          WINHTTP_FLAG_ASYNC);
    const HINTERNET connection = session ? WinHttpConnect(session, host.c_str(), static_cast<INTERNET_PORT>(port), 0) : nullptr;
    const HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", L"/", nullptr, WINHTTP_NO_REFERER,
                                                              WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0)
                                         : nullptr;
    if (request) {
        const auto set = [&](DWORD option, DWORD value) { return WinHttpSetOption(request, option, &value, sizeof(value)) != FALSE; };
        DWORD_PTR context = reinterpret_cast<DWORD_PTR>(&r);
        const bool told = r.done && r.closed && WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)) &&
                          WinHttpSetStatusCallback(request, Request::Told, WINHTTP_CALLBACK_FLAG_ALL_NOTIFICATIONS, 0) !=
                              WINHTTP_INVALID_STATUS_CALLBACK;
        const bool safe = set(WINHTTP_OPTION_DISABLE_FEATURE, WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION) &&
                          set(WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE, 16 * 1024);
        if (https) {
            set(WINHTTP_OPTION_SECURITY_FLAGS, SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                                                   SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE);
            WinHttpSetOption(request, WINHTTP_OPTION_CLIENT_CERT_CONTEXT, WINHTTP_NO_CLIENT_CERT_CONTEXT, 0);
        }
        if (told && safe && WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, context)) {
            for (DWORD waited = 0; waited < kWebMs && !stop && WaitForSingleObject(r.done, 50) == WAIT_TIMEOUT;) waited += 50;
        }
        WinHttpCloseHandle(request);
        if (told) WaitForSingleObject(r.closed, INFINITE);  // it is told of the closing at once
    }
    if (connection) WinHttpCloseHandle(connection);
    if (session) WinHttpCloseHandle(session);
    return r.status;
}

Web AskForPage(const std::string& host, int port, const std::atomic<bool>& stop) {
    const std::wstring wide = Utf8ToWide(host);
    const DWORD plain = WebStatus(wide, port, false, stop);
    // 400 is also how an HTTPS server answers one that didn't start with TLS.
    if (plain && plain != 400) return Web::Http;
    if (!stop && WebStatus(wide, port, true, stop)) return Web::Https;
    return plain ? Web::Http : stop ? Web::NotAsked : Web::No;
}

enum class Port { Silent, Closed, Open };

Port Connect(uint32_t address, int port) {
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return Port::Silent;
    // Asked once: Windows otherwise asks a closed port three times, for two seconds, before saying it is closed.
    TCP_INITIAL_RTO_PARAMETERS once{TCP_INITIAL_RTO_UNSPECIFIED_RTT, TCP_INITIAL_RTO_NO_SYN_RETRANSMISSIONS};
    DWORD bytes = 0;
    WSAIoctl(s, SIO_TCP_INITIAL_RTO, &once, sizeof(once), nullptr, 0, &bytes, nullptr, nullptr);
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(static_cast<u_short>(port));
    to.sin_addr.s_addr = htonl(address);
    Port answer = Port::Silent;
    if (connect(s, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0) {
        answer = Port::Open;
    } else if (WSAGetLastError() == WSAEWOULDBLOCK) {
        fd_set opened, failed;
        FD_ZERO(&opened);
        FD_ZERO(&failed);
        FD_SET(s, &opened);
        FD_SET(s, &failed);
        timeval wait{0, static_cast<long>(kTimeoutMs) * 1000};
        if (select(0, nullptr, &opened, &failed, &wait) > 0) {
            int why = 0, size = sizeof(why);
            getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&why), &size);
            answer = FD_ISSET(s, &opened) ? Port::Open : why == WSAECONNREFUSED ? Port::Closed : Port::Silent;
        }
    }
    closesocket(s);
    return answer;
}

}  // namespace

std::string AddressText(uint32_t a) {
    return std::to_string(a >> 24) + "." + std::to_string(a >> 16 & 255) + "." + std::to_string(a >> 8 & 255) + "." +
           std::to_string(a & 255);
}

bool OnThisNetwork(uint32_t address) {
    MIB_IPNET_ROW2 row{};
    row.Address.Ipv4.sin_family = AF_INET;
    row.Address.Ipv4.sin_addr.s_addr = htonl(address);
    if (GetBestInterface(htonl(address), &row.InterfaceIndex) != NO_ERROR || GetIpNetEntry2(&row) != NO_ERROR) return false;
    switch (row.State) {
        case NlnsReachable: break;
        case NlnsStale:
        case NlnsDelay:
        case NlnsProbe:  // known from before: asked again, as it may have gone
            if (ResolveIpNetEntry2(&row, nullptr) != NO_ERROR) return false;
            break;
        default: return false;  // no answer; or permanent, such as the broadcast address
    }
    return row.PhysicalAddressLength > 0;
}

std::string LocalRange(uint32_t address, int prefix) {
    prefix = std::clamp(prefix, 24, 32);
    const uint32_t mask = 0xFFFFFFFFu << (32 - prefix);
    return AddressText(address & mask) + "/" + std::to_string(prefix);
}

std::string CleanName(std::string name) {
    while (!name.empty() && name.back() == '.') name.pop_back();
    const bool ok = !name.empty() && name.size() <= 100 && name[0] != '-' && std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '.' || c == '-' || c == '_';
    });
    return ok ? name : std::string();
}

bool ParseTargets(const std::string& text, std::vector<Target>& out, std::string& error) {
    out.clear();
    std::set<uint32_t> seen;
    for (const std::string& word : Words(text)) {
        const auto wrong = [&](const std::string& why) {
            error = "\"" + word.substr(0, 60) + "\" " + why;
            return false;
        };
        uint32_t first = 0, last = 0;
        const size_t slash = word.find('/'), dash = word.find('-');
        const bool numbers = word.find_first_not_of("0123456789.-/") == std::string::npos;
        if (slash != std::string::npos && ParseAddress(word.substr(0, slash), first)) {
            int prefix = 0;
            if (!ParseNumber(word.substr(slash + 1), 32, prefix)) return wrong("needs a number from 0 to 32 after the slash, such as 192.168.1.0/24.");
            const uint32_t rest = prefix == 32 ? 0 : 0xFFFFFFFFu >> prefix;
            first &= ~rest;
            last = first | rest;
            // The network's own address and the one for all of it aren't computers.
            if (prefix < 31) ++first, --last;
        } else if (dash != std::string::npos && ParseAddress(word.substr(0, dash), first)) {
            const std::string to = word.substr(dash + 1);
            int end = 0;
            if (ParseNumber(to, 255, end)) last = (first & 0xFFFFFF00u) | static_cast<uint32_t>(end);
            else if (!ParseAddress(to, last)) return wrong("isn't a range. Write it as 192.168.1.1-50 or 192.168.1.1-192.168.2.50.");
            if (last < first) return wrong("ends before it starts.");
        } else if (ParseAddress(word, first)) {
            last = first;
        } else if (!numbers && !CleanName(word).empty()) {
            if (std::none_of(out.begin(), out.end(), [&](const Target& t) { return t.name == word; })) out.push_back({word, 0});
            if (out.size() > kMostAddresses) return wrong("is one too many: at most " + std::to_string(kMostAddresses) + " addresses can be scanned at a time.");
            continue;
        } else if (word.find(':') != std::string::npos) {
            return wrong("can't be scanned: only IPv4 addresses and names can, without http:// or a port.");
        } else {
            return wrong("isn't an address. Examples: 192.168.1.0/24, 192.168.1.1-50, 192.168.1.5 or nas.lan.");
        }
        if (first < 0x01000000u || last >= 0xE0000000u) return wrong("has addresses that no computer has: use 1.0.0.0 to 223.255.255.255.");
        for (uint32_t a = first; a <= last && out.size() <= kMostAddresses; ++a)
            if (seen.insert(a).second) out.push_back({"", a});
        if (out.size() > kMostAddresses)
            return wrong("makes it more than " + std::to_string(kMostAddresses) + " addresses. Scan a smaller range at a time.");
    }
    if (out.empty()) {
        error = "Enter the addresses to scan, such as 192.168.1.0/24.";
        return false;
    }
    return true;
}

bool ParseHost(const std::string& text, Target& out, std::string& error) {
    std::vector<Target> targets;
    if (Words(text).empty()) {
        error = "Type the name or address of the computer to add, such as nas.lan or 192.168.1.5.";
        return false;
    }
    if (!ParseTargets(text, targets, error)) return false;
    if (targets.size() != 1) {
        error = "Type the name or address of one computer. To look through several, use Addresses and Scan.";
        return false;
    }
    out = targets[0];
    return true;
}

bool ParsePorts(const std::string& text, std::vector<int>& out, std::string& error) {
    std::set<int> ports;
    for (const std::string& word : Words(text)) {
        const size_t dash = word.find('-');
        int first = 0, last = 0;
        const bool ok = ParseNumber(word.substr(0, dash), 65535, first) &&
                        (dash == std::string::npos ? (last = first, true) : ParseNumber(word.substr(dash + 1), 65535, last)) && first >= 1;
        if (!ok) {
            error = "\"" + word.substr(0, 60) + "\" isn't a port. Ports are numbers from 1 to 65535, such as 22, 80 or 8000-8100.";
            return false;
        }
        if (last < first) {
            error = "\"" + word + "\" ends before it starts.";
            return false;
        }
        for (int p = first; p <= last; ++p) ports.insert(p);
    }
    out.assign(ports.begin(), ports.end());
    return true;
}

const std::vector<Service>& BuiltInServices() {
    // Those that would take a request for a web page badly are here too: a printer prints it (9100), and machines'
    // controllers may stop (102, 502, 20000, 44818).
    static const std::vector<Service> services = {
        {21, "FTP", "ftp"},
        {22, "SSH", "ssh"},
        {23, "Telnet", "telnet"},
        {25, "Mail (SMTP)", ""},
        {53, "DNS", ""},
        {80, "Web page", "webconsoles"},
        {88, "Kerberos", ""},
        {102, "Siemens S7", ""},
        {110, "Mail (POP3)", ""},
        {111, "RPC", ""},
        {135, "Windows RPC", ""},
        {139, "File sharing (NetBIOS)", ""},
        {143, "Mail (IMAP)", ""},
        {389, "LDAP", ""},
        {443, "Web page (HTTPS)", "webconsoles", true},
        {445, "File sharing (SMB)", ""},
        {465, "Mail (SMTPS)", ""},
        {502, "Modbus", ""},
        {515, "Printer (LPD)", ""},
        {548, "File sharing (AFP)", ""},
        {554, "Video (RTSP)", ""},
        {587, "Mail (SMTP)", ""},
        {631, "Printer (IPP)", ""},
        {636, "LDAPS", ""},
        {873, "rsync", ""},
        {990, "FTPS", "ftp"},
        {993, "Mail (IMAPS)", ""},
        {995, "Mail (POP3S)", ""},
        {1433, "SQL Server", ""},
        {1521, "Oracle", ""},
        {1723, "VPN (PPTP)", ""},
        {1883, "MQTT", ""},
        {2049, "File sharing (NFS)", ""},
        {2222, "SSH", "ssh"},
        {3306, "MySQL", ""},
        {3389, "Remote Desktop", "rdp"},
        {5060, "Phone (SIP)", ""},
        {5432, "PostgreSQL", ""},
        {5672, "AMQP", ""},
        {5900, "VNC", "vnc"},
        {5901, "VNC", "vnc"},
        {5985, "WinRM", ""},
        {5986, "WinRM (HTTPS)", ""},
        {6379, "Redis", ""},
        {8006, "Proxmox", "webconsoles", true},
        {8080, "Web page", "webconsoles"},
        {8443, "Web page (HTTPS)", "webconsoles", true},
        {9100, "Printer", ""},
        {9101, "Printer", ""},
        {9102, "Printer", ""},
        {20000, "DNP3", ""},
        {25565, "Minecraft", ""},
        {25575, "RCON", "rcon"},
        {27015, "RCON", "rcon"},
        {27017, "MongoDB", ""},
        {44818, "EtherNet/IP", ""},
    };
    return services;
}

const Service* FindService(const std::vector<Service>& services, int port) {
    for (const Service& s : services)
        if (s.port == port) return &s;
    return nullptr;
}

const std::vector<std::pair<std::string, std::string>>& Plugins() {
    static const std::vector<std::pair<std::string, std::string>> plugins = {
        {"ssh", "SSH"}, {"rdp", "Remote Desktop"}, {"vnc", "VNC"}, {"webconsoles", "Web Consoles"},
        {"ftp", "FTP"}, {"telnet", "Telnet"},      {"rcon", "RCON"},
    };
    return plugins;
}

std::string PluginName(const std::string& plugin) {
    for (const auto& [id, name] : Plugins())
        if (plugin == id) return name;
    return plugin;
}

std::string ServiceError(const Service& service, const std::vector<Service>& services, int index) {
    if (service.port < 1 || service.port > 65535) return "The port must be a number from 1 to 65535.";
    if (service.name.find_first_not_of(' ') == std::string::npos) return "Give the service a name, such as SSH.";
    if (service.name.size() > 60 || std::any_of(service.name.begin(), service.name.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; }))
        return "The name of the service is too long, or has characters that can't be used.";
    const auto& plugins = Plugins();
    if (!service.plugin.empty() && std::none_of(plugins.begin(), plugins.end(), [&](const auto& p) { return p.first == service.plugin; }))
        return "\"" + service.plugin.substr(0, 60) + "\" isn't a plugin that hosts can be added to.";
    for (size_t i = 0; i < services.size(); ++i)
        if (static_cast<int>(i) != index && services[i].port == service.port)
            return "Port " + std::to_string(service.port) + " is in the list already, as " + services[i].name + ".";
    return {};
}

std::vector<Service> LoadServices(const Json& saved, std::vector<std::string>* warnings) {
    const auto warn = [&](const std::string& text) {
        if (warnings) warnings->push_back(text);
    };
    if (!saved.isArray()) {
        if (!saved.isNull()) warn("\"portServices\" in settings.json should be a list. The built-in one is used.");
        return BuiltInServices();
    }
    std::vector<Service> out;
    std::set<int> ports;
    for (size_t i = 0; i < saved.size(); ++i) {
        const Json& j = saved.at(i);
        const double port = j["port"].asNumber();
        const Service s{port >= 1 && port <= 65535 && port == static_cast<int>(port) ? static_cast<int>(port) : 0, j["name"].asString(),
                        j["plugin"].asString(), j["https"].asBool()};
        std::string error = ServiceError(s, {}, -1);
        if (error.empty() && !ports.insert(s.port).second) error = "Port " + std::to_string(s.port) + " is there twice.";
        if (error.empty()) out.push_back(s);
        else warn("Skipped entry " + std::to_string(i + 1) + " of \"portServices\": " + error);
    }
    std::sort(out.begin(), out.end(), [](const Service& a, const Service& b) { return a.port < b.port; });
    return out;
}

Json ServicesToJson(const std::vector<Service>& services) {
    if (services == BuiltInServices()) return {};
    Json list = Json::MakeArray();
    for (const Service& s : services) {
        Json j = Json::MakeObject();
        j.set("port", s.port);
        j.set("name", s.name);
        if (!s.plugin.empty()) j.set("plugin", s.plugin);
        if (s.https) j.set("https", true);
        list.push(j);
    }
    return list;
}

std::string UsualPorts(const std::vector<Service>& services) {
    std::string out;
    for (const Service& s : services)
        if (!s.plugin.empty()) out += (out.empty() ? "" : ", ") + std::to_string(s.port);
    return out;
}

std::string PortText(const OpenPort& port, const std::vector<Service>& services) {
    const std::string number = std::to_string(port.port);
    if (const Service* s = FindService(services, port.port)) return number + " " + s->name;
    return port.web == Web::Http ? number + " web page" : port.web == Web::Https ? number + " web page (HTTPS)" : number;
}

std::vector<Choice> Choices(const std::vector<OpenPort>& open, const std::vector<Service>& services) {
    std::vector<Choice> out;
    std::vector<int> others;
    const auto at = [](const std::string& plugin, int port) { return PluginName(plugin) + ", port " + std::to_string(port); };
    for (const OpenPort& p : open) {
        const Service* s = FindService(services, p.port);
        if (s && !s->plugin.empty()) out.push_back({s->plugin, p.port, at(s->plugin, p.port), s->https});
        else if (!s && (p.web == Web::Http || p.web == Web::Https))
            out.push_back({"webconsoles", p.port, at("webconsoles", p.port), p.web == Web::Https});
        else others.push_back(p.port);
    }
    for (size_t i = 0; i < others.size() && i < 10; ++i)
        for (const auto& [id, name] : Plugins()) out.push_back({id, others[i], at(id, others[i])});
    for (const auto& [id, name] : Plugins()) out.push_back({id, 0, name + ", its usual port", id == "webconsoles"});
    return out;
}

Json HostEntry(const Choice& choice, const std::string& host, const std::string& name) {
    Json j = Json::MakeObject();
    j.set("name", name.empty() ? host : name);
    if (choice.plugin == "webconsoles") {
        const bool usual = choice.port == 0 || choice.port == (choice.https ? 443 : 80);
        j.set("url", (choice.https ? "https://" : "http://") + host + (usual ? "" : ":" + std::to_string(choice.port)) + "/");
        return j;
    }
    j.set("host", host);
    if (choice.port) j.set("port", choice.port);
    if (choice.plugin == "ftp" && choice.port == 990) j.set("security", "implicit");
    if (choice.plugin == "rcon" && choice.port == 27015) j.set("game", "source");
    return j;
}

std::vector<NewPort> NewPorts(const std::vector<Found>& found, const std::vector<Service>& services,
                              const std::set<std::pair<std::string, int>>& saved, const Json& asked) {
    std::vector<NewPort> out;
    for (const Found& f : found) {
        const std::string address = f.address ? AddressText(f.address) : "", host = f.typed.empty() ? address : f.typed;
        const Json& before = asked[Lower(host)];
        std::set<int> known;
        for (size_t i = 0; before.isArray() && i < before.size(); ++i) known.insert(before.at(i).asInt());
        for (const OpenPort& p : f.ports) {
            // It may be saved by its name, or by its address.
            if (known.count(p.port) || saved.count({Lower(host), p.port}) || saved.count({Lower(f.name), p.port}) || saved.count({address, p.port}))
                continue;
            const Service* s = FindService(services, p.port);
            const bool page = !s && (p.web == Web::Http || p.web == Web::Https);
            out.push_back({host, f.name, p, page ? "webconsoles" : s ? s->plugin : "", page ? p.web == Web::Https : s && s->https});
        }
    }
    return out;
}

Json WithAsked(const Json& asked, const std::vector<NewPort>& ports) {
    std::map<std::string, std::set<int>> added;
    for (const NewPort& p : ports) added[Lower(p.host)].insert(p.port.port);
    Json out = asked.isObject() ? asked : Json::MakeObject();
    for (auto& [host, numbers] : added) {
        const Json& before = out[host];
        for (size_t i = 0; before.isArray() && i < before.size(); ++i) numbers.insert(before.at(i).asInt());
        Json list = Json::MakeArray();
        for (int port : numbers) list.push(port);
        out.set(host, list);
    }
    return out;
}

void Scanner::Start(std::vector<Target> targets, std::vector<int> ports, std::set<int> known, std::vector<Found> kept) {
    Stop();
    stop_ = false;
    done_ = 0;
    total_ = targets.size() * (ports.size() + 1);
    found_ = std::move(kept);
    problems_.clear();
    running_ = true;
    try {
        thread_ = std::thread([this, targets = std::move(targets), ports = std::move(ports), known = std::move(known)] {
            std::string why;
            if (!Guarded("Scanning", [&] { Run(targets, ports, known); }, &why)) Guarded("Scanning", [&] { Problem("The scan stopped: " + why); });
            running_ = false;
        });
    } catch (...) {
        running_ = false;
        throw;
    }
}

void Scanner::Stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
}

size_t Scanner::Add(const Target& target, bool& already) {
    const std::string name = Lower(target.name);
    std::lock_guard<std::mutex> hold(lock_);
    const auto there = std::find_if(found_.begin(), found_.end(), [&](const Found& f) {
        return name.empty() ? f.address == target.address : Lower(f.typed) == name || Lower(f.name) == name;
    });
    already = there != found_.end();
    if (already) {
        there->byHand = true;  // so it is kept by the next scan too
        return static_cast<size_t>(there - found_.begin());
    }
    found_.push_back({target.address, target.name, target.name, {}, true});
    return found_.size() - 1;
}

std::vector<Found> Scanner::Results() const {
    std::lock_guard<std::mutex> hold(lock_);
    return found_;
}

std::vector<std::string> Scanner::TakeProblems() {
    std::lock_guard<std::mutex> hold(lock_);
    return std::exchange(problems_, {});
}

void Scanner::Problem(const std::string& text) {
    std::lock_guard<std::mutex> hold(lock_);
    problems_.push_back(text);
}

// The row a target already has, if it does.
static int RowOf(const std::vector<Found>& found, const Target& target) {
    for (size_t i = 0; i < found.size(); ++i)
        if (target.name.empty() ? found[i].typed.empty() && found[i].address == target.address : Lower(found[i].typed) == Lower(target.name))
            return static_cast<int>(i);
    return -1;
}

void Scanner::Run(std::vector<Target> targets, const std::vector<int>& ports, const std::set<int>& known) {
    WSADATA wsa;
    if (const int failed = WSAStartup(MAKEWORD(2, 2), &wsa)) {
        Problem("Windows' networking couldn't be started (error " + std::to_string(failed) + ").");
        return;
    }
    const size_t checks = ports.size() + 1;  // of each address: a ping, then its ports
    for (Target& t : targets) {
        if (stop_ || t.address || ParseAddress(WideToUtf8(Lookup(Utf8ToWide(t.name), DNS_TYPE_A, stop_)), t.address)) continue;
        if (!stop_) Problem("There is no computer called " + t.name + " on the network.");
        done_ += checks;
    }
    std::erase_if(targets, [](const Target& t) { return t.address == 0; });
    std::vector<Row> rows(targets.size());
    {
        std::lock_guard<std::mutex> hold(lock_);
        for (size_t i = 0; !found_.empty() && i < targets.size(); ++i) {
            const int row = rows[i].found = RowOf(found_, targets[i]);
            if (row < 0) continue;
            found_[static_cast<size_t>(row)].address = targets[i].address;
            found_[static_cast<size_t>(row)].ports.clear();
        }
    }
    const auto each = [&](size_t count, std::atomic<size_t>& next, const std::function<void(size_t)>& check) {
        std::vector<std::jthread> threads;  // joined as it goes
        for (size_t i = std::min(kAtOnce, count); i > 0; --i) {
            threads.emplace_back([&] {
                for (size_t n; !stop_ && (n = next++) < count;) Guarded("Scanning", [&] { check(n); });
            });
        }
    };
    std::vector<char> silent(targets.size() * checks);  // the checks that got no answer
    const auto check = [&](size_t n) {
        const size_t which = n % checks;
        const int port = which == 0 ? 0 : ports[which - 1];
        const Target& t = targets[n / checks];
        const Port answer = port ? Connect(t.address, port) : Pings(t.address) ? Port::Closed : Port::Silent;
        silent[n] = answer == Port::Silent;
        if (!silent[n]) Answered(t, rows[n / checks], port, answer == Port::Open, known.count(port) > 0);
        ++done_;
    };
    std::atomic<size_t> next{0};
    each(silent.size(), next, check);
    // Now, so that slow ones have had the time: those that ignore pings and ports, but not Windows asking where they are.
    next = 0;
    each(targets.size(), next, [&](size_t n) {
        if (!rows[n].answered && OnThisNetwork(targets[n].address)) Answered(targets[n], rows[n], 0, false, false);
    });
    // The silent ports of those that are there, once more: the first connections to a device can get lost.
    std::vector<size_t> again;
    for (size_t n = 0; n < silent.size(); ++n)
        if (silent[n] && n % checks && rows[n / checks].answered) again.push_back(n);
    if (!stop_) total_ += again.size();
    next = 0;
    each(again.size(), next, [&](size_t i) { check(again[i]); });
    WSACleanup();
}

// It is there: it answered at a port, or otherwise for port 0.
void Scanner::Answered(const Target& target, Row& row, int port, bool isOpen, bool known) {
    bool first = false, ask = false;
    size_t at = 0;
    {
        std::lock_guard<std::mutex> hold(lock_);
        if (row.found < 0) row.found = RowOf(found_, target);  // added by hand since the scan began
        if (row.found < 0) {
            row.found = static_cast<int>(found_.size());
            found_.push_back({target.address, target.name, target.name, {}});
        }
        at = static_cast<size_t>(row.found);
        first = !std::exchange(row.answered, true) && target.name.empty();
        if (isOpen) {
            std::vector<OpenPort>& open = found_[at].ports;
            open.insert(std::upper_bound(open.begin(), open.end(), port, [](int p, const OpenPort& o) { return p < o.port; }), {port});
            ask = !known && ++row.asked <= kMostAsked;
        }
    }
    if (first) {
        const uint32_t a = target.address;
        const std::string reversed = AddressText(a << 24 | (a << 8 & 0xFF0000) | (a >> 8 & 0xFF00) | a >> 24) + ".in-addr.arpa";
        const std::string name = CleanName(WideToUtf8(Lookup(Utf8ToWide(reversed), DNS_TYPE_PTR, stop_)));
        std::lock_guard<std::mutex> hold(lock_);
        found_[at].name = name;
    }
    if (!ask || stop_) return;
    const Web web = AskForPage(target.name.empty() ? AddressText(target.address) : target.name, port, stop_);
    std::lock_guard<std::mutex> hold(lock_);
    for (OpenPort& p : found_[at].ports)
        if (p.port == port) p.web = web;
}

}  // namespace tn::scan
