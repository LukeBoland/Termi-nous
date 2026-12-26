#include "Scan.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <windns.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>
#include <utility>

#include "ErrorLog.h"
#include "Utf.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "dnsapi.lib")

namespace tn::scan {

namespace {

constexpr DWORD kTimeoutMs = 700;  // for an answer from one port, or to a ping
constexpr DWORD kNameMs = 3000;    // for a name

struct Service {
    int port;
    const char* name;
    const char* plugin;
    bool https = false;
};
constexpr Service kServices[] = {
    {21, "FTP", "ftp"},           {22, "SSH", "ssh"},           {23, "Telnet", "telnet"},
    {80, "HTTP", "webconsoles"},  {443, "HTTPS", "webconsoles", true},
    {990, "FTPS", "ftp"},         {2222, "SSH", "ssh"},         {3389, "Remote Desktop", "rdp"},
    {5900, "VNC", "vnc"},         {5901, "VNC", "vnc"},         {8006, "HTTPS", "webconsoles", true},
    {8080, "HTTP", "webconsoles"}, {8443, "HTTPS", "webconsoles", true},
    {25575, "RCON", "rcon"},      {27015, "RCON", "rcon"},
};
const Service* FindService(int port) {
    for (const Service& s : kServices)
        if (s.port == port) return &s;
    return nullptr;
}

constexpr std::pair<const char*, const char*> kPlugins[] = {
    {"ssh", "SSH"}, {"rdp", "Remote Desktop"}, {"vnc", "VNC"}, {"webconsoles", "Web Consoles"},
    {"ftp", "FTP"}, {"telnet", "Telnet"},      {"rcon", "RCON"},
};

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

const char* ServiceName(int port) {
    const Service* s = FindService(port);
    return s ? s->name : nullptr;
}

std::string PluginName(const std::string& plugin) {
    for (const auto& [id, name] : kPlugins)
        if (plugin == id) return name;
    return plugin;
}

std::vector<Choice> Choices(const std::vector<int>& openPorts) {
    std::vector<Choice> out;
    for (int port : openPorts)
        if (const Service* s = FindService(port)) out.push_back({s->plugin, port, PluginName(s->plugin) + ", port " + std::to_string(port)});
    int others = 0;
    for (int port : openPorts) {
        if (FindService(port) || ++others > 10) continue;
        for (const auto& [id, name] : kPlugins) out.push_back({id, port, std::string(name) + ", port " + std::to_string(port)});
    }
    for (const auto& [id, name] : kPlugins) out.push_back({id, 0, std::string(name) + ", its usual port"});
    return out;
}

Json HostEntry(const Choice& choice, const std::string& host, const std::string& name) {
    Json j = Json::MakeObject();
    j.set("name", name.empty() ? host : name);
    const Service* service = FindService(choice.port);
    if (choice.plugin == "webconsoles") {
        const bool https = choice.port == 0 || (service && service->https);
        const bool usual = choice.port == 0 || choice.port == (https ? 443 : 80);
        j.set("url", (https ? "https://" : "http://") + host + (usual ? "" : ":" + std::to_string(choice.port)) + "/");
        return j;
    }
    j.set("host", host);
    if (choice.port) j.set("port", choice.port);
    if (choice.plugin == "ftp" && choice.port == 990) j.set("security", "implicit");
    if (choice.plugin == "rcon" && choice.port == 27015) j.set("game", "source");
    return j;
}

void Scanner::Start(std::vector<Target> targets, std::vector<int> ports) {
    Stop();
    stop_ = false;
    next_ = done_ = 0;
    total_ = targets.size() * (ports.size() + 1);
    found_.clear();
    problems_.clear();
    running_ = true;
    try {
        thread_ = std::thread([this, targets = std::move(targets), ports = std::move(ports)] {
            std::string why;
            if (!Guarded("Scanning", [&] { Run(targets, ports); }, &why)) Guarded("Scanning", [&] { Problem("The scan stopped: " + why); });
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

void Scanner::Run(std::vector<Target> targets, const std::vector<int>& ports) {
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
    std::vector<int> rows(targets.size(), -1);  // each one's place in found_
    {
        std::vector<std::jthread> threads;  // joined as it goes
        for (size_t i = std::min(kAtOnce, targets.size() * checks); i > 0; --i) {
            threads.emplace_back([&] {
                for (size_t n; !stop_ && (n = next_++) < targets.size() * checks; ++done_) {
                    const size_t which = n % checks;
                    Guarded("Scanning", [&] { Check(targets[n / checks], n / checks, which == 0 ? 0 : ports[which - 1], rows); });
                }
            });
        }
    }
    WSACleanup();
}

// One check: a port, or a ping for port 0.
void Scanner::Check(const Target& target, size_t index, int port, std::vector<int>& rows) {
    const Port answer = port ? Connect(target.address, port) : Pings(target.address) ? Port::Closed : Port::Silent;
    if (answer == Port::Silent) return;
    bool first = false;
    {
        std::lock_guard<std::mutex> hold(lock_);
        if (rows[index] < 0) {
            first = true;
            rows[index] = static_cast<int>(found_.size());
            found_.push_back({target.address, target.name, target.name, {}});
        }
        if (answer == Port::Open) {
            std::vector<int>& open = found_[static_cast<size_t>(rows[index])].ports;
            open.insert(std::upper_bound(open.begin(), open.end(), port), port);
        }
    }
    if (!first || !target.name.empty()) return;
    const uint32_t a = target.address;
    const std::string reversed = AddressText(a << 24 | (a << 8 & 0xFF0000) | (a >> 8 & 0xFF00) | a >> 24) + ".in-addr.arpa";
    const std::string name = CleanName(WideToUtf8(Lookup(Utf8ToWide(reversed), DNS_TYPE_PTR, stop_)));
    std::lock_guard<std::mutex> hold(lock_);
    found_[static_cast<size_t>(rows[index])].name = name;
}

}  // namespace tn::scan
