// The Network Scanner's workings: reading the addresses and ports typed, looking for them on the network with a limited
// number of threads, and what a discovered host is for the plugins it can be added to.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "Json.h"

namespace tn::scan {

inline constexpr size_t kMostAddresses = 4096;
inline constexpr size_t kMostChecks = 1000000;  // addresses times ports
inline constexpr size_t kAtOnce = 128;          // checks under way at a time, each on a thread

struct Target {
    std::string name;      // as typed, if it was a name
    uint32_t address = 0;  // IPv4, the first number highest; 0 until a name has been looked up
    bool operator==(const Target&) const = default;
};

// "192.168.1.0/24", "192.168.1.1-50", "10.0.0.1-10.0.1.20", "10.0.0.5" or "nas.lan", several separated by commas or
// spaces. False with why.
bool ParseTargets(const std::string& text, std::vector<Target>& out, std::string& error);
// "22, 80, 8000-8100": in order, each once. Nothing typed is no ports: only ping. False with why.
bool ParsePorts(const std::string& text, std::vector<int>& out, std::string& error);

std::string AddressText(uint32_t address);
// The range to suggest for a computer's own address: its network, but no more than the 256 addresses around it.
std::string LocalRange(uint32_t address, int prefix);
// A name from the network as it can be shown and saved: letters, digits, '.', '-' and '_' only; empty if it isn't one.
std::string CleanName(std::string name);

// One computer's name or address, typed to add it by hand. False with why.
bool ParseHost(const std::string& text, Target& out, std::string& error);

// What is usually on a port. The list is the user's to edit: "portServices" in settings.json, if it was.
struct Service {
    int port = 0;
    std::string name;    // "SSH"
    std::string plugin;  // the id of the one it is for; empty for none
    bool https = false;  // for webconsoles
    bool operator==(const Service&) const = default;
};
const std::vector<Service>& BuiltInServices();
const Service* FindService(const std::vector<Service>& services, int port);
// What is wrong with an entry at `index` in the list (-1 for a new one); empty if nothing.
std::string ServiceError(const Service& service, const std::vector<Service>& services, int index);
// The saved list, in order of port, without the entries that can't be used; the built-in one if none is saved.
std::vector<Service> LoadServices(const Json& saved, std::vector<std::string>* warnings);
// Null for the built-in list, so that one never edited gets what later versions add.
Json ServicesToJson(const std::vector<Service>& services);
// The ports to look for to begin with: those of the services that hosts can be added for.
std::string UsualPorts(const std::vector<Service>& services);

// What a request for a web page said about a port that isn't in the list.
enum class Web { NotAsked, No, Http, Https };
struct OpenPort {
    int port = 0;
    Web web = Web::NotAsked;
    bool operator==(const OpenPort&) const = default;
};
// "22 SSH", "9000 web page", "7000".
std::string PortText(const OpenPort& port, const std::vector<Service>& services);

// A way to add a host: for which plugin, and which of its ports (0 for the plugin's usual one).
struct Choice {
    std::string plugin;
    int port = 0;
    std::string label;  // "SSH, port 22"
    bool https = false;  // for webconsoles
    bool operator==(const Choice&) const = default;
};
// The likeliest first: open ports whose use is known, then the other open ports for each plugin, then every plugin with
// its usual port.
std::vector<Choice> Choices(const std::vector<OpenPort>& open, const std::vector<Service>& services);
// The plugins hosts can be added to: their ids and names.
const std::vector<std::pair<std::string, std::string>>& Plugins();
// The plugin's name as shown ("Remote Desktop").
std::string PluginName(const std::string& plugin);
// The host as the plugin's own list has it, for TnHostApi::AddHost.
Json HostEntry(const Choice& choice, const std::string& host, const std::string& name);

// Whether Windows has found a device at the address on this PC's own network, going by what it learnt when something was
// last sent there. A device can't hide from that as it can from a ping.
bool OnThisNetwork(uint32_t address);

struct Found {
    uint32_t address = 0;  // 0 for a name that hasn't been looked up
    std::string typed;     // the name it was looked for by, if it was
    std::string name;      // that, or what the network calls it; may be empty
    std::vector<OpenPort> ports;
    bool byHand = false;   // added by the user, answering or not
    bool operator==(const Found&) const = default;
};

// An open port that isn't saved as a host for any plugin, and that the user hasn't been asked about.
struct NewPort {
    std::string host;  // its computer, as it would be saved
    std::string name;
    OpenPort port;
    std::string plugin;  // the one to open it with: the likeliest to begin with, empty for none
    bool https = false;  // for webconsoles
    bool operator==(const NewPort&) const = default;
};
// `saved`: the addresses, in lower case, and ports of the plugins' hosts. `asked`: "scannedPorts" in settings.json, the
// ports asked about before under each computer: {"192.168.1.5": [22, 80]}.
std::vector<NewPort> NewPorts(const std::vector<Found>& found, const std::vector<Service>& services,
                              const std::set<std::pair<std::string, int>>& saved, const Json& asked);
Json WithAsked(const Json& asked, const std::vector<NewPort>& ports);

// One scan at a time, on threads of its own. The functions are for one thread, such as the window's.
class Scanner {
public:
    ~Scanner() { Stop(); }
    // Stops one that is running first. An open port that isn't `known` is asked for a web page. The results go on from
    // `kept`.
    void Start(std::vector<Target> targets, std::vector<int> ports, std::set<int> known, std::vector<Found> kept = {});
    // Lists a computer whether it answers or not, during a scan too. Its place in Results(); `already` if it was there.
    size_t Add(const Target& target, bool& already);
    void Stop();  // and waits for its threads: a second or so at most
    bool running() const { return running_; }
    size_t done() const { return done_; }
    size_t total() const { return total_; }  // grows when ports are tried again
    // What has been found so far, in the order it was found: rows are only added at the end.
    std::vector<Found> Results() const;
    // What went wrong, such as a name that wasn't found; each is given once.
    std::vector<std::string> TakeProblems();

private:
    struct Row {  // of a target
        int found = -1;  // its place in found_
        bool answered = false;
        int asked = 0;   // ports asked for a web page
    };
    void Run(std::vector<Target> targets, const std::vector<int>& ports, const std::set<int>& known);
    void Answered(const Target& target, Row& row, int port, bool isOpen, bool known);
    void Problem(const std::string& text);

    std::thread thread_;
    std::atomic<bool> stop_{false}, running_{false};
    std::atomic<size_t> done_{0}, total_{0};
    mutable std::mutex lock_;  // for the ones below, and Run's rows
    std::vector<Found> found_;
    std::vector<std::string> problems_;
};

}  // namespace tn::scan
