#include "SshConfig.h"

#include "SecretVault.h"
#include "Timezone.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace tn {

std::string ValidateHost(const Host& h) {
    auto has = [](const std::string& s, auto bad) { return std::any_of(s.begin(), s.end(), bad); };
    auto control = [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; };
    auto notHost = [](char c) {
        return !std::isalnum(static_cast<unsigned char>(c)) && std::string(".-_:%").find(c) == std::string::npos;
    };
    auto notUser = [](char c) {
        return !std::isalnum(static_cast<unsigned char>(c)) && std::string(".-_@\\+$").find(c) == std::string::npos;
    };
    if (h.name.empty()) return "Enter a name.";
    if (h.name.size() > 100 || has(h.name, control)) return "The name is too long or has characters that can't be used.";
    if (h.host.empty()) return "Enter the host's name or IP address.";
    if (h.host.size() > 255 || h.host[0] == '-' || has(h.host, notHost))
        return "The host must be a host name or IP address, without spaces or other punctuation.";
    if (h.port < 1 || h.port > 65535) return "The port must be between 1 and 65535.";
    if (!h.user.empty() && (h.user.size() > 100 || h.user[0] == '-' || has(h.user, notUser)))
        return "The user name has characters that can't be used.";
    if (!h.identityFile.empty() &&
        (h.identityFile.size() > 1000 || h.identityFile[0] == '-' || h.identityFile.back() == '\\' ||
         has(h.identityFile, control) || h.identityFile.find('"') != std::string::npos))
        return "The key file's path has characters that can't be used.";
    // [user@]host[:port] and commas between them; IPv6 addresses in brackets.
    auto notJump = [](char c) {
        return !std::isalnum(static_cast<unsigned char>(c)) && std::string(".-_:%@,[]+").find(c) == std::string::npos;
    };
    if (!h.jumpHost.empty() && (h.jumpHost.size() > 1000 || h.jumpHost[0] == '-' || h.jumpHost.front() == ',' ||
                                h.jumpHost.back() == ',' || h.jumpHost.find(",,") != std::string::npos ||
                                h.jumpHost.find(",-") != std::string::npos ||
                                h.jumpHost.find("@-") != std::string::npos || has(h.jumpHost, notJump)))
        return "The jump hosts must be [user@]host[:port], separated by commas, without spaces.";
    if (std::string bad = ValidateCredentialRef(h.passwordFrom); !bad.empty()) return bad;
    if (!ValidateTimezone(h.timezone)) return "The timezone must be an IANA name (such as America/New_York or UTC) or a UTC offset.";
    if (h.options.size() > 32) return "A host can have up to 32 SSH options.";
    for (const std::string& option : h.options)
        if (std::string bad = ValidateSshOption(option); !bad.empty()) return bad;
    return {};
}

std::string ValidateSshOption(const std::string& option) {
    const size_t eq = option.find('=');
    std::string shown = option.size() > 60 ? option.substr(0, 57) + "..." : option;
    for (char& c : shown)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = '?';
    if (eq == std::string::npos || eq == 0 || eq + 1 == option.size())
        return "The SSH option \"" + shown + "\" must be Key=Value, such as ServerAliveInterval=30.";
    const std::string key = option.substr(0, eq);
    if (!std::isalpha(static_cast<unsigned char>(key[0])) ||
        !std::all_of(key.begin(), key.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }))
        return "The SSH option \"" + shown + "\" must start with a setting's name, in letters and digits.";
    if (option.size() > 500) return "The SSH option " + key + " is too long.";
    for (size_t i = eq + 1; i < option.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(option[i]);
        if (c <= 0x20 || c == 0x7F || c == '"')
            return "The SSH option " + key + "'s value can't have spaces, quotes or control characters.";
    }
    std::string lower = key;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    // Settings that run a program or load a library on this computer, or read more settings from elsewhere.
    static const char* const kRefused[] = {"proxycommand",   "localcommand",       "permitlocalcommand",
                                           "knownhostscommand", "pkcs11provider",  "securitykeyprovider",
                                           "smartcarddevice",  // an older name of PKCS11Provider
                                           "include",        "match",              "host"};
    for (const char* refused : kRefused)
        if (lower == refused)
            return "The SSH option " + key + " can't be used here: it runs a program on this computer, or reads settings "
                   "from elsewhere. Put it in ~/.ssh/config if you need it.";
    // Ways into this computer or its network, which would go unseen here.
    for (const char* refused : {"remoteforward", "localforward", "dynamicforward", "forwardagent"})
        if (lower == refused)
            return "The SSH option " + key + " can't be used here: " +
                   (lower == "forwardagent" ? "tick the host's own box for agent forwarding instead."
                                            : "make a tunnel (Tunnels...) instead, which shows that it is open.");
    return {};
}

std::vector<std::string> ParseSshOptions(const std::string& text) {
    std::vector<std::string> options;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        size_t end = i;
        while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end]))) ++end;
        if (end > i) {
            std::string word = text.substr(i, end - i);
            if (word == "-o") {
            } else if (word.rfind("-o", 0) == 0 && word.size() > 2 && word.find('=') != std::string::npos) {
                options.push_back(word.substr(2));  // "-oKey=Value", as ssh takes it too
            } else {
                options.push_back(word);
            }
        }
        i = end;
    }
    return options;
}

std::string JoinSshOptions(const std::vector<std::string>& options) {
    std::string text;
    for (const std::string& option : options) text += (text.empty() ? "" : " ") + option;
    return text;
}

Json HostsToJson(const std::vector<Host>& hosts, const Json& before) {
    Json list = Json::MakeArray();
    for (const Host& h : hosts) list.push(HostToJson(h));
    for (size_t i = 0; before.isArray() && i < before.size(); ++i)
        if (before.at(i)["protocol"].asString("ssh") == "telnet") list.push(before.at(i));
    return list;
}

Json HostToJson(const Host& h) {
    Json j = Json::MakeObject();
    j.set("name", h.name);
    j.set("host", h.host);
    j.set("port", h.port);
    if (!h.user.empty()) j.set("user", h.user);
    if (!h.identityFile.empty()) j.set("identityFile", h.identityFile);
    if (!h.jumpHost.empty()) j.set("jumpHost", h.jumpHost);
    if (h.forwardAgent) j.set("forwardAgent", true);
    if (!h.passwordFrom.empty()) j.set("passwordFrom", h.passwordFrom);
    if (h.production) j.set("production", true);
    if (!h.timezone.empty()) j.set("timezone", h.timezone);
    if (!h.options.empty()) {
        Json options = Json::MakeArray();
        for (const std::string& option : h.options) options.push(Json(option));
        j.set("options", options);
    }
    return j;
}

std::string HostCommandLine(const Host& h) {
    std::string cmd = "ssh.exe -p " + std::to_string(h.port);
    if (!h.user.empty()) cmd += " -l " + h.user;
    if (!h.identityFile.empty()) cmd += " -i \"" + h.identityFile + "\"";
    if (!h.jumpHost.empty()) cmd += " -J " + h.jumpHost;
    if (h.forwardAgent) cmd += " -A";
    if (!h.timezone.empty()) cmd += " -o SendEnv=TZ";
    for (const std::string& option : h.options) cmd += " -o " + option;
    return cmd + " -- " + h.host;  // Nothing after this can be taken for an option.
}

SshSettings LoadSshSettings(const Json& hosts, const Json& tunnels, std::vector<std::string>* warnings) {
    SshSettings s;
    auto warn = [&](const std::string& text) {
        if (warnings) warnings->push_back(text);
    };
    for (size_t i = 0; hosts.isArray() && i < hosts.size(); ++i) {
        const Json& j = hosts.at(i);
        const std::string protocol = j["protocol"].asString("ssh");
        if (protocol == "telnet") continue;  // from before telnet was a plugin, which moves them to "telnetHosts"
        Host h;
        h.name = j["name"].asString(j["host"].asString());
        h.host = j["host"].asString();
        h.port = j["port"].asInt(22);
        h.user = j["user"].asString();
        h.identityFile = j["identityFile"].asString();
        h.jumpHost = j["jumpHost"].asString();
        h.forwardAgent = j["forwardAgent"].asBool(false);
        h.passwordFrom = j["passwordFrom"].asString();
        h.production = j["production"].asBool(false);
        h.timezone = j["timezone"].asString();
        std::string error;
        const Json& options = j["options"];
        if (options.isString()) {
            h.options = ParseSshOptions(options.asString());  // typed in by hand as one string
        } else if (options.isArray()) {
            for (size_t k = 0; k < options.size(); ++k) {
                if (!options.at(k).isString()) error = "Its SSH options must be text, such as \"MACs=hmac-sha2-256\".";
                else h.options.push_back(options.at(k).asString());
            }
        } else if (!options.isNull()) {
            error = "Its SSH options must be a list, such as [\"ServerAliveInterval=30\"].";
        }
        if (error.empty()) error = protocol == "ssh" ? ValidateHost(h) : "Unknown protocol: " + protocol;
        if (error.empty() && std::any_of(s.hosts.begin(), s.hosts.end(), [&](const Host& o) { return o.name == h.name; }))
            error = "The name is used more than once.";
        if (!error.empty()) {
            warn("Host " + h.name + " was skipped: " + error);
            continue;
        }
        s.hosts.push_back(h);
    }
    for (size_t i = 0; tunnels.isArray() && i < tunnels.size(); ++i) {
        const Json& j = tunnels.at(i);
        Tunnel t;
        t.name = j["name"].asString();
        t.host = j["host"].asString();
        const std::string type = j["type"].asString("local");
        t.type = type == "remote" ? TunnelType::Remote : type == "dynamic" ? TunnelType::Dynamic : TunnelType::Local;
        t.bindAddress = j["bindAddress"].asString();
        t.listenPort = j["listenPort"].asInt(0);
        t.targetHost = j["targetHost"].asString(t.targetHost);
        t.targetPort = j["targetPort"].asInt(0);
        t.autoStart = j["autoStart"].asBool(false);
        std::string error = type == "local" || type == "remote" || type == "dynamic" ? ValidateTunnel(t, s.hosts)
                                                                                     : "Unknown type: " + type;
        for (const Tunnel& other : s.tunnels)
            if (error.empty() && other.name == t.name) error = "The name is used more than once.";
        if (!error.empty()) {
            warn("Tunnel " + t.name + " was skipped: " + error);
            continue;
        }
        if (t.type == TunnelType::Dynamic) {
            t.targetHost = "localhost";
            t.targetPort = 0;
        }
        s.tunnels.push_back(t);
    }
    return s;
}

namespace {

// A config line's keyword (lower case) and its words, as ssh splits them: "Key value", "Key=value" or "Key = value",
// with words in double quotes kept whole. A comment line gives no keyword.
std::string ConfigLine(const std::string& line, std::vector<std::string>& words) {
    words.clear();
    size_t i = 0;
    auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (i < line.size() && space(line[i])) ++i;
    if (i >= line.size() || line[i] == '#') return {};
    std::string key;
    while (i < line.size() && !space(line[i]) && line[i] != '=')
        key += static_cast<char>(std::tolower(static_cast<unsigned char>(line[i++])));
    while (i < line.size() && space(line[i])) ++i;
    if (i < line.size() && line[i] == '=') ++i;
    for (;;) {
        while (i < line.size() && space(line[i])) ++i;
        if (i >= line.size()) break;
        std::string word;
        if (line[i] == '"') {
            const size_t close = line.find('"', i + 1);
            word = line.substr(i + 1, close == std::string::npos ? std::string::npos : close - i - 1);
            i = close == std::string::npos ? line.size() : close + 1;
        } else {
            while (i < line.size() && !space(line[i])) word += line[i++];
        }
        if (!word.empty()) words.push_back(std::move(word));
    }
    return key;
}

}  // namespace

std::vector<std::string> SshConfigHosts(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    std::vector<std::string> words;
    while (std::getline(in, line)) {
        if (ConfigLine(line, words) != "host") continue;
        for (const std::string& host : words) {
            if (host.find_first_of("*?!") != std::string::npos) continue;  // patterns, not hosts
            if (host.size() > 255 || host[0] == '-' ||
                std::any_of(host.begin(), host.end(), [](char c) {
                    return static_cast<unsigned char>(c) < 0x20 || c == 0x7F || c == '"' || c == '\'' || c == ' ';
                }))
                continue;  // not something to put on ssh.exe's command line
            if (std::find(out.begin(), out.end(), host) == out.end()) out.push_back(host);
        }
    }
    return out;
}

std::vector<std::string> SshConfigIncludes(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    std::vector<std::string> words;
    while (std::getline(in, line))
        if (ConfigLine(line, words) == "include") out.insert(out.end(), words.begin(), words.end());
    return out;
}

const char* TunnelTypeName(TunnelType type) {
    switch (type) {
        case TunnelType::Remote: return "remote";
        case TunnelType::Dynamic: return "dynamic";
        default: return "local";
    }
}

const Host* FindTunnelHost(const Tunnel& t, const std::vector<Host>& hosts) {
    for (const Host& h : hosts)
        if (h.name == t.host) return &h;
    return nullptr;
}

namespace {

// A host name or IP address that is safe on ssh's command line, as for hosts.
bool IsAddress(const std::string& s) {
    return !s.empty() && s.size() <= 255 && s[0] != '-' && std::all_of(s.begin(), s.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || std::string(".-_:%").find(c) != std::string::npos;
    });
}

// IPv6 addresses go in brackets, so that their colons aren't taken for the ones between the parts of a forward.
std::string ForwardAddress(const std::string& address) {
    return address.find(':') == std::string::npos ? address : "[" + address + "]";
}

}  // namespace

std::string ValidateTunnel(const Tunnel& t, const std::vector<Host>& hosts) {
    if (t.name.empty()) return "Enter a name.";
    if (t.name.size() > 100 || std::any_of(t.name.begin(), t.name.end(),
                                           [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; }))
        return "The name is too long or has characters that can't be used.";
    if (t.host.empty()) return "Choose the SSH host that the tunnel goes through.";
    if (!FindTunnelHost(t, hosts)) return "There is no saved SSH host called \"" + t.host + "\".";
    if (t.listenPort < 1 || t.listenPort > 65535) return "The port to listen on must be between 1 and 65535.";
    if (!t.bindAddress.empty() && t.bindAddress != "*" && !IsAddress(t.bindAddress))
        return "The address to listen on must be a host name or IP address, or * for all of them.";
    if (t.type == TunnelType::Dynamic) return {};
    if (!IsAddress(t.targetHost))
        return "The destination must be a host name or IP address, without spaces or other punctuation.";
    if (t.targetPort < 1 || t.targetPort > 65535) return "The destination port must be between 1 and 65535.";
    return {};
}

Json TunnelToJson(const Tunnel& t) {
    Json j = Json::MakeObject();
    j.set("name", t.name);
    j.set("host", t.host);
    j.set("type", TunnelTypeName(t.type));
    if (!t.bindAddress.empty()) j.set("bindAddress", t.bindAddress);
    j.set("listenPort", t.listenPort);
    if (t.type != TunnelType::Dynamic) {
        j.set("targetHost", t.targetHost);
        j.set("targetPort", t.targetPort);
    }
    j.set("autoStart", t.autoStart);
    return j;
}

std::string DescribeTunnel(const Tunnel& t) {
    const std::string listen =
        (t.bindAddress.empty() ? std::string("localhost") : t.bindAddress == "*" ? std::string("all addresses")
                                                                                   : t.bindAddress) +
        ":" + std::to_string(t.listenPort);
    const std::string arrow = " \xE2\x86\x92 ";
    switch (t.type) {
        case TunnelType::Remote:
            return "server's " + listen + arrow + t.targetHost + ":" + std::to_string(t.targetPort) + " here";
        case TunnelType::Dynamic: return "SOCKS proxy on " + listen;
        default: return listen + arrow + t.targetHost + ":" + std::to_string(t.targetPort);
    }
}

std::string TunnelCommandLine(const Tunnel& t, const Host& h) {
    // -N: no command; -T: no terminal; -v: the log that shows how the tunnel is doing.
    std::string cmd =
        "ssh.exe -N -T -v -o ExitOnForwardFailure=yes -o ServerAliveInterval=15 "
        "-o ServerAliveCountMax=3 -o ConnectTimeout=20 -p " +
        std::to_string(h.port);
    if (!h.user.empty()) cmd += " -l " + h.user;
    if (!h.identityFile.empty()) cmd += " -i \"" + h.identityFile + "\"";
    if (!h.jumpHost.empty()) cmd += " -J " + h.jumpHost;  // not -A: a tunnel runs nothing there to use it
    // The host's own options after the tunnel's, which ssh keeps over later ones: a RemoteCommand meant for the
    // terminal is not run by the tunnel.
    cmd += " -o RemoteCommand=none -o ForwardAgent=no";
    for (const std::string& option : h.options) cmd += " -o " + option;
    std::string spec = t.bindAddress.empty() ? "" : ForwardAddress(t.bindAddress) + ":";
    spec += std::to_string(t.listenPort);
    if (t.type != TunnelType::Dynamic) spec += ":" + ForwardAddress(t.targetHost) + ":" + std::to_string(t.targetPort);
    cmd += t.type == TunnelType::Local ? " -L " : t.type == TunnelType::Remote ? " -R " : " -D ";
    return cmd + spec + " -- " + h.host;
}

}  // namespace tn
