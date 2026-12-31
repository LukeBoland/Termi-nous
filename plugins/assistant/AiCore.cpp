#include "AiCore.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <regex>
#include <set>

namespace tn::ai {

namespace {

bool StartsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Trim(const std::string& s) {
    const size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

// A local server's error: {"error":{"message":...}} (Ollama, LM Studio) or {"error":"..."} (older servers).
std::string LocalError(const Json& d) {
    if (d["error"].isString()) return d["error"].asString();
    return d["error"]["message"].asString();
}

// An answer's content blocks as they go back: after a fallback part-way through, the thinking and tool calls of the
// model that declined are left out (the fallback block stays where it was); empty text blocks are left out.
Json EchoContent(const Json& content) {
    size_t lastFallback = std::string::npos;
    for (size_t i = 0; i < content.size(); ++i)
        if (content.at(i)["type"].asString() == "fallback") lastFallback = i;
    Json out = Json::MakeArray();
    for (size_t i = 0; i < content.size(); ++i) {
        const Json& b = content.at(i);
        const std::string type = b["type"].asString();
        if (lastFallback != std::string::npos && i < lastFallback &&
            (type == "thinking" || type == "redacted_thinking" || type == "tool_use" || type == "server_tool_use"))
            continue;
        if (type == "text" && b["text"].asString().empty()) continue;
        out.push(b);
    }
    return out;
}

}  // namespace

std::string RiskyCommand(const std::string& command) {
    using std::regex;
    static const struct {
        regex pattern;
        const char* why;
    } kRisks[] = {
        {regex(R"((^|[\s;&|(])(rm|rmdir)\s+(-[a-z]*[rf]|--recursive|--force))", regex::icase), "It deletes files, recursively or forced."},
        {regex(R"((^|[\s;&|(])(del|erase)\s.*(/s|/q))", regex::icase), "It deletes files."},
        {regex(R"((^|[\s;&|(])(rd|rmdir)\s.*/s)", regex::icase), "It deletes a folder and everything in it."},
        {regex(R"(remove-item\b.*-(recurse|force))", regex::icase), "It deletes files, recursively or forced."},
        {regex(R"((^|[\s;&|(])(format|mkfs(\.\w+)?|diskpart|fdisk|parted|wipefs)\b)", regex::icase), "It formats or partitions a disk."},
        {regex(R"((^|[\s;&|(])dd\s.*\bof=)", regex::icase), "It writes straight to a file or device."},
        {regex(R"((^|[\s;&|(])(shutdown|reboot|halt|poweroff)\b|stop-computer|restart-computer)", regex::icase), "It shuts down or restarts the computer."},
        {regex(R"(git\s+(reset\s+--hard|clean\s+-[a-z]*f|push\s+.*(--force|-f\b)|checkout\s+--\s|branch\s+-D))", regex::icase), "It throws away Git work or rewrites what others have."},
        {regex(R"(\b(drop|truncate)\s+(table|database|schema)\b)", regex::icase), "It deletes database tables or data."},
        {regex(R"((^|[\s;&|(])(chmod|chown|icacls|takeown)\s.*(-R|/t|/r)\b)", regex::icase), "It changes permissions on many files at once."},
        {regex(R"((curl|wget|iwr|invoke-webrequest|irm|invoke-restmethod)\b.*\|\s*(sh|bash|iex|invoke-expression|python|pwsh|powershell))", regex::icase), "It runs a script downloaded from the internet."},
        {regex(R"((^|[\s;&|(])(kill|pkill|killall|taskkill|stop-process)\b)", regex::icase), "It ends running programs."},
        {regex(R"((^|[^>])>\s*[^\s&|>])"), "It overwrites a file with >."},
        {regex(R"((^|[\s;&|(])(sudo|runas)\b)", regex::icase), "It runs as an administrator."},
        {regex(R"(reg(\.exe)?\s+(delete|add)\b|remove-itemproperty|set-itemproperty\s+.*hk(lm|cu))", regex::icase), "It changes the Windows registry."},
    };
    for (const auto& r : kRisks)
        if (std::regex_search(command, r.pattern)) return r.why;
    return {};
}

bool OnlyLooks(const std::string& command) {
    // Nothing that redirects, substitutes, expands or escapes, or puts a second command where it isn't seen as one.
    if (command.empty() || command.find_first_of("<>`$(){}%^\\\n\r\"'@#!") != std::string::npos ||
        command.find("//") != std::string::npos)
        return false;
    static const std::set<std::string> any = {"ls",   "cat",  "head", "tail",   "grep",    "wc",        "echo",          "df",
                                              "du",   "free", "ps",   "uptime", "tasklist", "dir",      "findstr",       "get-childitem",
                                              "stat", "get-process", "get-service", "select-string", "test-path"};
    static const std::set<std::string> alone = {"pwd", "whoami", "hostname", "ver", "get-location", "ipconfig", "ipconfig /all", "uname", "uname -a",
                                                "id", "date /t", "git status", "git log", "git diff", "git branch", "git log --oneline",
                                                "docker ps", "docker ps -a", "docker images"};
    std::string rest = command + ";";
    size_t start = 0;
    for (size_t i = 0; i < rest.size(); ++i) {
        const char c = rest[i];
        if (c != ';' && c != '|' && c != '&') continue;
        // "a & b" and "a &" start something of their own; only && does what ; does.
        const bool pair = i + 1 < rest.size() && rest[i + 1] == c;
        if (c == '&' && !pair) return false;
        std::string part = Lower(rest.substr(start, i - start));
        part.erase(0, part.find_first_not_of(' '));
        part.erase(part.find_last_not_of(' ') + 1);
        if (!alone.count(part) && !any.count(part.substr(0, part.find(' ')))) return false;
        if (pair) ++i;
        start = i + 1;
        if (start == rest.size() - 1 && c != ';') return false;  // it ends in | or &&
        if (rest.find_first_not_of(" ;", start) == std::string::npos) break;
    }
    return true;
}

std::string CommandFromAnswer(const std::string& answer) {
    // The last ``` fence pair.
    const size_t close = answer.rfind("```");
    if (close == std::string::npos || close == 0) return {};
    const size_t open = answer.rfind("```", close - 1);
    if (open == std::string::npos) return {};
    std::string block = answer.substr(open + 3, close - open - 3);
    const size_t firstLine = block.find('\n');
    if (firstLine == std::string::npos) return {};
    block = block.substr(firstLine + 1);  // after the language name
    while (!block.empty() && (block.back() == '\n' || block.back() == '\r' || block.back() == ' ')) block.pop_back();
    while (!block.empty() && (block.front() == ' ' || block.front() == '\t')) block.erase(0, 1);
    if (block.empty() || block.find('\n') != std::string::npos) return {};
    // A shell's prompt written before the command.
    for (const char* prompt : {"$ ", "> ", "PS> ", "# "})
        if (block.rfind(prompt, 0) == 0) block.erase(0, std::char_traits<char>::length(prompt));
    return block;
}

// Whether `command` would type exactly what it shows: no control characters (ESC, DEL, C1) and none of the invisible
// ones that change how text is shown (bidirectional marks, zero-width spaces).
bool PlainCommand(const std::string& command) {
    for (size_t i = 0; i < command.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(command[i]);
        if ((c < 0x20 && c != '\t') || c == 0x7F) return false;
        const unsigned char n1 = i + 1 < command.size() ? static_cast<unsigned char>(command[i + 1]) : 0;
        const unsigned char n2 = i + 2 < command.size() ? static_cast<unsigned char>(command[i + 2]) : 0;
        if (c == 0xC2 && n1 >= 0x80 && n1 <= 0x9F) return false;                                        // U+0080-009F
        if (c == 0xE2 && n1 == 0x80 && ((n2 >= 0x8B && n2 <= 0x8F) || (n2 >= 0xAA && n2 <= 0xAE))) return false;  // U+200B-200F, U+202A-202E
        if (c == 0xE2 && n1 == 0x81 && n2 >= 0xA6 && n2 <= 0xA9) return false;                          // U+2066-2069
        if (c == 0xEF && n1 == 0xBB && n2 == 0xBF) return false;                                        // U+FEFF
    }
    return true;
}

namespace {
constexpr unsigned kShift = 1, kCtrl = 2, kAlt = 4;
struct NamedKey {
    const char* name;
    unsigned vk;
};
// Windows virtual-key codes.
constexpr NamedKey kNamedKeys[] = {
    {"enter", 0x0D},    {"return", 0x0D},  {"tab", 0x09},      {"esc", 0x1B},       {"escape", 0x1B},
    {"backspace", 0x08}, {"delete", 0x2E}, {"del", 0x2E},      {"insert", 0x2D},    {"ins", 0x2D},
    {"up", 0x26},       {"down", 0x28},    {"left", 0x25},     {"right", 0x27},     {"home", 0x24},
    {"end", 0x23},      {"pageup", 0x21},  {"pgup", 0x21},     {"pagedown", 0x22},  {"pgdn", 0x22},
    {"space", 0x20},
};

std::string KeyLabel(const KeyPress& k) {
    std::string label;
    if (k.mods & kCtrl) label += "Ctrl+";
    if (k.mods & kAlt) label += "Alt+";
    if (k.mods & kShift) label += "Shift+";
    for (const NamedKey& n : kNamedKeys) {
        if (n.vk != k.vk) continue;
        std::string name = n.name;
        if (name == "esc") name = "Esc";
        else if (name == "pageup") name = "PageUp";
        else if (name == "pagedown") name = "PageDown";
        else name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
        return label + name;
    }
    if (k.vk >= 0x70 && k.vk <= 0x7B) return label + "F" + std::to_string(k.vk - 0x70 + 1);
    return label + std::string(1, static_cast<char>(k.vk));
}
}  // namespace

bool ParseKeyName(const std::string& name, KeyPress& out) {
    out = KeyPress();
    std::string rest = name;
    while (!rest.empty() && rest.front() == ' ') rest.erase(0, 1);
    while (!rest.empty() && rest.back() == ' ') rest.pop_back();
    if (rest.size() == 2 && rest[0] == '^' && std::isalpha(static_cast<unsigned char>(rest[1]))) rest = "ctrl+" + rest.substr(1);
    unsigned mods = 0;
    for (;;) {
        const size_t plus = rest.find('+');
        if (plus == std::string::npos || plus == 0 || plus + 1 == rest.size()) break;
        const std::string mod = Lower(rest.substr(0, plus));
        if (mod == "ctrl" || mod == "control") mods |= kCtrl;
        else if (mod == "alt") mods |= kAlt;
        else if (mod == "shift") mods |= kShift;
        else return false;
        rest = rest.substr(plus + 1);
    }
    const std::string key = Lower(rest);
    unsigned vk = 0;
    for (const NamedKey& n : kNamedKeys)
        if (key == n.name) vk = n.vk;
    if (!vk && key.size() >= 2 && key.size() <= 3 && key[0] == 'f') {
        const int n = std::atoi(key.c_str() + 1);
        if (n >= 1 && n <= 12 && std::to_string(n) == key.substr(1)) vk = 0x70 + static_cast<unsigned>(n - 1);
    }
    if (!vk && key.size() == 1 && std::isalnum(static_cast<unsigned char>(key[0]))) {
        if (!mods) return false;  // a lone character is text
        vk = static_cast<unsigned>(std::toupper(static_cast<unsigned char>(key[0])));
        if ((mods & kCtrl) && !(vk >= 'A' && vk <= 'Z')) return false;
    }
    if (!vk) return false;
    if ((mods & kCtrl) && vk == 0x20) mods &= ~kShift;
    out.vk = vk;
    out.mods = mods;
    return true;
}

bool ParseKeys(const Json& keys, std::vector<KeyPress>& out, std::string& error) {
    out.clear();
    if (!keys.isArray() || keys.size() == 0) {
        error = "Give keys: a list of {\"text\": ...} and {\"key\": ...}.";
        return false;
    }
    if (keys.size() > kMaxKeyPresses) {
        error = "At most " + std::to_string(kMaxKeyPresses) + " keys at a time.";
        return false;
    }
    size_t typed = 0;
    for (size_t i = 0; i < keys.size(); ++i) {
        const Json& item = keys.at(i);
        const bool hasText = item.isObject() && item["text"].isString(), hasKey = item.isObject() && item["key"].isString();
        KeyPress k;
        if (hasText == hasKey) {
            error = "Each entry needs either \"text\" or \"key\".";
            return false;
        }
        if (hasText) {
            k.text = item["text"].asString();
            if (k.text.empty()) {
                error = "A text entry is empty.";
                return false;
            }
            if (k.text.find_first_of("\r\n") != std::string::npos) {
                error = "Text can't hold a line break: send {\"key\": \"Enter\"} between lines.";
                return false;
            }
            if (!PlainCommand(k.text)) {
                error = "Text has control or invisible characters: use a key entry (such as Ctrl+C or Esc) for those.";
                return false;
            }
            typed += k.text.size();
        } else if (!ParseKeyName(item["key"].asString(), k)) {
            error = "Unknown key \"" + item["key"].asString() +
                    "\". Use Enter, Tab, Esc, Backspace, Delete, Insert, Up, Down, Left, Right, Home, End, PageUp, "
                    "PageDown, Space, F1-F12, or Ctrl/Alt/Shift with a letter (Ctrl+C); type characters as text.";
            return false;
        }
        out.push_back(std::move(k));
    }
    if (typed > kMaxKeysText) {
        error = "At most " + std::to_string(kMaxKeysText) + " characters of text at a time.";
        return false;
    }
    return true;
}

std::string KeysShown(const std::vector<KeyPress>& keys) {
    std::string shown;
    for (const KeyPress& k : keys) {
        if (!shown.empty()) shown += ' ';
        shown += k.text.empty() ? "[" + KeyLabel(k) + "]" : "\"" + k.text + "\"";
    }
    return shown;
}

std::string KeysTyped(const std::vector<KeyPress>& keys) {
    std::string typed;
    for (const KeyPress& k : keys) {
        if (!k.text.empty()) typed += k.text;
        else if (k.vk == 0x0D) typed += "\n";
        else if (k.vk == 0x20 && !k.mods) typed += ' ';
    }
    return typed;
}

bool AnthropicTakesEffort(const std::string& m) {
    for (const char* p : {"claude-opus-5", "claude-sonnet-5", "claude-haiku-5", "claude-fable-", "claude-mythos-", "claude-opus-4-6",
                          "claude-opus-4-7", "claude-opus-4-8", "claude-sonnet-4-6"})
        if (StartsWith(m, p)) return true;
    return false;
}

bool AnthropicTakesFallbacks(const std::string& m) {
    for (const char* p : {"claude-fable-5-2", "claude-fable-5-1", "claude-opus-5-5", "claude-opus-5", "claude-sonnet-5-5"})
        if (m == p) return true;
    return false;
}

const char* Host(Provider p) {
    switch (p) {
        case Provider::Anthropic: return "api.anthropic.com";
        case Provider::Gemini: return "generativelanguage.googleapis.com";
        default: return "127.0.0.1";
    }
}

bool IsLoopback(const std::string& host) {
    std::string h = Lower(host);
    if (h.size() > 2 && h.front() == '[' && h.back() == ']') h = h.substr(1, h.size() - 2);
    if (h == "localhost" || h == "localhost." || h == "::1" || h == "0:0:0:0:0:0:0:1") return true;
    if (StartsWith(h, "::ffff:")) h.erase(0, 7);
    // Four numbers from 0 to 255, the first 127.
    int parts = 0;
    size_t at = 0;
    while (at <= h.size()) {
        const size_t dot = std::min(h.find('.', at), h.size());
        const std::string part = h.substr(at, dot - at);
        if (part.empty() || part.size() > 3 || part.find_first_not_of("0123456789") != std::string::npos || std::atoi(part.c_str()) > 255)
            return false;
        if (parts == 0 && part != "127") return false;
        ++parts;
        at = dot + 1;
    }
    return parts == 4;
}

bool ParseServer(const std::string& text, Server& out, std::string* error) {
    const auto fail = [&](const char* why) {
        if (error) *error = why;
        return false;
    };
    std::string s = Trim(text);
    if (s.empty()) return fail("No server address was given.");
    Server v;
    v.secure = false;
    const std::string lower = Lower(s);
    if (StartsWith(lower, "http://")) {
        s.erase(0, 7);
    } else if (StartsWith(lower, "https://")) {
        s.erase(0, 8);
        v.secure = true;
    } else if (lower.find("://") != std::string::npos) {
        return fail("Only http:// and https:// addresses can be used.");
    }
    const size_t slash = s.find('/');
    const std::string authority = s.substr(0, slash);
    std::string path = slash == std::string::npos ? std::string() : s.substr(slash);
    if (authority.find('@') != std::string::npos) return fail("Leave any user name and password out of the address.");
    std::string host, port;
    if (!authority.empty() && authority[0] == '[') {
        const size_t close = authority.find(']');
        if (close == std::string::npos) return fail("The IPv6 address has no closing ].");
        host = authority.substr(1, close - 1);
        const std::string rest = authority.substr(close + 1);
        if (!rest.empty()) {
            if (rest[0] != ':') return fail("Only a port can follow the IPv6 address, after a colon.");
            port = rest.substr(1);
            if (port.empty()) return fail("The port must be a number from 1 to 65535.");
        }
        for (char c : host)
            if (!std::isxdigit(static_cast<unsigned char>(c)) && c != ':' && c != '.') return fail("That isn't an IPv6 address.");
    } else {
        const size_t colon = authority.rfind(':');
        if (colon != std::string::npos && authority.find(':') != colon)
            return fail("Put an IPv6 address in brackets, such as [::1]:11434.");
        host = authority.substr(0, colon);
        if (colon != std::string::npos) {
            port = authority.substr(colon + 1);
            if (port.empty()) return fail("The port must be a number from 1 to 65535.");
        }
        for (char c : host)
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_')
                return fail("The computer's name has characters an address can't have.");
    }
    if (host.empty()) return fail("The address has no computer name.");
    v.port = v.secure ? 443 : 80;
    if (!port.empty()) {
        if (port.size() > 5 || port.find_first_not_of("0123456789") != std::string::npos) return fail("The port must be a number from 1 to 65535.");
        const int n = std::atoi(port.c_str());
        if (n < 1 || n > 65535) return fail("The port must be a number from 1 to 65535.");
        v.port = n;
    }
    if (path.find_first_of("?# \t") != std::string::npos) return fail("The address can't have a query, a # or spaces.");
    while (!path.empty() && path.back() == '/') path.pop_back();
    // The part each request adds, if it was typed or pasted: a whole endpoint, or /v1.
    for (const char* tail : {"/v1/chat/completions", "/v1/models", "/v1"}) {
        const size_t n = std::char_traits<char>::length(tail);
        if (path.size() >= n && Lower(path.substr(path.size() - n)) == tail) {
            path.erase(path.size() - n);
            break;
        }
    }
    while (!path.empty() && path.back() == '/') path.pop_back();
    v.host = host;
    v.base = path;
    out = v;
    return true;
}

std::string ServerText(const Server& s) {
    const bool v6 = s.host.find(':') != std::string::npos;
    std::string text = (s.secure ? "https://" : "http://") + (v6 ? "[" + s.host + "]" : s.host);
    if (s.port != (s.secure ? 443 : 80)) text += ":" + std::to_string(s.port);
    return text + s.base;
}

std::vector<std::string> LocalServers() {
    // Ollama's, then LM Studio's, then Foundry Local's (ONNX Runtime models) as tools/foundry_local_server.py starts
    // it, then llama.cpp's llama-server: on its port now, and last on 8080, its port before, which other web servers use too. 127.0.0.1 rather than localhost:
    // they listen on IPv4 only unless told otherwise.
    return {"http://127.0.0.1:11434", "http://127.0.0.1:1234", "http://127.0.0.1:5272", "http://127.0.0.1:9931",
            "http://127.0.0.1:8080"};
}

bool IsModelList(const std::string& body) {
    Json d;
    return Json::Parse(body, d) && d.isObject() && d["data"].isArray();
}

Server ServerFor(Provider p, const std::string& local) {
    Server s;
    if (p != Provider::Local) {
        s.host = Host(p);
        return s;
    }
    if (local.empty() || !ParseServer(local, s)) ParseServer(LocalServers().front(), s);
    return s;
}

std::string RequestHeaders(const Request& r, const std::string& key) {
    std::string h = "Content-Type: application/json\r\n";
    if (r.provider == Provider::Local) {
        if (!key.empty()) h += "Authorization: Bearer " + key + "\r\n";
    } else if (r.provider == Provider::Anthropic) {
        h += "x-api-key: " + key + "\r\nanthropic-version: 2026-10-21\r\n";
        if (AnthropicTakesFallbacks(r.model)) h += "anthropic-beta: server-side-fallback-2026-07-01\r\n";
    } else {
        h += "x-goog-api-key: " + key + "\r\n";
    }
    return h;
}

std::string ModelsHeaders(Provider p, const std::string& key) {
    if (p == Provider::Local) return key.empty() ? std::string() : "Authorization: Bearer " + key + "\r\n";
    return p == Provider::Anthropic ? "x-api-key: " + key + "\r\nanthropic-version: 2026-10-21\r\n"
                                    : "x-goog-api-key: " + key + "\r\n";
}

std::string RequestPath(const Request& r) {
    if (r.provider == Provider::Anthropic) return "/v1/messages";
    if (r.provider == Provider::Local) return r.base + "/v1/chat/completions";
    // The model comes from settings.json or the model list: anything but a model id's characters is percent-encoded,
    // so it can't reach another path, add a query or break the request line.
    std::string model;
    for (unsigned char c : r.model) {
        if (std::isalnum(c) || c == '-' || c == '.' || c == '_') {
            model.push_back(static_cast<char>(c));
        } else {
            static const char kHex[] = "0123456789ABCDEF";
            model += '%';
            model += kHex[c >> 4];
            model += kHex[c & 15];
        }
    }
    return "/v1beta/models/" + model + ":streamGenerateContent?alt=sse";
}

std::string RequestBody(const Request& r) {
    Json body = Json::MakeObject();
    if (r.provider == Provider::Local) {
        // OpenAI's chat completions, as Ollama and LM Studio take them: the system prompt as the first message, and the
        // answers sent back as their text.
        body.set("model", r.model);
        body.set("stream", true);
        Json options = Json::MakeObject();
        options.set("include_usage", true);
        body.set("stream_options", std::move(options));
        // The server's own limit, unless asked for less: a large max_tokens can be refused by a model loaded with a smaller
        // context, or clamped.
        if (r.maxTokens > 0 && r.maxTokens < 32000) body.set("max_tokens", r.maxTokens);
        Json messages = Json::MakeArray();
        if (!r.system.empty()) {
            Json m = Json::MakeObject();
            m.set("role", "system");
            m.set("content", r.system);
            messages.push(std::move(m));
        }
        for (const Turn& t : r.turns) {
            // What the calls came to: a message for each, then any text.
            for (const ToolResult& result : t.results) {
                Json m = Json::MakeObject();
                m.set("role", "tool");
                m.set("tool_call_id", result.id);
                m.set("content", result.error ? "Error: " + result.content : result.content);
                messages.push(std::move(m));
            }
            if (t.user && !t.results.empty() && t.text.empty()) continue;
            Json m = Json::MakeObject();
            m.set("role", t.user ? "user" : "assistant");
            m.set("content", t.text);
            if (!t.user && !t.calls.empty()) {
                Json calls = Json::MakeArray();
                for (const ToolCall& call : t.calls) {
                    Json function = Json::MakeObject();
                    function.set("name", call.name);
                    function.set("arguments", call.input.isObject() ? call.input.Dump(0) : std::string("{}"));
                    Json c = Json::MakeObject();
                    c.set("id", call.id);
                    c.set("type", "function");
                    c.set("function", std::move(function));
                    calls.push(std::move(c));
                }
                m.set("tool_calls", std::move(calls));
            }
            messages.push(std::move(m));
        }
        body.set("messages", std::move(messages));
        if (!r.tools.empty()) {
            Json tools = Json::MakeArray();
            for (const Tool& tool : r.tools) {
                Json function = Json::MakeObject();
                function.set("name", tool.name);
                function.set("description", tool.description);
                function.set("parameters", tool.schema);
                Json t = Json::MakeObject();
                t.set("type", "function");
                t.set("function", std::move(function));
                tools.push(std::move(t));
            }
            body.set("tools", std::move(tools));
        }
        if (!r.schema.isNull()) {
            Json schema = Json::MakeObject();
            schema.set("name", "answer");
            schema.set("strict", true);
            schema.set("schema", r.schema);
            Json format = Json::MakeObject();
            format.set("type", "json_schema");
            format.set("json_schema", std::move(schema));
            body.set("response_format", std::move(format));
        }
        return body.Dump(0);
    }
    if (r.provider == Provider::Anthropic) {
        body.set("model", r.model);
        body.set("max_tokens", r.maxTokens);
        body.set("stream", true);
        if (!r.system.empty()) body.set("system", r.system);
        Json messages = Json::MakeArray();
        for (const Turn& t : r.turns) {
            Json m = Json::MakeObject();
            m.set("role", t.user ? "user" : "assistant");
            if (!t.user && t.content.isArray()) {
                m.set("content", EchoContent(t.content));
            } else if (t.user && !t.results.empty()) {
                // What the calls came to, then any text.
                Json content = Json::MakeArray();
                for (const ToolResult& result : t.results) {
                    Json block = Json::MakeObject();
                    block.set("type", "tool_result");
                    block.set("tool_use_id", result.id);
                    block.set("content", result.content);
                    if (result.error) block.set("is_error", true);
                    content.push(std::move(block));
                }
                if (!t.text.empty()) {
                    Json block = Json::MakeObject();
                    block.set("type", "text");
                    block.set("text", t.text);
                    content.push(std::move(block));
                }
                m.set("content", std::move(content));
            } else {
                m.set("content", t.text);
            }
            messages.push(std::move(m));
        }
        body.set("messages", std::move(messages));
        if (!r.tools.empty()) {
            Json tools = Json::MakeArray();
            for (const Tool& tool : r.tools) {
                Json t = Json::MakeObject();
                t.set("name", tool.name);
                t.set("description", tool.description);
                t.set("input_schema", tool.schema);
                tools.push(std::move(t));
            }
            body.set("tools", std::move(tools));
        }
        Json config = Json::MakeObject();
        if (!r.effort.empty() && AnthropicTakesEffort(r.model)) config.set("effort", r.effort);
        if (!r.schema.isNull()) {
            Json format = Json::MakeObject();
            format.set("type", "json_schema");
            format.set("schema", r.schema);
            config.set("format", std::move(format));
        }
        if (config.objectSize()) body.set("output_config", std::move(config));
        // A refusal by the model's safety classifiers is answered by another model, chosen by the server.
        if (AnthropicTakesFallbacks(r.model)) body.set("fallbacks", "default");
        return body.Dump(0);
    }
    if (!r.system.empty()) {
        Json part = Json::MakeObject();
        part.set("text", r.system);
        Json parts = Json::MakeArray();
        parts.push(std::move(part));
        Json instruction = Json::MakeObject();
        instruction.set("parts", std::move(parts));
        body.set("systemInstruction", std::move(instruction));
    }
    Json contents = Json::MakeArray();
    for (const Turn& t : r.turns) {
        Json c = Json::MakeObject();
        c.set("role", t.user ? "user" : "model");
        if (!t.user && t.content.isArray() && t.content.size()) {
            c.set("parts", t.content);
        } else {
            Json parts = Json::MakeArray();
            // What the calls came to, then any text.
            for (const ToolResult& result : t.results) {
                Json response = Json::MakeObject();
                response.set(result.error ? "error" : "output", result.content);
                Json fr = Json::MakeObject();
                fr.set("name", result.name);
                if (!StartsWith(result.id, "call_")) fr.set("id", result.id);  // an id Gemini gave
                fr.set("response", std::move(response));
                Json part = Json::MakeObject();
                part.set("functionResponse", std::move(fr));
                parts.push(std::move(part));
            }
            if (t.results.empty() || !t.text.empty()) {
                Json part = Json::MakeObject();
                part.set("text", t.text);
                parts.push(std::move(part));
            }
            c.set("parts", std::move(parts));
        }
        contents.push(std::move(c));
    }
    body.set("contents", std::move(contents));
    if (!r.tools.empty()) {
        Json declarations = Json::MakeArray();
        for (const Tool& tool : r.tools) {
            Json f = Json::MakeObject();
            f.set("name", tool.name);
            f.set("description", tool.description);
            f.set("parameters", tool.schema);
            declarations.push(std::move(f));
        }
        Json t = Json::MakeObject();
        t.set("functionDeclarations", std::move(declarations));
        Json tools = Json::MakeArray();
        tools.push(std::move(t));
        body.set("tools", std::move(tools));
    }
    if (!r.schema.isNull()) {
        Json config = Json::MakeObject();
        config.set("responseMimeType", "application/json");
        config.set("responseJsonSchema", r.schema);
        body.set("generationConfig", std::move(config));
    }
    return body.Dump(0);
}

void SseParser::Feed(const char* data, size_t size, std::vector<Event>& out) {
    for (size_t i = 0; i < size; ++i) {
        const char c = data[i];
        if (c != '\n') {
            line_ += c;
            continue;
        }
        if (!line_.empty() && line_.back() == '\r') line_.pop_back();
        if (line_.empty()) {
            if (hasData_) out.push_back(std::move(current_));
            current_ = Event();
            hasData_ = false;
        } else if (line_[0] != ':') {
            const size_t colon = line_.find(':');
            const std::string field = line_.substr(0, colon);
            std::string value = colon == std::string::npos ? std::string() : line_.substr(colon + 1);
            if (!value.empty() && value[0] == ' ') value.erase(0, 1);
            if (field == "event") {
                current_.name = value;
            } else if (field == "data") {
                if (hasData_) current_.data += '\n';
                current_.data += value;
                hasData_ = true;
            }
        }
        line_.clear();
    }
}

StreamReader::StreamReader(Provider p) : provider_(p) {}

void StreamReader::LocalText(const std::string& text, std::string* delta) {
    const auto add = [&](const std::string& t) {
        answer_.text += t;
        if (delta) *delta += t;
    };
    static const std::string open = "<think>", close = "</think>";
    if (think_ == Think::Outside) {
        add(text);
        return;
    }
    if (think_ == Think::AfterClose) {
        const size_t first = text.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return;
        think_ = Think::Outside;
        add(text.substr(first));
        return;
    }
    thinkBuffer_ += text;
    if (think_ == Think::Undecided) {
        // Whether the answer starts with <think>: wait while what has come could still be its start.
        const size_t first = thinkBuffer_.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return;
        const std::string start = thinkBuffer_.substr(first, open.size());
        if (start.size() < open.size() && open.compare(0, start.size(), start) == 0) return;
        if (start != open) {
            think_ = Think::Outside;
            add(thinkBuffer_.substr(first));
            thinkBuffer_.clear();
            return;
        }
        think_ = Think::Inside;
        thinkBuffer_.erase(0, first + open.size());
    }
    const size_t end = thinkBuffer_.find(close);
    if (end == std::string::npos) {
        // Only the end could be the start of </think>.
        if (thinkBuffer_.size() > close.size()) thinkBuffer_.erase(0, thinkBuffer_.size() - close.size());
        return;
    }
    const std::string rest = thinkBuffer_.substr(end + close.size());
    thinkBuffer_.clear();
    think_ = Think::AfterClose;
    LocalText(rest, delta);
}

void StreamReader::Event(const SseParser::Event& e, std::string* delta) {
    if (provider_ == Provider::Local && Trim(e.data) == "[DONE]") {
        answer_.done = true;
        return;
    }
    Json d;
    if (!Json::Parse(e.data, d)) return;
    auto add = [&](const std::string& text) {
        answer_.text += text;
        if (delta) *delta += text;
    };
    if (provider_ == Provider::Local) {
        if (d.has("error")) {
            answer_.error = LocalError(d);
            if (answer_.error.empty()) answer_.error = "The local server reported an error.";
            return;
        }
        if (d.has("model")) answer_.model = d["model"].asString(answer_.model);
        const Json& choice = d["choices"].at(0);
        // The reasoning of models that think (reasoning_content, reasoning) isn't shown.
        if (choice["delta"]["content"].isString()) LocalText(choice["delta"]["content"].asString(), delta);
        // Tool calls, in pieces by index (LM Studio) or whole (Ollama).
        const Json& calls = choice["delta"]["tool_calls"];
        for (size_t i = 0; i < calls.size(); ++i) {
            const Json& c = calls.at(i);
            const size_t index = c.has("index") ? static_cast<size_t>(c["index"].asInt()) : localCalls_.size();
            if (index > 64) continue;
            if (index >= localCalls_.size()) localCalls_.resize(index + 1);
            LocalCall& call = localCalls_[index];
            if (c["id"].isString() && !c["id"].asString().empty()) call.id = c["id"].asString();
            // A name in pieces is joined; one sent whole again in each piece isn't doubled.
            const std::string name = c["function"]["name"].asString();
            if (!name.empty() && name != call.name) call.name += name;
            const Json& arguments = c["function"]["arguments"];
            if (arguments.isString()) call.arguments += arguments.asString();
            else if (arguments.isObject()) call.object = arguments;
        }
        if (choice["finish_reason"].isString()) answer_.stopReason = choice["finish_reason"].asString();
        if (d["usage"].isObject()) {
            answer_.inputTokens = d["usage"]["prompt_tokens"].asInt(answer_.inputTokens);
            answer_.outputTokens = d["usage"]["completion_tokens"].asInt(answer_.outputTokens);
        }
        return;
    }
    if (provider_ == Provider::Anthropic) {
        constexpr size_t kMaxBlocks = 1024;
        const std::string type = d["type"].asString();
        if (type == "message_start") {
            answer_.model = d["message"]["model"].asString();
            answer_.inputTokens = d["message"]["usage"]["input_tokens"].asInt();
        } else if (type == "content_block_start") {
            const size_t index = static_cast<size_t>(d["index"].asInt());
            if (index > kMaxBlocks) return;  // a negative or huge index from the server isn't a block
            if (index >= blocks_.size()) blocks_.resize(index + 1);
            blocks_[index].start = d["content_block"];
            if (d["content_block"]["type"].asString() == "fallback") {
                answer_.fellBack = true;
                answer_.model = d["content_block"]["to"]["model"].asString(answer_.model);
                if (!answer_.text.empty()) add("\n\n[" + answer_.model + " continued]\n\n");
            }
        } else if (type == "content_block_delta") {
            const size_t index = static_cast<size_t>(d["index"].asInt());
            if (index > kMaxBlocks) return;  // a negative or huge index from the server isn't a block
            if (index >= blocks_.size()) blocks_.resize(index + 1);
            Block& b = blocks_[index];
            const Json& x = d["delta"];
            const std::string kind = x["type"].asString();
            if (kind == "text_delta") {
                b.text += x["text"].asString();
                add(x["text"].asString());
            } else if (kind == "thinking_delta") {
                b.thinking += x["thinking"].asString();
            } else if (kind == "signature_delta") {
                b.signature += x["signature"].asString();
            } else if (kind == "input_json_delta") {
                b.json += x["partial_json"].asString();
            }
        } else if (type == "message_delta") {
            answer_.stopReason = d["delta"]["stop_reason"].asString(answer_.stopReason);
            answer_.refusalCategory = d["delta"]["stop_details"]["category"].asString(answer_.refusalCategory);
            answer_.outputTokens = d["usage"]["output_tokens"].asInt(answer_.outputTokens);
        } else if (type == "message_stop") {
            answer_.done = true;
        } else if (type == "error") {
            answer_.error = d["error"]["message"].asString("The provider reported an error.");
        }
        return;
    }
    // Gemini: each event is a piece of the response.
    if (d.has("error")) {
        answer_.error = d["error"]["message"].asString("The provider reported an error.");
        return;
    }
    const Json& candidate = d["candidates"].at(0);
    const Json& parts = candidate["content"]["parts"];
    for (size_t i = 0; i < parts.size(); ++i) {
        const Json& p = parts.at(i);
        if (p.has("functionCall")) {  // kept as it came, signature and all
            geminiCalls_.push(p);
            continue;
        }
        if (p.has("thoughtSignature")) signature_ = p["thoughtSignature"].asString();
        if (p["thought"].asBool(false)) continue;
        if (p.has("text")) add(p["text"].asString());
    }
    if (candidate.has("finishReason")) {
        answer_.stopReason = candidate["finishReason"].asString();
        answer_.done = true;
    }
    if (d["promptFeedback"].has("blockReason")) {
        answer_.stopReason = "SAFETY";
        answer_.refusalCategory = d["promptFeedback"]["blockReason"].asString();
        answer_.done = true;
    }
    if (d.has("modelVersion")) answer_.model = d["modelVersion"].asString();
    answer_.inputTokens = d["usageMetadata"]["promptTokenCount"].asInt(answer_.inputTokens);
    answer_.outputTokens = d["usageMetadata"]["candidatesTokenCount"].asInt(answer_.outputTokens);
}

void StreamReader::Finish(std::string* delta) {
    Json content = Json::MakeArray();
    if (provider_ == Provider::Local) {
        // A short answer that could have been the start of <think>, such as "<th", is shown after all.
        if (think_ == Think::Undecided && !thinkBuffer_.empty()) {
            const std::string held = Trim(thinkBuffer_);
            answer_.text += held;
            if (delta) *delta += held;
            thinkBuffer_.clear();
        }
        // Reasoning that never ended: no answer came.
        if (think_ == Think::Inside && answer_.error.empty())
            answer_.error = answer_.stopReason == "length"
                                ? "The model was still reasoning when it reached its length limit, so there is no answer."
                                : "The model wrote only its reasoning, with no answer.";
        if (!answer_.stopReason.empty()) answer_.done = true;
        for (size_t i = 0; i < localCalls_.size(); ++i) {
            const LocalCall& c = localCalls_[i];
            if (c.name.empty()) continue;
            ToolCall call;
            call.id = c.id.empty() ? "call_" + std::to_string(i + 1) : c.id;
            call.name = c.name;
            if (c.object.isObject()) call.input = c.object;
            else if (!Json::Parse(c.arguments.empty() ? std::string("{}") : c.arguments, call.input) || !call.input.isObject())
                call.input = Json::MakeObject();
            answer_.toolCalls.push_back(std::move(call));
        }
        Json part = Json::MakeObject();
        part.set("text", answer_.text);
        content.push(std::move(part));
        answer_.content = std::move(content);
        return;
    }
    if (provider_ == Provider::Anthropic) {
        for (const Block& b : blocks_) {
            if (!b.start.isObject()) continue;
            Json block = b.start;
            const std::string type = block["type"].asString();
            if (type == "text") {
                block.set("text", b.text);
            } else if (type == "thinking") {
                block.set("thinking", b.thinking);
                block.set("signature", b.signature);
            } else if (type == "tool_use" || type == "server_tool_use") {
                Json input;
                if (!b.json.empty() && Json::Parse(b.json, input)) block.set("input", std::move(input));
            } else if (type == "fallback") {
                answer_.toolCalls.clear();  // calls before a fallback aren't sent back, so aren't answered
            }
            if (type == "tool_use") {
                ToolCall call;
                call.id = block["id"].asString();
                call.name = block["name"].asString();
                call.input = block["input"].isObject() ? block["input"] : Json::MakeObject();
                answer_.toolCalls.push_back(std::move(call));
            }
            content.push(std::move(block));
        }
    } else {
        if (!answer_.text.empty() || geminiCalls_.size() == 0) {
            Json part = Json::MakeObject();
            part.set("text", answer_.text);
            if (!signature_.empty()) part.set("thoughtSignature", signature_);
            content.push(std::move(part));
        }
        for (size_t i = 0; i < geminiCalls_.size(); ++i) {
            const Json& p = geminiCalls_.at(i);
            content.push(p);
            ToolCall call;
            const std::string id = p["functionCall"]["id"].asString();
            call.id = id.empty() ? "call_" + std::to_string(i + 1) : id;
            call.name = p["functionCall"]["name"].asString();
            call.input = p["functionCall"]["args"].isObject() ? p["functionCall"]["args"] : Json::MakeObject();
            answer_.toolCalls.push_back(std::move(call));
        }
    }
    answer_.content = std::move(content);
}

std::string ErrorText(Provider p, int status, const std::string& body) {
    Json d;
    std::string message;
    if (Json::Parse(body, d)) message = p == Provider::Local ? LocalError(d) : d["error"]["message"].asString();
    if (message.empty()) message = body.substr(0, 300);
    std::string lead;
    if (p == Provider::Local) {
        if (status == 401 || status == 403)
            lead = "The local server wants an API key: enter the one it was given in Settings. ";
        else if (status == 404 && Lower(message).find("model") != std::string::npos)
            lead = "The local server doesn't have that model (for Ollama, `ollama pull` and its name fetches it). ";
        else if (status == 404)
            lead = "Nothing at that address takes chat requests: is it Ollama's, LM Studio's, Foundry Local's or llama.cpp's server? ";
        else if (status == 400 && Lower(message).find("must be loaded") != std::string::npos)
            lead = "Foundry Local has that model but hasn't loaded it: choose the model tools/foundry_local_server.py "
                   "says it is serving, or start the script with this one. ";
        else if (status >= 500)
            lead = "The local server had a problem (it may be out of memory for that model). ";
        if (message.size() > 400) message = message.substr(0, 400) + "...";
        return lead + "(HTTP " + std::to_string(status) + ") " + message;
    }
    if (status == 401 || (p == Provider::Gemini && status == 400 && message.find("API key") != std::string::npos))
        lead = "The API key was refused. ";
    else if (status == 429 && p == Provider::Gemini && message.find("free_tier") != std::string::npos)
        lead = "This model's free-tier quota is used up, or the free tier doesn't include it: choose a Flash model in "
               "Settings, or turn on billing for the key. ";
    else if (status == 429) lead = "Too many requests, or the account's quota is used up. ";
    else if (message.find("credit balance") != std::string::npos)
        lead = "The account has no credit left for the API. ";
    else if (status == 403) lead = "This key isn't allowed to do that. ";
    else if (status == 404) lead = "The model wasn't found. ";
    else if (status >= 500) lead = "The provider had a problem. ";
    // Long explanations (Gemini lists every quota) are cut to their start.
    if (message.size() > 400) message = message.substr(0, 400) + "...";
    return lead + "(HTTP " + std::to_string(status) + ") " + message;
}

std::string ModelsPath(Provider p, const std::string& base) {
    if (p == Provider::Local) return base + "/v1/models";
    return p == Provider::Anthropic ? "/v1/models?limit=1000" : "/v1beta/models?pageSize=1000";
}

std::vector<Model> ParseModels(Provider p, const std::string& body) {
    std::vector<Model> out;
    Json d;
    if (!Json::Parse(body, d)) return out;
    if (p == Provider::Local) {
        // OpenAI's list: {"data":[{"id":...}]}. LM Studio lists its embedding models too, which can't chat.
        const Json& list = d["data"];
        for (size_t i = 0; i < list.size(); ++i) {
            const std::string id = list.at(i)["id"].asString();
            const std::string lower = Lower(id);
            if (id.empty() || lower.find("embedding") != std::string::npos || lower.find("embed-") != std::string::npos ||
                lower.find("-embed") != std::string::npos)
                continue;
            out.push_back({id, id});
        }
        return out;
    }
    if (p == Provider::Anthropic) {
        const Json& list = d["data"];
        for (size_t i = 0; i < list.size(); ++i)
            out.push_back({list.at(i)["id"].asString(), list.at(i)["display_name"].asString(list.at(i)["id"].asString())});
        return out;
    }
    const Json& list = d["models"];
    for (size_t i = 0; i < list.size(); ++i) {
        const Json& m = list.at(i);
        std::string id = m["name"].asString();
        if (StartsWith(id, "models/")) id.erase(0, 7);
        bool generates = false;
        const Json& methods = m["supportedGenerationMethods"];
        for (size_t k = 0; k < methods.size(); ++k)
            if (methods.at(k).asString() == "generateContent") generates = true;
        if (!generates || id.find("gemini") == std::string::npos) continue;
        bool special = false;
        for (const char* w : {"tts", "image", "embedding", "live", "audio", "robotics", "computer-use"})
            if (id.find(w) != std::string::npos) special = true;
        if (special) continue;
        out.push_back({id, m["displayName"].asString(id)});
    }
    return out;
}

std::string ServedModel(const std::string& stateJson, const Server& server) {
    Json d;
    Server at;
    if (!Json::Parse(stateJson, d) || !ParseServer(d["url"].asString(), at)) return {};
    if (at.port != server.port || at.secure != server.secure || at.base != server.base) return {};
    // 127.0.0.1 and localhost are the same place.
    if (Lower(at.host) != Lower(server.host) && !(IsLoopback(at.host) && IsLoopback(server.host))) return {};
    return d["model"].asString();
}

std::string DefaultModel(Provider p, const std::vector<Model>& available, const std::string& preferred) {
    if (!preferred.empty())
        for (const Model& m : available)
            if (m.id == preferred) return m.id;
    if (p == Provider::Local) return available.empty() ? std::string() : available.front().id;
    if (p == Provider::Anthropic) {
        const std::string fallback = "claude-opus-5-5";
        if (available.empty() || std::any_of(available.begin(), available.end(), [&](const Model& m) { return m.id == fallback; }))
            return fallback;
        return available.front().id;
    }
    // Google's name for its current Flash model, which the free tier includes (it has no Pro); then its current Pro;
    // else the highest version of gemini-N[.M]-pro, without preview or experimental suffixes.
    for (const char* alias : {"gemini-flash-latest", "gemini-pro-latest"})
        for (const Model& m : available)
            if (m.id == alias) return m.id;
    static const std::regex pro(R"(^gemini-(\d+(?:\.\d+)?)-pro$)");
    std::string best;
    double bestVersion = -1;
    for (const Model& m : available) {
        std::smatch match;
        if (std::regex_match(m.id, match, pro)) {
            const double v = std::atof(match.str(1).c_str());
            if (v > bestVersion) {
                bestVersion = v;
                best = m.id;
            }
        }
    }
    if (!best.empty()) return best;
    for (const Model& m : available)
        if (m.id.find("pro") != std::string::npos) return m.id;
    return available.empty() ? std::string() : available.front().id;
}

}  // namespace tn::ai
