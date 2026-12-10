// The SSH plugin's hosts and tunnels, as saved in settings.json ("hosts" and "tunnels").
#pragma once

#include <string>
#include <vector>

#include "Json.h"

namespace tn {

// An SSH host added in the settings dialog.
struct Host {
    std::string name;
    std::string host;
    int port = 22;
    std::string user;          // optional
    std::string identityFile;  // optional: private key
    // optional: the hosts to go through first, as ssh's -J takes them: [user@]host[:port], several separated by
    // commas. Their keys come from ~/.ssh/config or the SSH agent, as -i is for this host alone.
    std::string jumpHost;
    bool forwardAgent = false;  // -A: the SSH agent here can be used from the host (for hosts that are trusted)
    // optional: where its password is saved, offered in the password box of its tunnels and files sidebar:
    // "vault:<name>" (the Secret Vault) or "cred:<target>" (Windows Credential Manager). The password itself is never
    // in settings.json.
    std::string passwordFrom;
    bool production = false;
    std::string timezone;

    bool operator==(const Host& o) const {
        return name == o.name && host == o.host && port == o.port && user == o.user &&
               identityFile == o.identityFile && jumpHost == o.jumpHost && forwardAgent == o.forwardAgent &&
               passwordFrom == o.passwordFrom && production == o.production && timezone == o.timezone;
    }
};

// An SSH port forward that runs in the background through one of the saved SSH hosts.
enum class TunnelType {
    Local,    // -L: a port here leads to an address the server can reach
    Remote,   // -R: a port on the server leads to an address this computer can reach
    Dynamic,  // -D: a SOCKS proxy here, with connections made from the server
};

struct Tunnel {
    std::string name;
    std::string host;               // the name of a saved SSH host
    TunnelType type = TunnelType::Local;
    std::string bindAddress;        // what the listening end listens on; empty for its loopback address only
    int listenPort = 0;
    std::string targetHost = "localhost";  // where connections are passed to; not for Dynamic
    int targetPort = 0;
    bool autoStart = false;         // start when Termi-nous starts

    bool operator==(const Tunnel& o) const {
        return name == o.name && host == o.host && type == o.type && bindAddress == o.bindAddress &&
               listenPort == o.listenPort && targetHost == o.targetHost && targetPort == o.targetPort &&
               autoStart == o.autoStart;
    }
};

// Why a host can't be used, or nothing if it can. What it allows is what is safe to put on ssh's command line.
std::string ValidateHost(const Host& host);
Json HostToJson(const Host& host);
// The "hosts" list for settings.json, keeping the telnet hosts of `before` (the list as it was) that the telnet plugin
// hasn't moved to its own list yet.
Json HostsToJson(const std::vector<Host>& hosts, const Json& before);
// The ssh command that logs in to the host in a terminal.
std::string HostCommandLine(const Host& host);

struct SshSettings {
    std::vector<Host> hosts;
    std::vector<Tunnel> tunnels;
};
// Reads settings.json's "hosts" and "tunnels", skipping what can't be used with a warning. Telnet hosts, from before
// telnet was a plugin, are left for it.
SshSettings LoadSshSettings(const Json& hosts, const Json& tunnels, std::vector<std::string>* warnings);

// The hosts named in an ssh config file (~/.ssh/config), without patterns such as *.
std::vector<std::string> SshConfigHosts(const std::string& text);

// The same for tunnels. A tunnel's host must be one of `hosts`, and an SSH one.
const char* TunnelTypeName(TunnelType type);  // as in settings.json: local, remote, dynamic
std::string ValidateTunnel(const Tunnel& tunnel, const std::vector<Host>& hosts);
Json TunnelToJson(const Tunnel& tunnel);
// Where connections go, such as "localhost:8080 → db:5432".
std::string DescribeTunnel(const Tunnel& tunnel);
// The ssh command that keeps the tunnel open, without a terminal. Anything it has to ask, such as a password, goes
// through the askpass program (see AskPassEnvironment).
std::string TunnelCommandLine(const Tunnel& tunnel, const Host& host);
const Host* FindTunnelHost(const Tunnel& tunnel, const std::vector<Host>& hosts);

}  // namespace tn
