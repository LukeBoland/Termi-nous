#include "Config.h"

#include <algorithm>
#include <cctype>
#include <charconv>

#ifdef _WIN32
#include "Win32Common.h"
#include <shlobj.h>
#include <winioctl.h>
#include <fstream>
#include <sstream>
#include "Utf.h"
#endif

namespace tn {

namespace {

struct KeyName { const char* name; unsigned vk; };
const KeyName kKeyNames[] = {
    {"backspace", 0x08}, {"tab", 0x09}, {"enter", 0x0D}, {"esc", 0x1B}, {"escape", 0x1B}, {"space", 0x20},
    {"pgup", 0x21}, {"pageup", 0x21}, {"pgdn", 0x22}, {"pagedown", 0x22}, {"end", 0x23}, {"home", 0x24},
    {"left", 0x25}, {"up", 0x26}, {"right", 0x27}, {"down", 0x28}, {"insert", 0x2D}, {"delete", 0x2E},
    {"del", 0x2E}, {";", 0xBA}, {"=", 0xBB}, {"plus", 0xBB}, {",", 0xBC}, {"-", 0xBD}, {"minus", 0xBD},
    {".", 0xBE}, {"/", 0xBF}, {"`", 0xC0}, {"backtick", 0xC0}, {"~", 0xC0}, {"tilde", 0xC0}, {"[", 0xDB}, {"\\", 0xDC}, {"]", 0xDD},
    {"'", 0xDE},
};

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const ShortcutInfo kShortcuts[] = {
    {"commandPalette", "ctrl+shift+p", "Command palette"},
    {"newTab", "ctrl+shift+t", "Session launcher"},
    {"newDefaultTab", "ctrl+shift+n", "New session of the default shell"},
    {"newElevatedTab", "ctrl+shift+a", "New Command Prompt as administrator"},
    {"newElevatedPowerShellTab", "ctrl+shift+s", "New Windows PowerShell as administrator"},
    {"newElevatedGitBashTab", "ctrl+shift+g", "New Git Bash as administrator"},
    {"nextTab", "ctrl+tab", "Next session"},
    {"prevTab", "ctrl+shift+tab", "Previous session"},
    {"renameTab", "ctrl+shift+r", "Rename session"},
    {"closePane", "ctrl+shift+w", "Close pane or session"},
    {"splitRight", "alt+shift+=", "Split right"},
    {"splitDown", "alt+shift+-", "Split down"},
    {"duplicatePane", "ctrl+shift+d", "Duplicate pane"},
    {"focusLeft", "alt+left", "Go to the pane on the left"},
    {"focusRight", "alt+right", "Go to the pane on the right"},
    {"focusUp", "alt+up", "Go to the pane above"},
    {"focusDown", "alt+down", "Go to the pane below"},
    {"focusNextPane", "ctrl+shift+o", "Go to the next pane"},
    {"resizeLeft", "alt+shift+left", "Move pane divider left"},
    {"resizeRight", "alt+shift+right", "Move pane divider right"},
    {"resizeUp", "alt+shift+up", "Move pane divider up"},
    {"resizeDown", "alt+shift+down", "Move pane divider down"},
    {"zoomPane", "ctrl+shift+z", "Zoom pane"},
    {"toggleBroadcast", "ctrl+shift+b", "Type into all panes (broadcast)"},
    {"copy", "ctrl+shift+c", "Copy"},
    {"paste", "ctrl+shift+v", "Paste"},
    {"clipboardHistory", "ctrl+shift+h", "Clipboard history"},
    {"commandHistory", "ctrl+shift+y", "Command history"},
    {"find", "ctrl+shift+f", "Find"},
    {"exportSession", "ctrl+shift+e", "Export output to a file"},
    {"scrollUpPage", "shift+pgup", "Scroll up a page"},
    {"scrollDownPage", "shift+pgdn", "Scroll down a page"},
    {"scrollToTop", "ctrl+shift+home", "Scroll to the top"},
    {"scrollToBottom", "ctrl+shift+end", "Scroll to the bottom"},
    {"prevCommand", "ctrl+shift+up", "Previous command's output"},
    {"nextCommand", "ctrl+shift+down", "Next command's output"},
    {"fontBigger", "ctrl+=", "Larger text"},
    {"fontSmaller", "ctrl+-", "Smaller text"},
    {"fontReset", "ctrl+0", "Normal text size"},
    {"toggleTabBar", "ctrl+shift+space", "Turn auto-hide on or off"},
    {"toggleFullscreen", "alt+enter", "Full screen"},
    {"toggleFocusMode", "ctrl+shift+enter", "Focus mode (hide the tabs)"},
    {"togglePrivacyMode", "ctrl+shift+m", "Privacy mode"},
    {"toggleFileSidebar", "ctrl+shift+l", "Remote files sidebar (SSH sessions)"},
    {"openSettings", "ctrl+,", "Open settings.json"},
};

Profile ProfileFromJson(const Json& j) {
    Profile p;
    p.name = j["name"].asString("Unnamed");
    p.guid = j["guid"].asString(p.name);
    std::string type = Lower(j["type"].asString("local"));
    p.type = type == "serial" ? ProfileType::Serial : type == "external" ? ProfileType::External : ProfileType::Local;
    p.kind = j["kind"].asString(p.type == ProfileType::Serial ? "serial" : "local");
    p.commandLine = j["commandline"].asString();
    p.startingDirectory = j["startingDirectory"].asString();
    p.icon = j["icon"].asString();
    if (j["tabColor"].isString()) {
        p.tabColor = ParseColor(j["tabColor"].asString(), 0);
        p.hasTabColor = true;
    }
    p.colorScheme = j["colorScheme"].asString();
    p.fontFace = j["fontFace"].asString();
    p.fontSize = j["fontSize"].asNumber(0);
    const Json& env = j["environment"];
    for (size_t i = 0; i < env.objectSize(); ++i) p.environment.emplace_back(env.keyAt(i), env.valueAt(i).asString());
    p.startupCommand = j["startupCommand"].asString();
    p.commandHistory = j["commandHistory"].asBool(p.type == ProfileType::Serial);
    p.logging = j["logging"].asBool(false);
    p.hidden = j["hidden"].asBool(false);
    const Json& s = j["serial"];
    if (s.isObject()) {
        p.serial.port = s["port"].asString(p.serial.port);
        p.serial.baudRate = s["baudRate"].asInt(p.serial.baudRate);
        p.serial.dataBits = s["dataBits"].asInt(p.serial.dataBits);
        p.serial.parity = Lower(s["parity"].asString(p.serial.parity));
        p.serial.stopBits = s["stopBits"].isNumber() ? (s["stopBits"].asNumber() == 1.5 ? "1.5" : std::to_string(s["stopBits"].asInt()))
                                                     : s["stopBits"].asString(p.serial.stopBits);
        p.serial.flowControl = Lower(s["flowControl"].asString(p.serial.flowControl));
        p.serial.charDelayMs = s["charDelayMs"].asInt(0);
        p.serial.lineDelayMs = s["lineDelayMs"].asInt(0);
        p.serial.localEcho = s["localEcho"].asBool(false);
        p.serial.newline = Lower(s["newline"].asString(p.serial.newline));
    }
    return p;
}

ColorScheme SchemeFromJson(const Json& j) {
    ColorScheme cs = BuiltinSchemes()[0];
    cs.name = j["name"].asString("Custom");
    cs.foreground = ParseColor(j["foreground"].asString(), cs.foreground);
    cs.background = ParseColor(j["background"].asString(), cs.background);
    cs.cursor = ParseColor(j["cursorColor"].asString(), cs.cursor);
    cs.selection = ParseColor(j["selectionBackground"].asString(), cs.selection);
    static const char* names[16] = {"black", "red", "green", "yellow", "blue", "purple", "cyan", "white",
                                    "brightBlack", "brightRed", "brightGreen", "brightYellow", "brightBlue",
                                    "brightPurple", "brightCyan", "brightWhite"};
    for (int i = 0; i < 16; ++i) cs.palette[i] = ParseColor(j[names[i]].asString(), cs.palette[i]);
    return cs;
}

uint8_t ParseMods(const std::string& s) {
    uint8_t m = 0;
    std::string l = Lower(s);
    if (l.find("ctrl") != std::string::npos) m |= kModCtrl;
    if (l.find("alt") != std::string::npos) m |= kModAlt;
    if (l.find("shift") != std::string::npos) m |= kModShift;
    if (l.find("win") != std::string::npos) m |= kModWin;
    return m;
}

}  // namespace

uint32_t ParseColor(const std::string& s, uint32_t def) {
    // Accepts exactly "#rrggbb" or "#rgb"; anything else yields def.
    if ((s.size() != 7 && s.size() != 4) || s[0] != '#') return def;
    uint32_t v = 0;
    const char* end = s.data() + s.size();
    auto [ptr, ec] = std::from_chars(s.data() + 1, end, v, 16);
    if (ec != std::errc() || ptr != end) return def;
    if (s.size() == 7) return v;
    uint32_t r = (v >> 8) & 0xF, g = (v >> 4) & 0xF, b = v & 0xF;
    return (r * 17) << 16 | (g * 17) << 8 | (b * 17);
}

const char* BarMonitorName(BarMonitor m) {
    switch (m) {
        case BarMonitor::Pointer: return "pointer";
        case BarMonitor::Terminal: return "terminal";
        default: return "focused";
    }
}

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
    if (h.protocol != HostProtocol::Ssh) return {};
    if (!h.user.empty() && (h.user.size() > 100 || h.user[0] == '-' || has(h.user, notUser)))
        return "The user name has characters that can't be used.";
    if (!h.identityFile.empty() &&
        (h.identityFile.size() > 1000 || h.identityFile[0] == '-' || h.identityFile.back() == '\\' ||
         has(h.identityFile, control) || h.identityFile.find('"') != std::string::npos))
        return "The key file's path has characters that can't be used.";
    return {};
}

Json HostToJson(const Host& h) {
    Json j = Json::MakeObject();
    j.set("name", h.name);
    j.set("protocol", h.protocol == HostProtocol::Ssh ? "ssh" : "telnet");
    j.set("host", h.host);
    j.set("port", h.port);
    if (!h.user.empty()) j.set("user", h.user);
    if (!h.identityFile.empty()) j.set("identityFile", h.identityFile);
    return j;
}

Profile ProfileForHost(const Host& h) {
    Profile p;
    const bool ssh = h.protocol == HostProtocol::Ssh;
    p.name = (ssh ? "SSH: " : "Telnet: ") + h.name;
    p.guid = "host:" + p.name;
    p.kind = ssh ? "ssh" : "telnet";
    p.tabColor = ssh ? 0xC0392B : 0x0E7490;
    p.hasTabColor = true;
    p.colorScheme = "Campbell";
    if (ssh) {
        p.commandLine = "ssh.exe -p " + std::to_string(h.port);
        if (!h.user.empty()) p.commandLine += " -l " + h.user;
        if (!h.identityFile.empty()) p.commandLine += " -i \"" + h.identityFile + "\"";
        p.commandLine += " -- " + h.host;  // Nothing after this can be taken for an option.
    } else {
        p.type = ProfileType::Telnet;
        p.telnetHost = h.host;
        p.telnetPort = h.port;
    }
    return p;
}

bool IsPortName(const std::string& port) {
    return !port.empty() && port.size() <= 32 && std::all_of(port.begin(), port.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-';
    });
}

std::string ValidateSerial(const SerialPreset& p) {
    auto oneOf = [](const std::string& v, std::initializer_list<const char*> allowed) {
        return std::any_of(allowed.begin(), allowed.end(), [&](const char* a) { return v == a; });
    };
    const SerialSettings& s = p.serial;
    if (p.name.empty()) return "Enter a name.";
    if (p.name.size() > 100 || std::any_of(p.name.begin(), p.name.end(),
                                           [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; }))
        return "The name is too long or has characters that can't be used.";
    if (!s.port.empty() && !IsPortName(s.port)) return "The port must be a name such as COM3, or asked for each time.";
    if (s.baudRate < 1 || s.baudRate > 20000000) return "Enter the speed in baud, such as 9600 or 115200.";
    if (s.dataBits < 5 || s.dataBits > 8) return "There must be 5 to 8 data bits.";
    if (!oneOf(s.parity, {"none", "odd", "even", "mark", "space"})) return "Unknown parity: " + s.parity;
    if (!oneOf(s.stopBits, {"1", "1.5", "2"})) return "Unknown stop bits: " + s.stopBits;
    if (!oneOf(s.flowControl, {"none", "xonxoff", "rtscts", "dtrdsr"})) return "Unknown flow control: " + s.flowControl;
    if (!oneOf(s.newline, {"cr", "lf", "crlf"})) return "Unknown newline: " + s.newline;
    if (s.charDelayMs < 0 || s.charDelayMs > 1000 || s.lineDelayMs < 0 || s.lineDelayMs > 10000)
        return "The delays can be up to 1000 ms per character and 10000 ms per line.";
    return {};
}

Json SerialToJson(const SerialPreset& p) {
    const SerialSettings& s = p.serial;
    Json j = Json::MakeObject();
    j.set("name", p.name);
    if (!s.port.empty()) j.set("port", s.port);
    j.set("baudRate", s.baudRate);
    j.set("dataBits", s.dataBits);
    j.set("parity", s.parity);
    j.set("stopBits", s.stopBits);
    j.set("flowControl", s.flowControl);
    j.set("charDelayMs", s.charDelayMs);
    j.set("lineDelayMs", s.lineDelayMs);
    j.set("localEcho", s.localEcho);
    j.set("newline", s.newline);
    return j;
}

Profile ProfileForSerial(const SerialPreset& preset) {
    Profile p;
    p.name = "Serial: " + preset.name;
    p.guid = "serial:" + p.name;
    p.type = ProfileType::Serial;
    p.kind = "serial";
    p.tabColor = 0x8E44AD;
    p.hasTabColor = true;
    p.colorScheme = "Campbell";
    p.serial = preset.serial;
    p.askPort = preset.serial.port.empty();
    return p;
}

std::string DescribeSerial(const SerialSettings& s) {
    const char parity = s.parity.empty() ? 'N' : static_cast<char>(std::toupper(static_cast<unsigned char>(s.parity[0])));
    return std::to_string(s.baudRate) + " " + std::to_string(s.dataBits) + parity + s.stopBits;
}

std::string PwshFolderName(const std::string& folder) {
    std::string name = "PowerShell ";
    const size_t dash = folder.find('-');
    name += folder.substr(0, dash);
    if (dash != std::string::npos) {
        std::string channel = folder.substr(dash + 1);  // preview, rc...
        if (!channel.empty()) channel[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(channel[0])));
        name += " " + channel;
    }
    return name;
}

std::string StorePackageMajorVersion(const std::string& target) {
    // The package's folder is named <name>_<version>_<architecture>__<publisher>.
    const size_t slash = target.find_last_of("\\/");
    if (slash == std::string::npos || slash == 0) return {};
    const size_t start = target.find_last_of("\\/", slash - 1);
    const std::string folder = target.substr(start == std::string::npos ? 0 : start + 1, slash - start - 1);
    const size_t underscore = folder.find('_');
    if (underscore == std::string::npos) return {};
    size_t end = underscore + 1;
    while (end < folder.size() && std::isdigit(static_cast<unsigned char>(folder[end]))) ++end;
    if (end == underscore + 1 || end >= folder.size() || folder[end] != '.') return {};
    return folder.substr(underscore + 1, end - underscore - 1);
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
        if (h.protocol == HostProtocol::Ssh && h.name == t.host) return &h;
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
    std::string spec = t.bindAddress.empty() ? "" : ForwardAddress(t.bindAddress) + ":";
    spec += std::to_string(t.listenPort);
    if (t.type != TunnelType::Dynamic) spec += ":" + ForwardAddress(t.targetHost) + ":" + std::to_string(t.targetPort);
    cmd += t.type == TunnelType::Local ? " -L " : t.type == TunnelType::Remote ? " -R " : " -D ";
    return cmd + spec + " -- " + h.host;
}

std::string SetTopLevelJson(const std::string& text, const std::string& key, const Json& value) {
    const size_t n = text.size();
    size_t i = 0;
    auto skipBlank = [&] {
        while (i < n) {
            if (text.compare(i, 2, "//") == 0) {
                i = std::min(n, text.find('\n', i));
            } else if (text.compare(i, 2, "/*") == 0) {
                size_t end = text.find("*/", i + 2);
                i = end == std::string::npos ? n : end + 2;
            } else if (std::isspace(static_cast<unsigned char>(text[i]))) {
                ++i;
            } else {
                break;
            }
        }
    };
    auto skipString = [&] {
        for (++i; i < n && text[i] != '"'; ++i)
            if (text[i] == '\\') ++i;
        i = std::min(n, i + 1);
    };
    auto skipValue = [&] {
        int depth = 0;
        while (i < n) {
            char c = text[i];
            if (c == '"') {
                skipString();
                if (depth == 0) return;
                continue;
            }
            if (text.compare(i, 2, "//") == 0 || text.compare(i, 2, "/*") == 0) {
                if (depth == 0) return;
                skipBlank();
                continue;
            }
            if (c == '{' || c == '[') {
                ++depth;
            } else if (c == '}' || c == ']') {
                if (depth == 0) return;
                ++i;
                if (--depth == 0) return;
                continue;
            } else if (depth == 0 && (c == ',' || std::isspace(static_cast<unsigned char>(c)))) {
                return;
            }
            ++i;
        }
    };

    // Lists of objects, and objects, are easier to read over several lines.
    bool multiline = value.isObject();
    for (size_t k = 0; value.isArray() && k < value.size(); ++k) multiline = multiline || value.at(k).isObject();
    std::string written = value.Dump(multiline ? 2 : 0);
    for (size_t at = 0; multiline && (at = written.find('\n', at)) != std::string::npos; at += 3) written.insert(at + 1, "  ");

    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) i = 3;
    skipBlank();
    if (i >= n || text[i] != '{') return text;
    const size_t insertAt = ++i;
    const std::string quoted = Json(key).Dump(0);
    bool empty = true;
    for (;;) {
        skipBlank();
        if (i < n && text[i] == ',') {
            ++i;
            continue;
        }
        if (i >= n || text[i] != '"') break;
        empty = false;
        size_t keyStart = i;
        skipString();
        bool match = text.compare(keyStart, i - keyStart, quoted) == 0;
        skipBlank();
        if (i >= n || text[i] != ':') return text;
        ++i;
        skipBlank();
        size_t start = i;
        skipValue();
        if (match) return text.substr(0, start) + written + text.substr(i);
        if (i == start) return text;  // malformed
    }
    return text.substr(0, insertAt) + "\n  " + quoted + ": " + written + (empty ? "\n" : ",") +
           text.substr(insertAt);
}

bool ParseKeyChord(const std::string& text, KeyChord& out) {
    out = KeyChord();
    std::string t = Lower(text);
    // Split on '+', but allow a trailing "+" key name like "ctrl+plus" or "ctrl++".
    std::vector<std::string> parts;
    std::string cur;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '+' && !cur.empty()) { parts.push_back(cur); cur.clear(); }
        else if (t[i] == '+' && cur.empty() && i + 1 == t.size()) { cur = "="; }
        else if (t[i] != ' ') cur += t[i];
    }
    if (!cur.empty()) parts.push_back(cur);
    if (parts.empty()) return false;
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        const std::string& m = parts[i];
        if (m == "ctrl" || m == "control") out.mods |= kModCtrl;
        else if (m == "alt") out.mods |= kModAlt;
        else if (m == "shift") out.mods |= kModShift;
        else if (m == "win" || m == "super") out.mods |= kModWin;
        else return false;
    }
    const std::string& key = parts.back();
    if (key.size() == 1 && key[0] >= 'a' && key[0] <= 'z') { out.vk = static_cast<unsigned>('A' + (key[0] - 'a')); return true; }
    if (key.size() == 1 && key[0] >= '0' && key[0] <= '9') { out.vk = static_cast<unsigned>(key[0]); return true; }
    if (key.size() >= 2 && key[0] == 'f' && std::isdigit(static_cast<unsigned char>(key[1]))) {
        int n = std::atoi(key.c_str() + 1);
        if (n >= 1 && n <= 24) { out.vk = 0x70 + static_cast<unsigned>(n - 1); return true; }
    }
    for (const auto& kn : kKeyNames) {
        if (key == kn.name) { out.vk = kn.vk; return true; }
    }
    return false;
}

std::string KeyChordToString(const KeyChord& k) {
    std::string s;
    if (k.mods & kModWin) s += "Win+";
    if (k.mods & kModCtrl) s += "Ctrl+";
    if (k.mods & kModAlt) s += "Alt+";
    if (k.mods & kModShift) s += "Shift+";
    if (k.vk >= 'A' && k.vk <= 'Z') s += static_cast<char>(k.vk);
    else if (k.vk >= '0' && k.vk <= '9') s += static_cast<char>(k.vk);
    else if (k.vk >= 0x70 && k.vk <= 0x87) s += "F" + std::to_string(k.vk - 0x70 + 1);
    else {
        for (const auto& kn : kKeyNames) {
            if (kn.vk == k.vk) {
                std::string n = kn.name;
                if (!n.empty()) n[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(n[0])));
                s += n;
                return s;
            }
        }
        s += "?";
    }
    return s;
}

std::string KeyChordToConfig(const KeyChord& k) { return k.valid() ? Lower(KeyChordToString(k)) : "none"; }

std::string ModsToConfig(uint8_t mods) {
    std::string s;
    auto add = [&](uint8_t mod, const char* name) {
        if (mods & mod) s += (s.empty() ? "" : "+") + std::string(name);
    };
    add(kModWin, "win");
    add(kModCtrl, "ctrl");
    add(kModAlt, "alt");
    add(kModShift, "shift");
    return s.empty() ? "none" : s;
}

const std::vector<ShortcutInfo>& ShortcutList() {
    static const std::vector<ShortcutInfo> list(std::begin(kShortcuts), std::end(kShortcuts));
    return list;
}

std::string ValidateShortcut(const KeyChord& chord, bool everywhere) {
    KeyChord again;
    if (!chord.valid() || !ParseKeyChord(KeyChordToString(chord), again) || !(again == chord))
        return "That key can't be used in a shortcut.";
    if (chord.mods & (kModCtrl | kModAlt | kModWin)) return {};
    if (everywhere) return "A shortcut that works in every program needs Ctrl, Alt or the Windows key.";
    const bool function = chord.vk >= 0x70 && chord.vk <= 0x87;
    const bool navigation = (chord.vk >= 0x21 && chord.vk <= 0x28) || chord.vk == 0x2D || chord.vk == 0x2E;
    if (function || (navigation && (chord.mods & kModShift))) return {};
    return "That key is needed for typing. Add Ctrl, Alt or the Windows key.";
}

std::vector<ColorScheme> BuiltinSchemes() {
    std::vector<ColorScheme> v;
    ColorScheme campbell;
    campbell.name = "Campbell";
    campbell.foreground = 0xCCCCCC; campbell.background = 0x0C0C0C; campbell.cursor = 0xFFFFFF; campbell.selection = 0x3A5A8C;
    const uint32_t cp[16] = {0x0C0C0C, 0xC50F1F, 0x13A10E, 0xC19C00, 0x0037DA, 0x881798, 0x3A96DD, 0xCCCCCC,
                             0x767676, 0xE74856, 0x16C60C, 0xF9F1A5, 0x3B78FF, 0xB4009E, 0x61D6D6, 0xF2F2F2};
    std::copy(cp, cp + 16, campbell.palette);
    v.push_back(campbell);

    ColorScheme light;
    light.name = "One Half Light";
    light.foreground = 0x383A42; light.background = 0xFAFAFA; light.cursor = 0x4F525D; light.selection = 0xBFCEFF;
    const uint32_t lp[16] = {0x383A42, 0xE45649, 0x50A14F, 0xC18301, 0x0184BC, 0xA626A4, 0x0997B3, 0xFAFAFA,
                             0x4F525D, 0xDF6C75, 0x98C379, 0xE4C07A, 0x61AFEF, 0xC577DD, 0x56B5C1, 0xFFFFFF};
    std::copy(lp, lp + 16, light.palette);
    v.push_back(light);

    ColorScheme hc;
    hc.name = "High Contrast";
    hc.foreground = 0xFFFFFF; hc.background = 0x000000; hc.cursor = 0xFFFF00; hc.selection = 0x1AEBFF;
    const uint32_t hp[16] = {0x000000, 0xFF4040, 0x00FF00, 0xFFFF00, 0x6FA8FF, 0xFF66FF, 0x00FFFF, 0xFFFFFF,
                             0xA0A0A0, 0xFF8080, 0x80FF80, 0xFFFF80, 0xA0C8FF, 0xFFA0FF, 0x80FFFF, 0xFFFFFF};
    std::copy(hp, hp + 16, hc.palette);
    v.push_back(hc);

    ColorScheme dracula;
    dracula.name = "Dracula";
    dracula.foreground = 0xF8F8F2; dracula.background = 0x282A36; dracula.cursor = 0xF8F8F2; dracula.selection = 0x44475A;
    const uint32_t dp[16] = {0x21222C, 0xFF5555, 0x50FA7B, 0xF1FA8C, 0xBD93F9, 0xFF79C6, 0x8BE9FD, 0xF8F8F2,
                             0x6272A4, 0xFF6E6E, 0x69FF94, 0xFFFFA5, 0xD6ACFF, 0xFF92DF, 0xA4FFFF, 0xFFFFFF};
    std::copy(dp, dp + 16, dracula.palette);
    v.push_back(dracula);
    return v;
}

Json MergeJson(const Json& base, const Json& overlay) {
    if (!base.isObject() || !overlay.isObject()) return overlay.isNull() ? base : overlay;
    Json out = base;
    for (size_t i = 0; i < overlay.objectSize(); ++i) {
        const std::string& k = overlay.keyAt(i);
        out.set(k, MergeJson(base[k], overlay.valueAt(i)));
    }
    return out;
}

Json DefaultSettingsJson() {
    Json root = Json::MakeObject();
    root.set("$schemaNote", "Termi-nous settings (JSONC: comments and trailing commas allowed)");
    root.set("defaultProfile", "Windows PowerShell");
    root.set("fontFace", "Cascadia Mono");
    root.set("fontSize", 12);
    root.set("scrollback", 10000);
    root.set("theme", "dark");
    root.set("backdrop", "none");
    root.set("opacity", 1.0);
    root.set("copyOnSelect", false);
    root.set("pasteWarnings", true);
    root.set("restoreSession", true);
    root.set("notifications", true);
    root.set("tabBarAutoHide", true);
    root.set("tabBarMonitor", "focused");
    root.set("tabSwitchFKeys", true);
    root.set("tabSwitchModifier", "ctrl+alt");
    root.set("panelWidthPercent", 70);
    root.set("panelHeightPercent", 50);
    root.set("globalHotkey", "ctrl+alt+`");
    root.set("settingsHotkey", "ctrl+alt+space");
    root.set("editorCommand", "code -g \"{path}:{line}\"");

    Json defaults = Json::MakeObject();
    defaults.set("colorScheme", "Campbell");
    root.set("defaults", defaults);

    Json profiles = Json::MakeArray();
    Json serial = Json::MakeObject();
    serial.set("name", "Serial COM1");
    serial.set("type", "serial");
    serial.set("icon", "\xE2\x8C\x81");
    serial.set("tabColor", "#8E44AD");
    Json ser = Json::MakeObject();
    ser.set("port", "COM1");
    ser.set("baudRate", 115200);
    ser.set("dataBits", 8);
    ser.set("parity", "none");
    ser.set("stopBits", "1");
    ser.set("flowControl", "none");
    ser.set("charDelayMs", 0);
    ser.set("lineDelayMs", 0);
    ser.set("localEcho", false);
    serial.set("serial", ser);
    profiles.push(serial);
    root.set("profiles", profiles);

    root.set("schemes", Json::MakeArray());

    Json triggers = Json::MakeArray();
    const char* trig[][2] = {{"\\b(ERROR|FATAL|FAIL(ED)?)\\b", "#FF5555"}, {"\\bWARN(ING)?\\b", "#F1C40F"}};
    for (auto& t : trig) {
        Json o = Json::MakeObject();
        o.set("pattern", t[0]);
        o.set("color", t[1]);
        o.set("notify", false);
        triggers.push(o);
    }
    root.set("triggers", triggers);

    Json commands = Json::MakeArray();
    const char* cmds[][2] = {{"git pull", "git pull"}, {"git status", "git status"}, {"npm install", "npm install"},
                             {"docker compose up", "docker compose up"}};
    for (auto& c : cmds) {
        Json o = Json::MakeObject();
        o.set("name", c[0]);
        o.set("command", c[1]);
        commands.push(o);
    }
    root.set("commands", commands);

    Json keys = Json::MakeObject();
    for (auto& kb : kShortcuts) keys.set(kb.action, kb.chord);
    root.set("keybindings", keys);
    return root;
}

Settings ParseSettings(const Json& root) {
    Settings s;
    s.defaultProfile = root["defaultProfile"].asString();
    s.fontFace = root["fontFace"].asString(s.fontFace);
    s.fontSize = std::clamp(root["fontSize"].asNumber(s.fontSize), 6.0, 72.0);
    s.scrollback = std::clamp(root["scrollback"].asInt(s.scrollback), 0, 1000000);
    s.padding = root["padding"].asNumber(s.padding);
    s.cursorBlink = root["cursorBlink"].asBool(s.cursorBlink);
    s.copyOnSelect = root["copyOnSelect"].asBool(s.copyOnSelect);
    s.pasteWarnings = root["pasteWarnings"].asBool(s.pasteWarnings);
    s.restoreSession = root["restoreSession"].asBool(s.restoreSession);
    s.notifications = root["notifications"].asBool(s.notifications);
    s.clipboardHistory = root["clipboardHistory"].asBool(s.clipboardHistory);
    s.theme = root["theme"].asString(s.theme);
    s.backdrop = root["backdrop"].asString(s.backdrop);
    s.opacity = std::clamp(root["opacity"].asNumber(s.opacity), 0.2, 1.0);
    s.tabBarAutoHide = root["tabBarAutoHide"].asBool(s.tabBarAutoHide);
    std::string monitor = root["tabBarMonitor"].asString("focused");
    if (monitor == "pointer") s.tabBarMonitor = BarMonitor::Pointer;
    else if (monitor == "terminal") s.tabBarMonitor = BarMonitor::Terminal;
    else if (monitor != "focused") s.warnings.push_back("Invalid tabBarMonitor: " + monitor);
    const Json& order = root["sectionOrder"];
    for (size_t i = 0; order.isArray() && i < order.size(); ++i) s.sectionOrder.push_back(order.at(i).asString());
    const Json& hidden = root["hiddenSections"];
    for (size_t i = 0; hidden.isArray() && i < hidden.size(); ++i) s.hiddenSections.push_back(hidden.at(i).asString());
    s.tabSwitchFKeys = root["tabSwitchFKeys"].asBool(s.tabSwitchFKeys);
    s.tabSwitchMods = ParseMods(root["tabSwitchModifier"].asString("ctrl+alt"));
    s.panelWidthPercent = std::clamp(root["panelWidthPercent"].asNumber(s.panelWidthPercent), 20.0, 100.0);
    s.panelHeightPercent = std::clamp(root["panelHeightPercent"].asNumber(s.panelHeightPercent), 15.0, 100.0);
    std::string hk = root["globalHotkey"].asString("ctrl+alt+`");
    if (!hk.empty() && hk != "none" && !ParseKeyChord(hk, s.globalHotkey))
        s.warnings.push_back("Invalid globalHotkey: " + hk);
    hk = root["settingsHotkey"].asString("ctrl+alt+space");
    if (!hk.empty() && hk != "none" && !ParseKeyChord(hk, s.settingsHotkey))
        s.warnings.push_back("Invalid settingsHotkey: " + hk);
    s.editorCommand = root["editorCommand"].asString(s.editorCommand);
    s.logDirectory = root["logDirectory"].asString();

    // Schemes: built-ins, overridden/extended by user schemes.
    s.schemes = BuiltinSchemes();
    const Json& schemes = root["schemes"];
    for (size_t i = 0; i < schemes.size(); ++i) {
        ColorScheme cs = SchemeFromJson(schemes.at(i));
        auto it = std::find_if(s.schemes.begin(), s.schemes.end(), [&](const ColorScheme& c) { return c.name == cs.name; });
        if (it != s.schemes.end()) *it = cs; else s.schemes.push_back(cs);
    }

    // Profiles with inheritance: defaults <- inherited profile chain <- own values.
    const Json& defaults = root["defaults"];
    const Json& profiles = root["profiles"];
    auto findRaw = [&](const std::string& name) -> const Json* {
        for (size_t i = 0; i < profiles.size(); ++i)
            if (profiles.at(i)["name"].asString() == name) return &profiles.at(i);
        return nullptr;
    };
    for (size_t i = 0; i < profiles.size(); ++i) {
        const Json& raw = profiles.at(i);
        std::vector<const Json*> chain{&raw};
        const Json* cur = &raw;
        for (int depth = 0; depth < 8 && (*cur)["inherits"].isString(); ++depth) {
            const Json* parent = findRaw((*cur)["inherits"].asString());
            if (!parent || parent == &raw) {
                s.warnings.push_back("Profile '" + raw["name"].asString() + "' inherits unknown profile");
                break;
            }
            chain.push_back(parent);
            cur = parent;
        }
        Json effective = defaults.isObject() ? defaults : Json::MakeObject();
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) effective = MergeJson(effective, **it);
        effective.set("name", raw["name"].asString("Unnamed"));
        s.profiles.push_back(ProfileFromJson(effective));
    }

    const Json& triggers = root["triggers"];
    for (size_t i = 0; i < triggers.size(); ++i) {
        const Json& t = triggers.at(i);
        Trigger tr;
        tr.pattern = t["pattern"].asString();
        if (tr.pattern.empty()) continue;
        if (t["color"].isString()) { tr.color = ParseColor(t["color"].asString(), 0xFF5555); tr.hasColor = true; }
        tr.notify = t["notify"].asBool(false);
        tr.caseSensitive = t["caseSensitive"].asBool(false);
        s.triggers.push_back(tr);
    }

    const Json& commands = root["commands"];
    for (size_t i = 0; i < commands.size(); ++i) {
        QuickCommand qc;
        qc.name = commands.at(i)["name"].asString();
        qc.command = commands.at(i)["command"].asString();
        if (!qc.command.empty()) {
            if (qc.name.empty()) qc.name = qc.command;
            s.commands.push_back(qc);
        }
    }

    // Key bindings: defaults then user overrides; then conflict detection.
    for (auto& kb : kShortcuts) {
        KeyChord k;
        if (ParseKeyChord(kb.chord, k)) s.keybindings[kb.action] = k;
    }
    const Json& keys = root["keybindings"];
    for (size_t i = 0; i < keys.objectSize(); ++i) {
        std::string chord = keys.valueAt(i).asString();
        KeyChord k;
        if (chord.empty() || chord == "none") {
            s.keybindings.erase(keys.keyAt(i));
        } else if (ParseKeyChord(chord, k)) {
            s.keybindings[keys.keyAt(i)] = k;
        } else {
            s.warnings.push_back("Invalid key binding for " + keys.keyAt(i) + ": " + chord);
        }
    }
    const Json& hosts = root["hosts"];
    for (size_t i = 0; hosts.isArray() && i < hosts.size(); ++i) {
        const Json& j = hosts.at(i);
        Host h;
        const std::string protocol = j["protocol"].asString("ssh");
        h.protocol = protocol == "telnet" ? HostProtocol::Telnet : HostProtocol::Ssh;
        h.name = j["name"].asString(j["host"].asString());
        h.host = j["host"].asString();
        h.port = j["port"].asInt(DefaultPort(h.protocol));
        h.user = j["user"].asString();
        h.identityFile = j["identityFile"].asString();
        std::string error = protocol == "ssh" || protocol == "telnet" ? ValidateHost(h) : "Unknown protocol: " + protocol;
        Profile p = ProfileForHost(h);
        if (error.empty() && s.FindProfile(p.name)) error = "The name is used more than once.";
        if (!error.empty()) {
            s.warnings.push_back("Host " + h.name + " was skipped: " + error);
            continue;
        }
        if (root["defaults"]["colorScheme"].isString()) p.colorScheme = root["defaults"]["colorScheme"].asString();
        s.hosts.push_back(h);
        s.profiles.push_back(p);
    }
    const Json& tunnels = root["tunnels"];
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
            s.warnings.push_back("Tunnel " + t.name + " was skipped: " + error);
            continue;
        }
        if (t.type == TunnelType::Dynamic) {
            t.targetHost = "localhost";
            t.targetPort = 0;
        }
        s.tunnels.push_back(t);
    }
    if (const Json& tftp = root["tftp"]; tftp.isObject()) {
        s.tftp.folder = tftp["folder"].asString();
        s.tftp.address = tftp["address"].asString(s.tftp.address);
        s.tftp.port = tftp["port"].asInt(s.tftp.port);
        s.tftp.allowUploads = tftp["allowUploads"].asBool(s.tftp.allowUploads);
        s.tftp.allowOverwrite = tftp["allowOverwrite"].asBool(s.tftp.allowOverwrite);
        if (s.tftp.port < 1 || s.tftp.port > 65535) {
            s.warnings.push_back("The TFTP port must be between 1 and 65535; 69 is used.");
            s.tftp.port = 69;
        }
    }
    const Json& serialPorts = root["serialPorts"];
    for (size_t i = 0; serialPorts.isArray() && i < serialPorts.size(); ++i) {
        const Json& j = serialPorts.at(i);
        SerialPreset preset;
        SerialSettings& ss = preset.serial;
        preset.name = j["name"].asString();
        ss.port = j["port"].asString();
        ss.baudRate = j["baudRate"].asInt(ss.baudRate);
        ss.dataBits = j["dataBits"].asInt(ss.dataBits);
        ss.parity = Lower(j["parity"].asString(ss.parity));
        ss.stopBits = j["stopBits"].isNumber() ? (j["stopBits"].asNumber() == 1.5 ? "1.5" : std::to_string(j["stopBits"].asInt()))
                                               : j["stopBits"].asString(ss.stopBits);
        ss.flowControl = Lower(j["flowControl"].asString(ss.flowControl));
        ss.charDelayMs = j["charDelayMs"].asInt(ss.charDelayMs);
        ss.lineDelayMs = j["lineDelayMs"].asInt(ss.lineDelayMs);
        ss.localEcho = j["localEcho"].asBool(ss.localEcho);
        ss.newline = Lower(j["newline"].asString(ss.newline));
        std::string error = ValidateSerial(preset);
        Profile p = ProfileForSerial(preset);
        if (error.empty() && s.FindProfile(p.name)) error = "The name is used more than once.";
        if (!error.empty()) {
            s.warnings.push_back("Serial port " + preset.name + " was skipped: " + error);
            continue;
        }
        if (root["defaults"]["colorScheme"].isString()) p.colorScheme = root["defaults"]["colorScheme"].asString();
        s.serialPorts.push_back(preset);
        s.profiles.push_back(p);
    }
    std::map<KeyChord, std::string> seen;
    for (const auto& [action, chord] : s.keybindings) {
        auto it = seen.find(chord);
        if (it != seen.end())
            s.warnings.push_back("Shortcut conflict: " + KeyChordToString(chord) + " is bound to both '" + it->second +
                                 "' and '" + action + "'");
        else
            seen[chord] = action;
        if (s.tabSwitchFKeys && chord.vk >= 0x70 && chord.vk <= 0x7B && chord.mods == s.tabSwitchMods)
            s.warnings.push_back("Shortcut conflict: " + KeyChordToString(chord) + " (" + action +
                                 ") overlaps F-key tab switching");
    }
    return s;
}

const Profile* Settings::FindProfile(const std::string& nameOrGuid) const {
    for (const auto& p : profiles)
        if (p.guid == nameOrGuid || p.name == nameOrGuid) return &p;
    return nullptr;
}

const Profile& Settings::DefaultProfile() const {
    if (const Profile* p = FindProfile(defaultProfile)) return *p;
    for (const auto& p : profiles)
        if (!p.hidden && p.type == ProfileType::Local) return p;
    static Profile fallback = [] {
        Profile p;
        p.name = "Command Prompt";
        p.commandLine = "cmd.exe";
        return p;
    }();
    return profiles.empty() ? fallback : profiles.front();
}

const ColorScheme& Settings::SchemeFor(const Profile& p) const {
    for (const auto& s : schemes)
        if (s.name == p.colorScheme) return s;
    if (theme == "light") {
        for (const auto& s : schemes)
            if (s.name == "One Half Light") return s;
    }
    if (theme == "highContrast") {
        for (const auto& s : schemes)
            if (s.name == "High Contrast") return s;
    }
    return schemes.front();
}

#ifdef _WIN32

std::wstring SettingsDirectory() {
    PWSTR path = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &path))) {
        dir = std::wstring(path) + L"\\Termi-nous";
        CoTaskMemFree(path);
    } else {
        dir = L".\\Termi-nous";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::wstring SettingsPath() { return SettingsDirectory() + L"\\settings.json"; }

namespace {

bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring ExpandEnv(const std::wstring& s) {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = ExpandEnvironmentStringsW(s.c_str(), buf, static_cast<DWORD>(std::size(buf)));
    return (n > 0 && n <= std::size(buf)) ? std::wstring(buf) : s;
}

Profile MakeLocal(const std::string& name, const std::string& cmd, const std::string& icon, const std::string& kind,
                  uint32_t color) {
    Profile p;
    p.name = name;
    p.guid = "dyn:" + name;
    p.commandLine = cmd;
    p.icon = icon;
    p.kind = kind;
    p.tabColor = color;
    p.hasTabColor = true;
    p.dynamic = true;
    p.colorScheme = "Campbell";
    return p;
}

// Where a Microsoft Store app alias, such as WindowsApps\pwsh.exe, leads. Empty if it isn't one.
std::wstring AppAliasTarget(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    std::vector<unsigned char> buf(MAXIMUM_REPARSE_DATA_BUFFER_SIZE);
    DWORD got = 0;
    const BOOL ok = DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, nullptr, 0, buf.data(), static_cast<DWORD>(buf.size()),
                                    &got, nullptr);
    CloseHandle(h);
    // The tag, the data's length and a reserved word, then a version and three strings: the package, the app and
    // the program.
    constexpr DWORD kAppExecLink = 0x8000001B;
    if (!ok || got < 12 || *reinterpret_cast<const DWORD*>(buf.data()) != kAppExecLink) return {};
    const auto* text = reinterpret_cast<const wchar_t*>(buf.data() + 12);
    const size_t count = (got - 12) / sizeof(wchar_t);
    std::vector<std::wstring> parts(1);
    for (size_t i = 0; i < count && parts.size() <= 3; ++i) {
        if (text[i]) parts.back() += text[i];
        else parts.emplace_back();
    }
    return parts.size() >= 3 ? parts[2] : std::wstring();
}

// Every PowerShell 7 or later that is installed in the usual places: by its installer under Program Files (including
// side-by-side previews and older versions), from the Microsoft Store, as a .NET tool, or with Scoop.
void DiscoverPwsh(std::vector<Profile>& out) {
    auto add = [&](const std::string& name, const std::wstring& path) {
        for (const Profile& p : out)
            if (p.name == name) return;
        out.push_back(MakeLocal(name, WideToUtf8(L"\"" + path + L"\" -NoLogo"), "PS7", "local", 0x5391FE));
    };
    for (const auto& [root, suffix] : {std::pair<const wchar_t*, const char*>{L"%ProgramFiles%", ""},
                                       {L"%ProgramFiles(x86)%", " (x86)"}}) {
        const std::wstring base = ExpandEnv(std::wstring(root) + L"\\PowerShell\\");
        if (base.find(L'%') != std::wstring::npos) continue;  // no such folder variable, as on 32-bit Windows
        std::vector<std::wstring> folders;
        WIN32_FIND_DATAW fd;
        HANDLE find = FindFirstFileW((base + L"*").c_str(), &fd);
        if (find == INVALID_HANDLE_VALUE) continue;
        do {
            const std::wstring folder = fd.cFileName;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && folder != L"." && folder != L".." &&
                FileExists(base + folder + L"\\pwsh.exe"))
                folders.push_back(folder);
        } while (FindNextFileW(find, &fd));
        FindClose(find);
        std::sort(folders.begin(), folders.end());  // 7 before 7-preview
        for (const auto& folder : folders) add(PwshFolderName(WideToUtf8(folder)) + suffix, base + folder + L"\\pwsh.exe");
    }

    const std::wstring apps = ExpandEnv(L"%LOCALAPPDATA%\\Microsoft\\WindowsApps\\");
    for (const auto& [alias, channel] : {std::pair<const wchar_t*, const char*>{L"pwsh.exe", ""},
                                         {L"pwsh-preview.exe", " Preview"}}) {
        const std::wstring target = AppAliasTarget(apps + alias);
        if (target.empty()) continue;
        const std::string major = StorePackageMajorVersion(WideToUtf8(target));
        add("PowerShell" + (major.empty() ? "" : " " + major) + channel + " (Store)", apps + alias);
    }

    const std::wstring tool = ExpandEnv(L"%USERPROFILE%\\.dotnet\\tools\\pwsh.exe");
    if (FileExists(tool)) add("PowerShell (.NET tool)", tool);

    std::wstring scoop = ExpandEnv(L"%SCOOP%");
    if (scoop.find(L'%') != std::wstring::npos) scoop = ExpandEnv(L"%USERPROFILE%\\scoop");
    for (const auto& [app, name] : {std::pair<const wchar_t*, const char*>{L"pwsh", "PowerShell (Scoop)"},
                                    {L"pwsh-preview", "PowerShell Preview (Scoop)"}}) {
        const std::wstring path = scoop + L"\\apps\\" + app + L"\\current\\pwsh.exe";
        if (FileExists(path)) add(name, path);
    }
}

}  // namespace

std::vector<Profile> DiscoverProfiles() {
    std::vector<Profile> out;
    out.push_back(MakeLocal("Windows PowerShell", "powershell.exe -NoLogo", "PS", "local", 0x2D7DD2));
    // The 32-bit one, for modules and COM objects that only come in 32 bits.
    const std::wstring wow = ExpandEnv(L"%SystemRoot%\\SysWOW64\\WindowsPowerShell\\v1.0\\powershell.exe");
    if (FileExists(wow))
        out.push_back(MakeLocal("Windows PowerShell (x86)", WideToUtf8(L"\"" + wow + L"\" -NoLogo"), "PS", "local",
                                0x2D7DD2));
    DiscoverPwsh(out);

    out.push_back(MakeLocal("Command Prompt", "cmd.exe", "C:\\", "local", 0x6C7A89));

    std::wstring gitBash = ExpandEnv(L"%ProgramFiles%\\Git\\bin\\bash.exe");
    if (FileExists(gitBash))
        out.push_back(MakeLocal("Git Bash", WideToUtf8(L"\"" + gitBash + L"\" --login -i"), "git", "local", 0xF05032));

    // WSL distributions from the registry.
    HKEY lxss;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss", 0, KEY_READ, &lxss) ==
        ERROR_SUCCESS) {
        wchar_t sub[256];
        for (DWORD i = 0;; ++i) {
            DWORD len = static_cast<DWORD>(std::size(sub));
            if (RegEnumKeyExW(lxss, i, sub, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            wchar_t name[256];
            DWORD cb = sizeof(name);
            if (RegGetValueW(lxss, sub, L"DistributionName", RRF_RT_REG_SZ, nullptr, name, &cb) == ERROR_SUCCESS) {
                std::string n = WideToUtf8(name);
                if (n.rfind("docker-desktop", 0) == 0) continue;
                Profile p = MakeLocal(n + " (WSL)", "wsl.exe -d " + n + " --cd ~", "\xF0\x9F\x90\xA7", "wsl", 0xE95420);
                out.push_back(p);
            }
        }
        RegCloseKey(lxss);
    }

    // SSH hosts from %USERPROFILE%\.ssh\config (uses the built-in OpenSSH client).
    std::wstring sshConfig = ExpandEnv(L"%USERPROFILE%\\.ssh\\config");
    std::ifstream in(sshConfig);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string key;
        ls >> key;
        if (Lower(key) != "host") continue;
        std::string host;
        while (ls >> host) {
            if (host.find_first_of("*?!") != std::string::npos) continue;
            Profile p = MakeLocal("SSH: " + host, "ssh.exe " + host, "\xF0\x9F\x94\x90", "ssh", 0xC0392B);
            out.push_back(p);
        }
    }
    return out;
}

bool UpdateSettingsFile(const std::vector<std::pair<std::string, Json>>& values, std::string* error) {
    const std::wstring path = SettingsPath();
    std::string text;
    {
        std::ifstream in(path, std::ios::binary);
        std::ostringstream ss;
        if (in) ss << in.rdbuf();
        text = ss.str();
    }
    if (text.empty()) text = DefaultSettingsJson().Dump(2);
    Json parsed;
    std::string parseError;
    if (!Json::Parse(text, parsed, &parseError)) {
        if (error) *error = "settings.json has an error (" + parseError + ")";
        return false;
    }
    for (const auto& [key, value] : values) text = SetTopLevelJson(text, key, value);
    if (!Json::Parse(text, parsed, &parseError)) {
        if (error) *error = "the result would not be valid (" + parseError + ")";
        return false;
    }
    // Replace the file in one step, so that a failure can't leave it half written.
    const std::wstring temp = path + L".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << text;
        out.flush();
        if (!out) {
            if (error) *error = "settings.json.tmp could not be written";
            return false;
        }
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        if (error) *error = WideToUtf8(LastErrorMessage());
        DeleteFileW(temp.c_str());
        return false;
    }
    return true;
}

Settings LoadSettings() {
    std::wstring path = SettingsPath();
    Json root;
    std::string text;
    {
        std::ifstream in(path, std::ios::binary);
        if (in) {
            std::ostringstream ss;
            ss << in.rdbuf();
            text = ss.str();
        }
    }
    std::string parseError;
    bool parsed = false;
    if (text.empty()) {
        root = DefaultSettingsJson();
        std::ofstream out(path, std::ios::binary);
        out << root.Dump(2);
        parsed = true;
    } else {
        parsed = Json::Parse(text, root, &parseError);
        if (!parsed) root = DefaultSettingsJson();
    }
    Settings s = ParseSettings(root);
    if (!parsed) s.warnings.insert(s.warnings.begin(), "settings.json could not be parsed (" + parseError + "); using defaults");

    // Append discovered profiles that the user hasn't defined explicitly.
    for (Profile& p : DiscoverProfiles()) {
        if (s.FindProfile(p.name)) continue;
        const Json& defaults = root["defaults"];
        if (defaults["colorScheme"].isString()) p.colorScheme = defaults["colorScheme"].asString();
        s.profiles.push_back(p);
    }
    return s;
}

#endif  // _WIN32

}  // namespace tn
