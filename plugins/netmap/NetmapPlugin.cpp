// The Network Map plugin: the hosts of the lookup list and what is found around them, as a map that the user arranges.
// SNMP, and UniFi and Omada controllers, say what the devices are and what they are connected to, when asked to. A
// device's open ports are opened in the tabs of the plugins they are for.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "HostLookup.h"
#include "Netmap.h"
#include "SecretVault.h"
#include "Utf.h"

#pragma comment(lib, "ws2_32.lib")

namespace {

using namespace tn;
using namespace tn::netmap;

constexpr char kSection[] = "Network Map";
constexpr uint32_t kColor = 0x0E7490;
constexpr UINT_PTR kSaveTimer = 1;
constexpr UINT kSaveMs = 400;
constexpr size_t kAsksAtOnce = 8;

App g_app;
plugin::Mailbox g_mailbox;
std::vector<scan::Service> g_services;
bool g_unsaved = false;
bool g_loaded = false;  // the map was read, so it can be saved
bool g_isNew = false;   // it has hosts of the lookup list that the saved one doesn't: saved once the map is opened

struct Running {
    TnSessionIo io{};
    std::unique_ptr<MapView> view;
};
std::set<Running*> g_running;
std::map<std::string, std::vector<SavedPort>> g_savedPorts;  // of the plugins' hosts, by address in lower case

// --- Settings

void SaveNow() {
    if (g_mailbox.hwnd()) KillTimer(g_mailbox.hwnd(), kSaveTimer);
    if (!g_unsaved || !g_loaded) return;
    g_unsaved = false;
    // What else is there, such as a key of a later version, stays.
    Json saved = plugin::Setting(kMapKey);
    if (!saved.isObject()) saved = Json::MakeObject();
    MapToJson(g_app.map, saved);
    saved.set("controllers", ControllersToJson(g_app.controllers));
    saved.set("snmp", SnmpSettingsToJson(g_app.snmp));
    saved.set("showClients", g_app.showClients);
    saved.set("legend", kCorners[g_app.legend][0]);
    if (g_app.refreshed > 0) saved.set("refreshedAt", g_app.refreshed);
    std::string error;
    if (!plugin::SaveSetting(kMapKey, saved, &error)) {
        g_unsaved = true;  // tried again with the next change
        plugin::ErrorBanner("The network map couldn't be saved: " + error, 6000, kHelpSettingsFile);
    }
}

void CALLBACK OnSaveTimer(HWND, UINT, UINT_PTR, DWORD) {
    Guarded("Saving the network map", [] { SaveNow(); });
}

// What controllers and SNMP hosts that are no longer asked reported goes.
void ForgetOldSources() {
    std::vector<std::string> sources;
    for (const Device& d : g_app.map.devices)
        if (d.snmp) sources.push_back(SnmpSource(d.id));
    for (const Controller& c : g_app.controllers) sources.push_back("controller:" + c.name);
    ForgetSourcesBut(g_app.map, sources);
}

void ReadSavedPorts() {
    g_savedPorts.clear();
    const TnHostApi* api = plugin::Host();
    for (const std::string& id : HostPlugins()) {
        std::string text(api->GetHosts(api->host, id.c_str(), nullptr, 0), '\0');
        Json hosts;
        if (text.empty()) continue;
        api->GetHosts(api->host, id.c_str(), text.data(), text.size());
        if (!Json::Parse(text.c_str(), hosts)) continue;
        for (size_t i = 0; hosts.isArray() && i < hosts.size(); ++i) {
            Json one = Json::MakeArray();
            one.push(hosts.at(i));
            const std::string url = hosts.at(i)["url"].asString();
            for (const auto& [address, port] : HostPlaces(id, one))
                g_savedPorts[address].push_back({{id, port, hosts.at(i)["name"].asString(), _strnicmp(url.c_str(), "https:", 6) == 0}, address});
        }
    }
}

// Puts what was set by hand for a device in its host's record. False, having said why, if that couldn't be saved.
bool PutDetails(const Device& d) {
    Json settings = Json::MakeObject();
    settings.set(kHostLookupKey, plugin::Setting(kHostLookupKey));
    HostRecord known;
    known.name = d.Name();
    if (d.kindByHand)
        for (const KindName& k : Kinds())
            if (k.kind == d.kind) known.type = k.id;
    if (d.macByHand) known.mac = d.mac;
    known.portNames = d.portNames;
    std::vector<std::string> addresses = {d.host};
    addresses.insert(addresses.end(), d.aliases.begin(), d.aliases.end());
    for (const auto& [key, value] : HostDetailsSaved(settings, addresses, known)) {
        std::string error;
        if (plugin::SaveSetting(key.c_str(), value, &error)) continue;
        plugin::ErrorBanner("What you set for " + d.Name() + " couldn't be saved: " + error, 6000, kHelpSettingsFile);
        return false;
    }
    return true;
}

// Up to version 0.1.23 the map had what was set by hand for a host, which is in its record now.
void MoveDetails() {
    for (Device d : g_app.map.devices) {
        if (d.host.empty() || (!d.kindByHand && !d.macByHand && d.portNames.empty())) continue;
        // What the record has already is newer.
        for (const LookupHost& h : LookupHosts(plugin::Setting(kHostLookupKey))) {
            if (_stricmp(h.host.c_str(), d.host.c_str()) != 0) continue;
            if (KindFromId(h.type) != Kind::Unknown) {
                d.kind = KindFromId(h.type);
                d.kindByHand = true;
            }
            if (!h.mac.empty()) {
                d.mac = h.mac;
                d.macByHand = true;
            }
            for (const auto& [port, name] : h.portNames) d.portNames[port] = name;
        }
        if (!PutDetails(d)) return;
    }
}

void Load(bool tell) {
    std::vector<std::string> warnings;
    const Json saved = plugin::Setting(kMapKey);
    g_app.map = MapFromJson(saved, &warnings);
    g_app.controllers = ControllersFromJson(saved["controllers"], &warnings);
    g_app.snmp = SnmpSettingsFromJson(saved["snmp"], &warnings);
    g_app.showClients = saved["showClients"].asBool(true);
    const double refreshed = saved["refreshedAt"].asNumber();
    g_app.refreshed = refreshed >= 1 && refreshed <= 1e11 ? std::floor(refreshed) : 0;
    g_app.legend = 3;
    const std::string corner = saved["legend"].asString();
    for (int i = 0; i < 4; ++i)
        if (corner == kCorners[i][0]) g_app.legend = i;
    if (!corner.empty() && corner != kCorners[g_app.legend][0])
        warnings.push_back("networkMap: \"legend\" has to be topLeft, topRight, bottomLeft or bottomRight");
    g_services = scan::LoadServices(plugin::Setting("portServices"), nullptr);  // the scanner says what is wrong with it
    g_loaded = true;
    ReadSavedPorts();
    MoveDetails();
    const std::vector<LookupHost> hosts = LookupHosts(plugin::Setting(kHostLookupKey));
    g_isNew = SyncLookup(g_app.map, hosts);
    if (UseDetails(g_app.map, hosts)) g_isNew = true;
    Place(g_app.map, Arrange::Missing);
    if (tell) plugin::Warn(warnings);
}

// --- Refreshing: asking the controllers and the devices chosen, on threads of its own

struct Problem {
    std::string what, why;
};
struct Untrusted {
    std::string controller, fingerprint;
};
struct Results {
    std::vector<Report> reports;
    std::vector<std::string> names;  // of hosts, that were looked up
    std::map<std::string, std::vector<std::string>> found;  // and their addresses
    std::vector<Problem> problems;
    std::vector<Untrusted> untrusted;
    size_t asked = 0;
};

// The IPv4 addresses of a name. With a time limit, in tenths of a second, and an end when stopped: a name server
// that doesn't answer takes long.
std::vector<std::string> LookUpAddresses(const std::string& name, int tenths, const std::atomic<bool>& stop) {
    ADDRINFOEXW hints{}, *found = nullptr;
    hints.ai_family = AF_INET;
    OVERLAPPED overlapped{};
    overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!overlapped.hEvent) return {};
    HANDLE cancel = nullptr;
    INT result = GetAddrInfoExW(Utf8ToWide(name).c_str(), nullptr, NS_ALL, nullptr, &hints, &found, nullptr, &overlapped, nullptr, &cancel);
    if (result == WSA_IO_PENDING) {
        for (int i = 0; i < tenths && !stop && WaitForSingleObject(overlapped.hEvent, 100) == WAIT_TIMEOUT; ++i) {}
        if (WaitForSingleObject(overlapped.hEvent, 0) == WAIT_TIMEOUT) GetAddrInfoExCancel(&cancel);
        WaitForSingleObject(overlapped.hEvent, INFINITE);
        result = GetAddrInfoExOverlappedResult(&overlapped);
    }
    CloseHandle(overlapped.hEvent);
    std::vector<std::string> addresses;
    wchar_t text[INET_ADDRSTRLEN] = {};
    for (const ADDRINFOEXW* a = result == NO_ERROR ? found : nullptr; a && addresses.size() < 32; a = a->ai_next)
        if (a->ai_addr && a->ai_family == AF_INET && InetNtopW(AF_INET, &reinterpret_cast<const sockaddr_in*>(a->ai_addr)->sin_addr, text, INET_ADDRSTRLEN))
            addresses.push_back(WideToUtf8(text));
    if (found) FreeAddrInfoExW(found);
    return addresses;
}

struct Refresh {
    struct Host {
        int id = 0;
        std::string name, host;
    };
    struct Source {
        Controller controller;
        std::string secret;
    };
    std::vector<std::string> names;  // to look up
    std::vector<Host> hosts;
    std::vector<Source> controllers;
    SnmpLogin login;
    int port = 161;

    std::atomic<bool> stop{false}, done{false};
    std::mutex lock;  // for what follows
    std::set<PinnedHttps*> open;
    std::vector<std::pair<int, Facts>> facts;
    Results results;
    std::thread thread;

    ~Refresh() {
        Stop();
        if (thread.joinable()) thread.join();
        login.Wipe();
        for (Source& s : controllers) WipeString(s.secret);
    }
    void Stop() {
        stop = true;
        std::lock_guard<std::mutex> hold(lock);
        for (PinnedHttps* h : open) h->Stop();
    }
    void Failed(const std::string& what, const std::string& why) {
        std::lock_guard<std::mutex> hold(lock);
        if (!stop) results.problems.push_back({what, why});
    }

    // Runs the jobs, several at a time, and waits for them.
    static void All(const std::vector<std::function<void()>>& jobs) {
        std::atomic<size_t> next{0};
        std::vector<std::thread> threads;
        const auto work = [&] {
            for (size_t i; (i = next++) < jobs.size();) Guarded("Refreshing the network map", jobs[i]);
        };
        for (size_t i = 1; i < std::min(jobs.size(), kAsksAtOnce); ++i) {
            try {
                threads.emplace_back(work);
            } catch (const std::system_error&) {
                break;  // the ones there are do it
            }
        }
        work();
        for (std::thread& t : threads) t.join();
    }

    void LookUp(const std::string& name) {
        std::vector<std::string> found = LookUpAddresses(name, 40, stop);
        if (found.empty()) return;
        std::lock_guard<std::mutex> hold(lock);
        results.found[name] = std::move(found);
    }

    void AskHost(const Host& h) {
        std::string address = h.host, error;
        {
            std::lock_guard<std::mutex> hold(lock);
            if (const auto it = results.found.find(h.host); it != results.found.end()) address = it->second.front();
        }
        Facts got;
        const bool ok = AskSnmp(address, port, login, stop, got, error);
        if (!error.empty()) Failed("SNMP: " + h.name, error);
        if (!ok) return;
        std::lock_guard<std::mutex> hold(lock);
        facts.emplace_back(h.id, std::move(got));
        ++results.asked;
    }

    void AskController(const Source& s) {
        Address address;
        std::string error, untrusted;
        const std::string what = s.controller.name;
        if (!ParseControllerAddress(s.controller.address, s.controller.type, address, error)) return Failed(what, error);
        PinnedHttps https(address.host, address.port, s.controller.certificate);
        {
            std::lock_guard<std::mutex> hold(lock);
            if (stop) return;
            open.insert(&https);
        }
        // However this ends, by an exception too: Stop closes what is listed.
        struct Listed {
            Refresh& refresh;
            PinnedHttps& https;
            ~Listed() {
                std::lock_guard<std::mutex> hold(refresh.lock);
                refresh.open.erase(&https);
            }
        } listed{*this, https};
        Report report;
        bool ok = https.Check(untrusted, error);
        if (ok)
            ok = ReadController(s.controller, s.secret,
                                [&](const std::string& method, const std::string& path, const std::string& headers, const std::string& body,
                                    int& status, std::string& answer, std::string& why) {
                                    return https.Request(method, path, headers, body, status, answer, why);
                                },
                                report, error);
        std::lock_guard<std::mutex> hold(lock);
        if (stop) return;
        if (ok) {
            results.reports.push_back(std::move(report));
            ++results.asked;
        } else if (!untrusted.empty() && s.controller.certificate.empty()) {
            results.untrusted.push_back({s.controller.name, untrusted});
        } else {
            if (!untrusted.empty())
                error += " Nothing was sent to it. If you gave it a new certificate, edit the controller and choose to forget the old one; "
                         "if not, something else may be answering in its place. The new one's SHA-256 fingerprint is " + untrusted;
            results.problems.push_back({what, error});
        }
    }

    void Run() {
        WSADATA data{};
        const bool sockets = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        std::vector<std::function<void()>> jobs;
        for (const std::string& n : names) jobs.push_back([this, n] { if (!stop) LookUp(n); });
        All(jobs);
        results.names = names;
        jobs.clear();
        for (const Source& s : controllers) jobs.push_back([this, &s] { if (!stop) AskController(s); });
        for (const Host& h : hosts) jobs.push_back([this, &h] { if (!stop) AskHost(h); });
        All(jobs);
        // A switch knows which MAC addresses are on its ports, and a router which IP address each of them has.
        std::map<std::string, std::string> arp;
        for (const auto& [id, f] : facts) arp.insert(f.addresses.begin(), f.addresses.end());
        std::sort(facts.begin(), facts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [id, f] : facts) results.reports.push_back(SnmpReport(id, f, arp));
        if (sockets) WSACleanup();
    }
};
std::unique_ptr<Refresh> g_refresh;
std::unique_ptr<Refresh> g_lookup;  // of names alone, while the map is open: nothing is asked of a device
std::set<std::string> g_lookedUp;   // since the last refresh or opening
std::map<std::string, std::vector<std::string>> g_found;  // and what was found: a new name can be another one for the same host

bool IsAddress(const std::string& text) {
    in_addr address{};
    return InetPtonW(AF_INET, Utf8ToWide(text).c_str(), &address) == 1;
}

std::vector<std::string> HostNames() {
    std::vector<std::string> names;
    const auto add = [&](const std::string& host) {
        in6_addr six{};
        if (!host.empty() && !IsAddress(host) && InetPtonW(AF_INET6, Utf8ToWide(host).c_str(), &six) != 1) names.push_back(host);
    };
    for (const Device& d : g_app.map.devices) {
        add(d.host);
        for (const std::string& a : d.aliases) add(a);
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

// Looks up the names that are new, so that a host known by name is one device with what is at its address.
void LookUpNames() {
    if (g_lookup || g_refresh) return;  // looked at again when that is done
    std::vector<std::string> names = HostNames();
    std::erase_if(names, [](const std::string& n) { return !g_lookedUp.insert(n).second; });
    if (names.empty()) return;
    auto r = std::make_unique<Refresh>();
    r->names = std::move(names);
    Refresh* const lookup = r.get();
    lookup->thread = std::thread([lookup] {
        Guarded("Looking up the names of hosts", [&] { lookup->Run(); });
        lookup->done = true;
        g_mailbox.Post();
    });
    g_lookup = std::move(r);
}

void FinishNames() {
    if (!g_lookup || !g_lookup->done) return;
    if (g_lookup->thread.joinable()) g_lookup->thread.join();
    for (auto& [name, addresses] : g_lookup->results.found) g_found[name] = std::move(addresses);
    g_lookup.reset();
    const Map before = g_app.map;
    Unite(g_app.map, ChooseAddresses(g_app.map, {}, HostNames(), g_found));
    SyncLookup(g_app.map, LookupHosts(plugin::Setting(kHostLookupKey)));
    if (g_app.map == before) return LookUpNames();
    Place(g_app.map, Arrange::Missing);
    Changed();
}

bool SetClipboardText(const std::wstring& text) {
    if (!OpenClipboard(plugin::MainWindow())) return false;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    bool done = false;
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* p = GlobalLock(mem)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
            done = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
        }
        if (!done) GlobalFree(mem);
    }
    CloseClipboard();
    return done;
}

std::string Count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// In the window's thread, once a refresh is done.
void Finish() {
    if (!g_refresh || !g_refresh->done) return;
    if (g_refresh->thread.joinable()) g_refresh->thread.join();
    Results results = std::move(g_refresh->results);
    const bool stopped = g_refresh->stop;
    g_refresh.reset();
    g_app.refreshing = false;
    if (stopped) {
        SetStatus("Stopped. The map is as it was.");
        return;
    }
    g_found = results.found;
    const std::map<std::string, std::string> addresses = ChooseAddresses(g_app.map, results.reports, results.names, results.found);
    std::vector<Applied> applied;
    for (const Report& r : results.reports) {
        for (const std::string& why : r.unsaid) LogError("Reading the VLANs of " + r.source.substr(r.source.find(':') + 1) + " for the network map", why);
        // One taken away while it was being asked.
        if (r.self && (!g_app.map.Find(r.self) || !g_app.map.Find(r.self)->snmp)) continue;
        if (!r.self && std::none_of(g_app.controllers.begin(), g_app.controllers.end(),
                                    [&](const Controller& c) { return "controller:" + c.name == r.source; }))
            continue;
        applied.push_back({&r, Apply(g_app.map, r, addresses, g_app.showClients)});
    }
    FollowUplinks(g_app.map, applied);
    for (const Report& r : results.reports)
        if (const Device* d = g_app.map.Find(r.self); d && d->snmp) ApplyPorts(g_app.map, r);
    for (const Report& r : results.reports)
        if (!r.note.empty() && StillLoose(g_app.map, r)) results.problems.push_back({r.source.substr(r.source.find(':') + 1), r.note});
    Unite(g_app.map, addresses);
    SyncLookup(g_app.map, LookupHosts(plugin::Setting("hostLookup")));
    if (!results.reports.empty()) {
        g_app.refreshed = static_cast<double>(std::time(nullptr));
        Place(g_app.map, Arrange::Automatic);
        Changed();
    }
    for (const Problem& p : results.problems) LogError("Refreshing the network map: " + p.what, p.why);
    size_t shown = 0;
    for (const Device& d : g_app.map.devices) shown += d.hidden ? 0u : 1u;
    std::string status = results.asked ? "Asked " + Count(results.asked, "device or controller", "devices and controllers") + ": the map has " +
                                             Count(shown, "device", "devices") + "."
                                       : "";
    if (!results.problems.empty()) {
        const Problem& p = results.problems.front();
        const std::string text = p.what + ": " + p.why + (results.problems.size() > 1 ? " (and " + std::to_string(results.problems.size() - 1) +
                                                                                           " more: Open Error Log in the command palette)"
                                                                                     : "");
        status += (status.empty() ? "" : " ") + text;
        plugin::HelpBanner(text, 8000, HelpAt{"If something goes wrong"});
    }
    SetStatus(status);
    for (const Untrusted& u : results.untrusted) {
        const auto it = std::find_if(g_app.controllers.begin(), g_app.controllers.end(), [&](const Controller& c) { return c.name == u.controller; });
        if (it == g_app.controllers.end()) continue;
        if (!IsWindowEnabled(plugin::MainWindow())) {  // another box is up
            SetStatus("Windows doesn't trust " + u.controller + "'s certificate. Choose Refresh to look at it.");
            break;
        }
        const std::wstring text = Utf8ToWide(u.controller + " (" + it->address + "): Windows doesn't trust its certificate, which is usual for one "
                                             "that a controller made itself.\n\nIts SHA-256 fingerprint is\n" + u.fingerprint +
                                             "\n\nTrust this certificate for " + u.controller + " from now on? Only if it is the one the controller "
                                             "has: otherwise something could be in the middle, reading the key. Nothing has been sent to it yet.");
        const bool trust = ErrorBox(plugin::MainWindow(), text, HelpAt{"Certificates"}, L"Network Map: Certificate Not Trusted",
                                    MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES;
        // The list may have changed while the box was up.
        const auto now = std::find_if(g_app.controllers.begin(), g_app.controllers.end(), [&](const Controller& c) { return c.name == u.controller; });
        if (!trust || now == g_app.controllers.end()) {
            SetStatus(u.controller + " wasn't asked: its certificate isn't trusted.");
            continue;
        }
        now->certificate = u.fingerprint;
        Changed();
        StartRefresh(results.untrusted.size() == 1 ? u.controller : std::string());
        break;  // the others are asked about again after that
    }
}

// --- Ports

scan::Scanner* g_scanner = nullptr;
int g_scanned = 0;  // the device it is looking at
std::string g_scannedHost;

void TakePorts() {
    if (!g_scanner || !g_scanned || g_scanner->running()) return;
    std::vector<scan::OpenPort> open;
    for (const scan::Found& f : g_scanner->Results()) open.insert(open.end(), f.ports.begin(), f.ports.end());
    for (const std::string& why : g_scanner->TakeProblems()) SetStatus(why);
    std::sort(open.begin(), open.end(), [](const scan::OpenPort& a, const scan::OpenPort& b) { return a.port < b.port; });
    Device* const d = g_app.map.Find(g_scanned);
    g_scanned = 0;
    if (!d || d->host != g_scannedHost) return;
    d->ports = std::move(open);
    d->portsAt = static_cast<double>(std::time(nullptr));
    d->portsOf = d->host;
    Changed();
}

}  // namespace

// --- What the window and dialogs use

namespace tn::netmap {

App& TheApp() { return g_app; }

void SetStatus(const std::string& text) {
    g_app.status = text;
    MapView::RedrawAll();
}

void Changed() {
    g_unsaved = true;
    if (g_mailbox.hwnd()) SetTimer(g_mailbox.hwnd(), kSaveTimer, kSaveMs, OnSaveTimer);
    if (!g_running.empty()) LookUpNames();
    MapView::RedrawAll();
}

void ReadLookupList() {
    if (!g_loaded) return;
    ReadSavedPorts();
    const std::vector<LookupHost> hosts = LookupHosts(plugin::Setting(kHostLookupKey));
    const bool synced = SyncLookup(g_app.map, hosts);
    if (!UseDetails(g_app.map, hosts) && !synced) return;
    ForgetOldSources();
    Place(g_app.map, Arrange::Missing);
    Changed();
}

void StartRefresh(const std::string& onlyController) {
    if (g_app.refreshing) return;
    ReadLookupList();
    auto r = std::make_unique<Refresh>();
    std::vector<Problem> problems;
    const bool all = onlyController.empty();
    for (const Device& d : g_app.map.devices) {
        if (all && d.snmp && !d.host.empty()) r->hosts.push_back({d.id, d.Name(), d.host});
    }
    r->names = HostNames();
    g_lookedUp = {r->names.begin(), r->names.end()};
    if (!r->hosts.empty()) {
        const SnmpSettings s = g_app.snmp;  // a copy, as the controllers below: a password box runs messages, and the settings can be read again
        r->port = s.port;
        r->login.version = s.version;
        r->login.user = s.user;
        r->login.auth = s.auth;
        r->login.privacy = s.privacy;
        std::string why;
        const auto read = [&](const std::string& from, std::string& secret) {
            return plugin::ReadSavedPassword(from, "to ask devices with SNMP", plugin::MainWindow(), secret, why);
        };
        const bool ok = !s.Set()         ? (why = "set up the SNMP sign-in first, with SNMP...", false)
                        : s.version == 2 ? read(s.communityFrom, r->login.community)
                                         : (s.auth == Auth::None || read(s.authFrom, r->login.authPassword)) &&
                                               (s.privacy == Privacy::None || read(s.privacyFrom, r->login.privacyPassword));
        if (!ok) {
            problems.push_back({"SNMP", why});
            r->hosts.clear();
        }
    }
    const std::vector<Controller> controllers = g_app.controllers;
    for (const Controller& c : controllers) {
        if (!all && c.name != onlyController) continue;
        Refresh::Source source{c, ""};
        std::string why;
        if (plugin::ReadSavedPassword(c.secretFrom, "to read the controller " + c.name, plugin::MainWindow(), source.secret, why))
            r->controllers.push_back(source);
        else
            problems.push_back({c.name, why});
        WipeString(source.secret);
    }
    if (g_app.refreshing) return;  // begun meanwhile
    if (r->hosts.empty() && r->controllers.empty()) {
        for (const Problem& p : problems) LogError("Refreshing the network map: " + p.what, p.why);
        SetStatus(problems.empty() ? "There is nothing to ask yet. Add a controller with Controllers..., or right-click a device and choose Ask with SNMP."
                                   : problems.front().what + ": " + problems.front().why);
        return;
    }
    const size_t count = r->hosts.size() + r->controllers.size();
    r->results.problems = std::move(problems);
    Refresh* const refresh = r.get();
    refresh->thread = std::thread([refresh] {
        std::string why;
        if (!Guarded("Refreshing the network map", [&] { refresh->Run(); }, &why)) refresh->Failed("The refresh", "it ended early: " + why);
        refresh->done = true;
        g_mailbox.Post();
    });
    g_refresh = std::move(r);
    g_app.refreshing = true;
    SetStatus("Asking " + Count(count, "device or controller", "devices and controllers") + "...");
}

void StopRefresh() {
    if (!g_refresh) return;
    g_refresh->Stop();
    SetStatus("Stopping...");
}

void EditControllers(HWND owner) {
    std::vector<Controller> list = g_app.controllers;
    if (!ShowControllersDialog(owner, list) || list == g_app.controllers) return;
    g_app.controllers = std::move(list);
    ForgetOldSources();
    Changed();
    SetStatus(g_app.controllers.empty() ? "" : "Choose Refresh to ask the controllers.");
}

void EditSnmp(HWND owner) {
    SnmpSettings settings = g_app.snmp;
    if (!ShowSnmpDialog(owner, settings) || settings == g_app.snmp) return;
    g_app.snmp = settings;
    Changed();
    SetStatus("Right-click a device and choose Ask with SNMP, then Refresh. Only the devices you choose are asked.");
}

const std::vector<scan::Service>& Services() { return g_services; }

std::string WhenText(double secondsSince1970) {
    const auto seconds = static_cast<std::time_t>(secondsSince1970);
    std::tm t{};
    if (localtime_s(&t, &seconds) != 0) return "?";
    SYSTEMTIME st{};
    st.wYear = static_cast<WORD>(t.tm_year + 1900);
    st.wMonth = static_cast<WORD>(t.tm_mon + 1);
    st.wDay = static_cast<WORD>(t.tm_mday);
    st.wHour = static_cast<WORD>(t.tm_hour);
    st.wMinute = static_cast<WORD>(t.tm_min);
    wchar_t date[80] = {}, time[80] = {};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, nullptr, date, 80, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, time, 80);
    return WideToUtf8(std::wstring(date) + L" " + time);
}

const std::vector<scan::OpenPort>* KnownPorts(const Device& device) {
    TakePorts();
    const Device* const d = g_app.map.Find(device.id);  // `device` can be a copy from before
    return d && d->portsAt > 0 && d->portsOf == device.host ? &d->ports : nullptr;
}

std::vector<DevicePort> PortsOf(const Device& device) {
    std::vector<DevicePort> out;
    if (device.portsAt > 0 && device.portsOf == device.host)
        for (const scan::OpenPort& p : device.ports) out.push_back({p, {}});
    const auto add = [&](std::string host) {
        for (char& c : host) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const auto it = g_savedPorts.find(host);
        if (host.empty() || it == g_savedPorts.end()) return;
        for (const SavedPort& s : it->second) {
            auto have = std::find_if(out.begin(), out.end(), [&](const DevicePort& p) { return p.port.port == s.choice.port; });
            if (have == out.end()) have = out.insert(out.end(), DevicePort{{s.choice.port}, {}});
            have->saved.push_back(s);
        }
    };
    add(device.host);
    for (const std::string& a : device.aliases) add(a);
    std::sort(out.begin(), out.end(), [](const DevicePort& a, const DevicePort& b) { return a.port.port < b.port.port; });
    return out;
}

bool LookingForPorts() {
    TakePorts();
    return g_scanned != 0;
}

void LookForPorts(const Device& device) {
    std::vector<int> ports;
    std::string error;
    scan::Target target;
    if (!scan::ParseHost(device.host, target, error)) {
        SetStatus(device.Name() + ": " + error);
        return;
    }
    scan::ParsePorts(scan::UsualPorts(g_services), ports, error);
    for (const DevicePort& p : PortsOf(device))
        if (!p.saved.empty() && std::find(ports.begin(), ports.end(), p.port.port) == ports.end()) ports.push_back(p.port.port);
    for (const auto& [port, name] : device.portNames)
        if (std::find(ports.begin(), ports.end(), port) == ports.end()) ports.push_back(port);
    std::set<int> known;
    for (const scan::Service& s : g_services) known.insert(s.port);
    if (!g_scanner) g_scanner = new scan::Scanner;
    g_scanned = device.id;
    g_scannedHost = device.host;
    g_scanner->Start({target}, ports, known);
}

void CopyAddress(int id) {
    const Device* d = g_app.map.Find(id);
    if (!d || d->host.empty()) return;
    const std::string device = d->Name();
    std::string address = d->host;
    in6_addr six{};
    if (!IsAddress(address) && InetPtonW(AF_INET6, Utf8ToWide(address).c_str(), &six) != 1) {
        const HCURSOR before = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        WSADATA data{};
        const bool sockets = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        const std::vector<std::string> found = LookUpAddresses(address, 20, false);
        address = found.empty() ? "" : found.front();
        if (sockets) WSACleanup();
        SetCursor(before);
        if (address.empty()) return SetStatus("No IP address was found for " + d->host + ", so nothing was copied.");
    }
    SetStatus(SetClipboardText(Utf8ToWide(address)) ? "Copied " + address + ", the IP address of " + device + "."
                                                    : "The IP address couldn't be copied: another program is using the clipboard. Try again.");
}

void SaveDetails(int id) {
    if (const Device* d = g_app.map.Find(id); d && !d->host.empty() && PutDetails(*d)) ReadLookupList();
    Changed();
}

void OpenPort(int id, const scan::Choice& choice, const std::string& at) {
    const Device* d = g_app.map.Find(id);
    if (!d || d->host.empty()) return;
    const TnHostApi* api = plugin::Host();
    const std::string where = scan::PluginName(choice.plugin), device = d->Name(), host = at.empty() ? d->host : at;
    if (!IsWindowEnabled(plugin::MainWindow())) {
        SetStatus("Close the box that is open first, then open " + device + " in " + where + ".");
        return;
    }
    char name[256] = {}, error[512] = {};
    // A name of the user's own is kept; one from the network has to be one that can be saved.
    const std::string called = d->lookup.empty() && !d->nameByHand && !d->byHand ? scan::CleanName(d->name) : device;
    const int result = api->AddHost(api->host, choice.plugin.c_str(), scan::HostEntry(choice, host, called).Dump(0).c_str(), name, sizeof(name),
                                    error, sizeof(error));
    if (result == 0) {
        LogError("Adding " + device + " to " + where + " from the network map", error);
        SetStatus(device + " couldn't be opened in " + where + ". " + error);
        return;
    }
    ReadLookupList();
    if (result == TN_HOST_PLUGIN_OFF) {
        SetStatus(device + " is saved for " + where + ", which is turned off. Turn it on in Settings, under Plugins, then try again.");
        return;
    }
    SetStatus("Opening " + device + " in " + where + ".");
    if (choice.plugin == "ftp") {  // a window of its own, not a tab
        if (!api->InvokePluginAction(api->host, "ftp", "connect", name, error, sizeof(error))) {
            LogError("Opening " + device + " in FTP from the network map", error);
            SetStatus(device + " couldn't be opened in FTP. " + error);
        }
        return;
    }
    const std::string kind = choice.plugin == "webconsoles" ? "page:" : choice.plugin == "rcon" ? "server:" : "host:";
    api->OpenProfile(api->host, choice.plugin.c_str(), (kind + name).c_str(), nullptr);
}

}  // namespace tn::netmap

namespace {

// --- The plugin

int LoadPlugin(const TnHostApi* host, char* error, size_t errorSize) {
    plugin::Host() = host;
    if (!g_mailbox.Open(L"TermiNousNetmapPlugin", [](WPARAM, LPARAM) {
            FinishNames();
            Finish();
        })) {
        plugin::CopyOut("Its window couldn't be made.", error, errorSize);
        plugin::Host() = nullptr;
        return 0;
    }
    Load(true);
    return 1;
}

void Unload() {
    SaveNow();
    g_refresh.reset();  // stops it and waits for it
    g_lookup.reset();
    g_lookedUp.clear();
    g_found.clear();
    const std::vector<Running*> open(g_running.begin(), g_running.end());
    g_running.clear();
    for (Running* r : open) delete r;
    MapView::UnregisterWindowClasses();
    if (g_scanner) {
        delete g_scanner;
        g_scanner = nullptr;
        Sleep(50);  // Windows' own threads for its pings and lookups end with it, just after
    }
    g_mailbox.Close();
    g_scanned = 0;
    g_services.clear();
    g_savedPorts.clear();
    g_app = {};
    g_loaded = g_unsaved = g_isNew = false;
    plugin::Host() = nullptr;
}

void OpenMap() { plugin::Host()->OpenProfile(plugin::Host()->host, "netmap", "map", nullptr); }

void Sections(void* context, void (*add)(void*, const TnSection*)) {
    if (!add) return;  // null: nothing to do
    const TnSection s{kSection, kColor, "Open the map of your network"};
    add(context, &s);
}

void Profiles(void* context, void (*add)(void*, const TnProfile*)) {
    if (!add) return;  // null: nothing to do
    TnProfile p{};
    p.id = "map";
    p.name = "Network Map";
    p.section = kSection;
    p.kind = "netmap";
    p.icon = "\xF0\x9F\x97\xBA";
    p.color = kColor;
    p.sessionName = "Network Map";
    p.flags = TN_PROFILE_PLUGIN_SESSION;
    add(context, &p);
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;  // null: nothing to do
    if (std::string(section) != kSection) return;
    const TnMenuItem controllers{"controllers", "Controllers (UniFi, Omada)...", nullptr};
    add(context, &controllers);
    const TnMenuItem snmp{"snmp", "SNMP sign-in...", nullptr};
    add(context, &snmp);
}

void Choose(const char* id) {
    if (!id) return;  // null: nothing to do
    const std::string which = id;
    if (which == "open") OpenMap();
    else if (which == "controllers") EditControllers(plugin::MainWindow());
    else if (which == "snmp") EditSnmp(plugin::MainWindow());
}

int OpenSession(const char* profileId, const char*, int, int, const TnSessionIo* io, TnSession* out, char* error, size_t errorSize) {
    if (!profileId || !io || !out) return 0;  // null: nothing to do
    if (std::string(profileId) != "map") {
        plugin::CopyOut("The network map doesn't have that profile.", error, errorSize);
        return 0;
    }
    ReadLookupList();
    if (g_isNew) Changed();  // so that it is the same map after a restart
    g_isNew = false;
    auto r = std::make_unique<Running>();
    r->io = *io;
    r->view = std::make_unique<MapView>();
    std::string problem;
    if (!r->view->Create(plugin::MainWindow(), problem)) {
        plugin::CopyOut(problem, error, errorSize);
        return 0;
    }
    plugin::Host()->EmbedWindow(plugin::Host()->host, r->io.context, r->view->window());
    out->self = r.get();
    out->Write = [](void*, const char*, size_t) {};  // the keyboard goes to the map itself
    out->Resize = [](void*, int, int) {};
    out->Close = [](void* self) {
        auto* closing = static_cast<Running*>(self);
        if (!g_running.erase(closing)) return;
        SaveNow();
        delete closing;
    };
    if (g_running.empty()) {
        g_lookedUp.clear();
        g_found.clear();
    }
    g_running.insert(r.release());
    LookUpNames();
    return 1;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    if (!add) return;  // null: nothing to do
    for (const TnCommand& c : {TnCommand{"open", "Network Map", nullptr}, TnCommand{"controllers", "Network Map: Controllers...", nullptr},
                               TnCommand{"snmp", "Network Map: SNMP Sign-in...", nullptr}})
        add(context, &c);
}

void ShowSettings(void* owner) { EditControllers(owner ? static_cast<HWND>(owner) : plugin::MainWindow()); }

void SettingsChanged() {
    if (g_unsaved) ReadLookupList();  // what was changed on the map a moment ago is newer than the file
    else Load(true);
    if (!g_running.empty()) LookUpNames();
    MapView::RedrawAll();
}

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    size_t snmp = 0;
    for (const Device& d : g_app.map.devices) snmp += d.snmp ? 1u : 0u;
    std::vector<std::pair<std::string, std::string>> items = {
        {"Devices on the map", std::to_string(g_app.map.devices.size())},
        {"SNMP sign-in", !g_app.snmp.Set() ? "Not set up" : g_app.snmp.version == 3 ? "Version 3, as " + g_app.snmp.user : "Version 2c"},
        {"Devices asked with SNMP", std::to_string(snmp)},
    };
    for (const Controller& c : g_app.controllers)
        items.push_back({"Controller: " + c.name, std::string(c.type == Controller::Type::Omada ? "Omada" : "UniFi") + ", " + c.address});
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"open", "Open Map"}, {"controllers", "Controllers..."}, {"snmp", "SNMP Sign-in..."}};
    plugin::ProvideSettingsTab(context, provide, "Network Map",
                               "Your hosts as a map: what each is, and what it is connected to, set by hand or read with SNMP and from UniFi and "
                               "Omada controllers.",
                               "The map is stored under \"networkMap\" in settings.json. Communities, passwords and API keys stay in the Secret "
                               "Vault, Credential Manager or a password manager.",
                               items, actions);
}

int RunSettingsAction(const char* actionId, void* owner) {
    if (!actionId) return 0;
    const std::string id = actionId;
    const HWND window = owner ? static_cast<HWND>(owner) : plugin::MainWindow();
    if (id == "open") OpenMap();
    else if (id == "controllers") EditControllers(window);
    else if (id == "snmp") EditSnmp(window);
    else return 0;
    return 1;
}

int CanUnload(char* why, size_t size) {
    if (g_boxes == 0) return 1;
    plugin::CopyOut("Close the Network Map's box that is open, then try again.", why, size);
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "netmap",
    "Network Map",
    "Shows your hosts as a map to arrange: what each is and what it is connected to, by hand or from SNMP and UniFi or Omada "
    "controllers, and opens their ports in the right tabs.",
    "1.0",
    LoadPlugin,
    CanUnload,
    Unload,
    Sections,
    Profiles,
    SectionMenu,
    Choose,
    nullptr,
    OpenSession,
    Commands,
    Choose,
    ShowSettings,
    nullptr,
    SettingsChanged,
    nullptr,
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
