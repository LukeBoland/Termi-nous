// The Network Scanner's workings: reading the addresses and ports typed, looking for them on the network with a limited
// number of threads, and what a discovered host is for the plugins it can be added to.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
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

// The ports looked for to begin with.
inline constexpr char kUsualPorts[] = "21-23, 80, 443, 990, 2222, 3389, 5900-5901, 8006, 8080, 8443, 25575, 27015";
// What is usually on a port ("SSH"), or null.
const char* ServiceName(int port);

// A way to add a host: for which plugin, and which of its ports (0 for the plugin's usual one).
struct Choice {
    std::string plugin;
    int port = 0;
    std::string label;  // "SSH, port 22"
};
// The likeliest first: open ports whose service is known, then the other open ports for each plugin, then every plugin
// with its usual port.
std::vector<Choice> Choices(const std::vector<int>& openPorts);
// The plugin's name as shown ("Remote Desktop").
std::string PluginName(const std::string& plugin);
// The host as the plugin's own list has it, for TnHostApi::AddHost.
Json HostEntry(const Choice& choice, const std::string& host, const std::string& name);

struct Found {
    uint32_t address = 0;
    std::string typed;  // the name it was looked for by, if it was
    std::string name;   // that, or what the network calls it; may be empty
    std::vector<int> ports;  // open
};

// One scan at a time, on threads of its own. The functions are for one thread, such as the window's.
class Scanner {
public:
    ~Scanner() { Stop(); }
    // Stops one that is running first.
    void Start(std::vector<Target> targets, std::vector<int> ports);
    void Stop();  // and waits for its threads: a second or so at most
    bool running() const { return running_; }
    size_t done() const { return done_; }
    size_t total() const { return total_; }
    // What has been found so far, in the order it was found: rows are only added at the end.
    std::vector<Found> Results() const;
    // What went wrong, such as a name that wasn't found; each is given once.
    std::vector<std::string> TakeProblems();

private:
    void Run(std::vector<Target> targets, const std::vector<int>& ports);
    void Check(const Target& target, size_t index, int port, std::vector<int>& rows);
    void Problem(const std::string& text);

    std::thread thread_;
    std::atomic<bool> stop_{false}, running_{false};
    std::atomic<size_t> next_{0}, done_{0}, total_{0};
    mutable std::mutex lock_;  // for the ones below, and Run's `rows`
    std::vector<Found> found_;
    std::vector<std::string> problems_;
};

}  // namespace tn::scan
