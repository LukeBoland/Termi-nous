#include "AgentAccess.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "ErrorLog.h"
#include "Secrets.h"
#include "Utf.h"

namespace tn::agent {

const std::vector<OpSpec>& Ops() {
    static const std::vector<OpSpec> ops = {
        {"pair", {{"name", 's', true}}},
        {"pair_code", {{"request", 's', true}, {"code", 's', true}}},
        {"status", {}},
        {"unpair", {}},
        {"list", {}},
        {"profiles", {{"filter", 's', false}}},
        {"open", {{"profile", 's', false}, {"dir", 's', false}, {"variant", 's', false}, {"title", 's', false}, {"elevated", 'b', false}, {"focus", 'b', false}}},
        {"split", {{"pane", 'n', true}, {"direction", 's', false}, {"profile", 's', false}}},
        {"focus", {{"pane", 'n', true}}},
        {"rename", {{"tab", 'n', true}, {"title", 's', true}}},
        {"close", {{"pane", 'n', false}, {"tab", 'n', false}}},
        {"pop_out", {{"pane", 'n', false}, {"tab", 'n', false}}},
        {"put_back", {{"tab", 'n', true}}},
        {"type", {{"pane", 'n', true}, {"text", 's', true}, {"enter", 'b', false}, {"at_prompt", 'b', false}}},
        {"keys", {{"pane", 'n', true}, {"keys", 'l', true}}},
        {"run", {{"pane", 'n', true}, {"command", 's', true}, {"timeout_ms", 'n', false}, {"max_lines", 'n', false}}},
        {"read", {{"pane", 'n', true}, {"what", 's', false}, {"since", 's', false}, {"max_lines", 'n', false}}},
        {"wait", {{"pane", 'n', true}, {"for", 's', true}, {"text", 's', false}, {"timeout_ms", 'n', false}}},
        {"actions", {{"filter", 's', false}}},
        {"action", {{"name", 's', true}, {"pane", 'n', false}}},
        {"settings", {{"key", 's', false}}},
        {"set", {{"key", 's', true}, {"value", 'j', true}}},
        {"reload", {}},
        {"hosts", {{"filter", 's', false}}},
        {"save_host", {{"name", 's', false}, {"set", 'o', true}}},
        {"remove_host", {{"name", 's', true}}},
        {"plugins", {}},
        {"menu", {{"plugin", 's', true}, {"item", 's', true}}},
        {"workspaces", {}},
        {"workspace", {{"do", 's', true}, {"name", 's', true}}},
    };
    return ops;
}

namespace {

bool WholeNumber(const Json& v, double& out) {
    out = v.asNumber(-1);
    if (v.isString()) {
        const std::string s = v.asString();
        if (s.empty() || s.size() > 15 || s.find_first_not_of("0123456789") != std::string::npos) return false;
        out = std::stod(s);
    } else if (!v.isNumber()) {
        return false;
    }
    return out >= 0 && out <= 9e15 && std::floor(out) == out;  // whole, and exact in a double
}

bool Checked(const Json& v, char type, Json& out) {
    out = v;
    double n = 0;
    switch (type) {
        case 's': return v.isString();
        case 'n':
            if (!WholeNumber(v, n)) return false;
            out = Json(n);
            return true;
        case 'b':
            if (v.isString() && (v.asString() == "true" || v.asString() == "false")) out = Json(v.asString() == "true");
            return out.isBool();
        case 'l':
            if (v.isString()) {  // "ctrl+c enter", as from a command line
                out = Json::MakeArray();
                std::string word;
                for (char c : v.asString() + " ") {
                    if (c != ' ') word += c;
                    else if (!word.empty()) {
                        out.push(word);
                        word.clear();
                    }
                }
            }
            if (!out.isArray() || out.size() == 0 || out.size() > 256) return false;
            for (size_t i = 0; i < out.size(); ++i)
                if (!out.at(i).isString()) return false;
            return true;
        case 'o': return v.isObject();
        default: return true;
    }
}

const char* TypeName(char type) {
    switch (type) {
        case 's': return "text";
        case 'n': return "a whole number, 0 or more";
        case 'b': return "true or false";
        case 'l': return "a list of 1 to 256 names";
        case 'o': return "an object";
        default: return "a value";
    }
}

// Words from a request, for a message: short, and nothing odd in it.
std::string Quoted(const std::string& s) { return "\"" + Spelled(s.substr(0, 40)) + "\""; }

bool ParseOp(const Json& j, Op& out, std::string& error) {
    if (!j.isObject() || !j["op"].isString()) {
        error = "each of \"ops\" must be an object with \"op\"";
        return false;
    }
    out.name = j["op"].asString();
    const auto spec = std::find_if(Ops().begin(), Ops().end(), [&](const OpSpec& s) { return out.name == s.name; });
    if (spec == Ops().end()) {
        error = "there is no operation called " + Quoted(out.name) + "; see: termi-nous-agent help";
        return false;
    }
    out.args = Json::MakeObject();
    for (size_t i = 0; i < j.objectSize(); ++i) {
        const std::string& key = j.keyAt(i);
        if (key == "op") continue;
        const auto p = std::find_if(spec->params.begin(), spec->params.end(), [&](const Param& q) { return key == q.name; });
        if (p == spec->params.end()) {
            error = out.name + " has no parameter " + Quoted(key);
            return false;
        }
        Json value;
        if (!Checked(j.valueAt(i), p->type, value)) {
            error = out.name + ": " + p->name + " must be " + TypeName(p->type);
            return false;
        }
        out.args.set(key, std::move(value));
    }
    for (const Param& p : spec->params)
        if (p.required && !out.args.has(p.name)) {
            error = out.name + " needs " + p.name;
            return false;
        }
    return true;
}

}  // namespace

bool ParseRequest(const std::string& text, Request& out, std::string& error) {
    out = Request{};
    Json root;
    std::string why;
    if (text.size() > kMaxRequest) {
        error = "the request is over " + std::to_string(kMaxRequest) + " bytes";
        return false;
    }
    if (!Json::Parse(text, root, &why) || !root.isObject()) {
        error = "the request must be a JSON object" + (why.empty() ? std::string() : ": " + why);
        return false;
    }
    for (size_t i = 0; i < root.objectSize(); ++i) {
        const std::string& key = root.keyAt(i);
        const Json& v = root.valueAt(i);
        if (key == "token" && v.isString()) out.token = v.asString();
        else if (key == "keep_going" && v.isBool()) out.keepGoing = v.asBool();
        else if (key != "ops" || !v.isArray()) {
            error = "a request has \"token\" (text), \"keep_going\" (true or false) and \"ops\" (a list), not this " + Quoted(key);
            return false;
        }
    }
    const Json& ops = root["ops"];
    if (ops.size() == 0 || ops.size() > kMaxOps) {
        error = "\"ops\" must have 1 to " + std::to_string(kMaxOps) + " operations";
        return false;
    }
    for (size_t i = 0; i < ops.size(); ++i) {
        Op op;
        if (!ParseOp(ops.at(i), op, error)) return false;
        out.ops.push_back(std::move(op));
    }
    return true;
}

// --- Letting agents in

namespace {

// Without 0, 1, I and O, which are taken for each other; 32, so that a byte picks one evenly.
constexpr char kCodeLetters[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
static_assert(sizeof(kCodeLetters) == 33);
constexpr size_t kCodeSize = 8;

// Takes as long wherever they differ.
bool SameSecret(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char differ = 0;
    for (size_t i = 0; i < a.size(); ++i) differ |= static_cast<unsigned char>(a[i] ^ b[i]);
    return differ == 0;
}

// As the user may have typed it: with or without the dash, in any case.
std::string PlainCode(const std::string& typed) {
    std::string out;
    for (char c : typed) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (c != '-' && c != ' ') out += c;
    }
    return out;
}

// A name to show: one line, not long, with nothing invisible in it.
std::string PlainName(const std::string& name) {
    std::u32string s = DecodeUtf8(name.substr(0, 400));
    if (s.size() > 40) s.resize(40);
    std::string cut;
    for (char32_t c : s) AppendUtf8(cut, c < 0x20 ? U' ' : c);
    cut = Spelled(cut);
    const size_t first = cut.find_first_not_of(' ');
    return first == std::string::npos ? std::string() : cut.substr(first, cut.find_last_not_of(' ') - first + 1);
}

}  // namespace

std::string Access::Ask(const std::string& name, uint64_t now, std::string& code, std::string& error, std::string& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    Expire(now);
    const std::string shown = PlainName(name);
    if (shown.empty()) {
        error = "bad_request";
        message = "Give your name, such as name=Claude, for the user to know who asks.";
        return {};
    }
    if (!request_.empty()) {
        error = "busy";
        message = "A code is being shown already, for " + name_ + ". It goes when it is used, closed or two minutes old.";
        return {};
    }
    if (now < notBefore_) {
        error = "busy";
        message = "The last code wasn't used. Ask the user before trying again, in " + std::to_string((notBefore_ - now + 999) / 1000) + " seconds or later.";
        return {};
    }
    if (in_.size() >= kMostAgents) {
        error = "busy";
        message = "There are " + std::to_string(kMostAgents) + " agents connected already. The user can disconnect one: AI Agent Access in the command palette.";
        return {};
    }
    unsigned char bytes[kCodeSize + 8];
    if (!random_(bytes, sizeof(bytes))) {
        error = "failed";
        message = "Windows gave no random numbers for a code.";
        return {};
    }
    code_.clear();
    for (size_t i = 0; i < kCodeSize; ++i) code_ += kCodeLetters[bytes[i] & 31];
    char hex[3];
    for (size_t i = kCodeSize; i < sizeof(bytes); ++i) {
        std::snprintf(hex, sizeof(hex), "%02x", bytes[i]);
        request_ += hex;
    }
    name_ = shown;
    asked_ = now;
    wrong_ = 0;
    code = code_.substr(0, 4) + "-" + code_.substr(4);
    return request_;
}

std::string Access::Enter(const std::string& request, const std::string& code, uint64_t now, bool& ended, std::string& error,
                          std::string& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    Expire(now);
    ended = false;
    if (request_.empty() || !SameSecret(request, request_)) {
        error = "code_expired";
        message = "That code can't be used any more: it was used, closed, refused or is over two minutes old. Start again with pair.";
        return {};
    }
    const auto end = [&](uint64_t pause) {
        ended = true;
        request_.clear();
        code_.clear();
        notBefore_ = now + pause;
    };
    if (!SameSecret(PlainCode(code), code_)) {
        if (++wrong_ >= kTries) {
            end(kPauseMs);
            error = "code_expired";
            message = "Wrong code, for the third time: it can't be used any more. Ask the user before starting again with pair.";
        } else {
            error = "wrong_code";
            message = "That isn't the code. Ask the user to read it again; tries left: " + std::to_string(kTries - wrong_) + ".";
        }
        return {};
    }
    unsigned char bytes[32];
    if (!random_(bytes, sizeof(bytes))) {
        end(0);
        error = "failed";
        message = "Windows gave no random numbers for a token.";
        return {};
    }
    In in;
    in.token = "tnat_";  // which RedactSecrets knows
    char hex[3];
    for (unsigned char b : bytes) {
        std::snprintf(hex, sizeof(hex), "%02x", b);
        in.token += hex;
    }
    in.agent = {nextId_++, name_};
    in.since = in.heard = now;
    in_.push_back(in);
    end(0);
    return in.token;
}

void Access::EndRequest(const std::string& request, uint64_t now) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (request_.empty() || request != request_) return;
    request_.clear();
    code_.clear();
    notBefore_ = now + kPauseMs;
}

void Access::Expire(uint64_t now) {
    if (!request_.empty() && now - asked_ >= kCodeMs) {
        request_.clear();
        code_.clear();
    }
    std::erase_if(in_, [&](const In& i) { return now - i.heard >= kIdleMs || now - i.since >= kLongestMs; });
}

std::optional<Agent> Access::Find(const std::string& token, uint64_t now) {
    std::lock_guard<std::mutex> lock(mutex_);
    Expire(now);
    for (In& i : in_)
        if (SameSecret(token, i.token)) {
            i.heard = now;
            return i.agent;
        }
    return std::nullopt;
}

bool Access::IsIn(uint64_t id, uint64_t now) {
    std::lock_guard<std::mutex> lock(mutex_);
    Expire(now);
    return std::any_of(in_.begin(), in_.end(), [&](const In& i) { return i.agent.id == id; });
}

std::vector<Agent> Access::Agents(uint64_t now) {
    std::lock_guard<std::mutex> lock(mutex_);
    Expire(now);
    std::vector<Agent> out;
    for (const In& i : in_) out.push_back(i.agent);
    return out;
}

void Access::Remove(uint64_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::erase_if(in_, [&](const In& i) { return i.agent.id == id; });
}

void Access::RemoveAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    in_.clear();
    request_.clear();
    code_.clear();
}

void Access::Allow(uint64_t id, const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (In& i : in_)
        if (i.agent.id == id) i.allowed.insert(key);
}

bool Access::IsAllowed(uint64_t id, const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::any_of(in_.begin(), in_.end(), [&](const In& i) { return i.agent.id == id && i.allowed.count(key); });
}

// --- What needs the user's leave

Risk ActionRisk(const std::string& action) {
    static const std::set<std::string> never = {"secretVault", "agentAccess"};
    // Looks and places only: nothing is typed, closed, saved over or sent.
    static const std::set<std::string> free = {
        "newTab", "newDefaultTab", "nextTab", "prevTab", "duplicatePane", "splitRight", "splitDown", "focusLeft", "focusRight", "focusUp",
        "focusDown", "focusNextPane", "swapNextPane", "resizeLeft", "resizeRight", "resizeUp", "resizeDown", "zoomPane", "commandPalette",
        "find", "findAll", "findFiles", "renameTab", "saveWorkspace", "comparePanes", "compareSelections", "scrollUpPage", "scrollDownPage",
        "scrollToTop", "scrollToBottom", "toggleFold", "foldAll", "unfoldAll", "prevCommand", "nextCommand", "fontBigger", "fontSmaller",
        "fontReset", "toggleFullscreen", "toggleFocusMode", "togglePanel", "togglePinMonitor", "toggleTabBar", "detachTab", "detachPane",
        "reattachWindow", "reattachAsPane", "reattachAllWindows", "togglePopOut", "settings", "about", "plugins", "allHosts", "reloadSettings",
        "openErrorLog", "lastErrorHelp", "openLogsFolder", "checkForUpdates", "chooseIconPack"};
    // The Password Managers plugin's type passwords where an agent could read them.
    return never.count(action) || action.rfind("vault.", 0) == 0 ? Risk::Never : free.count(action) ? Risk::Free : Risk::Ask;
}

bool ActionNeedsPane(const std::string& action) {
    static const std::set<std::string> on = {
        "closePane", "splitRight", "splitDown", "duplicatePane", "focusLeft", "focusRight", "focusUp", "focusDown", "focusNextPane",
        "resizeLeft", "resizeRight", "resizeUp", "resizeDown", "zoomPane", "toggleBroadcast", "find", "copy", "paste", "clipboardHistory",
        "commandHistory", "renameTab", "comparePanes", "exportSession", "exportSessionRedacted", "toggleRecording", "togglePopOut", "detachTab",
        "detachPane", "reattachAsPane", "swapNextPane", "scrollUpPage", "scrollDownPage", "scrollToTop", "scrollToBottom", "toggleFold", "foldAll",
        "unfoldAll", "rerunCommand", "copyLastCommand", "copyLastOutput", "prevCommand", "nextCommand", "exportColorScheme"};
    // A plugin's command may type into the session in front, or work on it.
    return on.count(action) > 0 || action.find('.') != std::string::npos;
}

Risk SettingRisk(const std::string& key) {
    // The hosts have their own operations, which keep each plugin's part of a record.
    static const std::set<std::string> never = {"agentAccess", "hostLookup"};
    static const std::set<std::string> free = {
        "fontFace", "fontSize", "padding", "cursorBlink", "theme", "iconPack", "backdrop", "opacity", "backgroundImageOpacity",
        "backgroundImageStretch", "tabBarAutoHide", "tabBarMonitor", "sectionOrder", "panelWidthPercent", "panelHeightPercent"};
    return never.count(key) ? Risk::Never : free.count(key) ? Risk::Free : Risk::Ask;
}

namespace {
// Each named object, with where it is (the keys it is under), so that a mark elsewhere, or on a second one by the same
// name, doesn't stand in for the one taken away.
void AddProductionMarks(const Json& value, const std::string& where, std::multiset<std::string>& marked, std::multiset<std::string>& plain) {
    if (value.isObject() && (value["production"].asBool() || value.has("name") || value.has("host")))
        (value["production"].asBool() ? marked : plain).insert(where + '\n' + (value.has("name") ? value["name"] : value["host"]).asString());
    for (size_t i = 0; i < value.size(); ++i)
        AddProductionMarks(value.isObject() ? value.valueAt(i) : value.at(i), value.isObject() ? where + '/' + value.keyAt(i) : where, marked, plain);
}
}  // namespace

bool KeepsProductionMarks(const Json& before, const Json& after) {
    std::multiset<std::string> was, is, wasPlain, isPlain;
    AddProductionMarks(before, "", was, wasPlain);
    AddProductionMarks(after, "", is, isPlain);
    return std::includes(is.begin(), is.end(), was.begin(), was.end()) &&
           std::all_of(was.begin(), was.end(), [&](const std::string& one) { return isPlain.count(one) <= wasPlain.count(one); });
}

Json WithoutSecrets(const Json& value) {
    if (value.isString()) return Json(RedactSecrets(value.asString()));
    if (value.isArray()) {
        Json out = Json::MakeArray();
        for (size_t i = 0; i < value.size(); ++i) out.push(WithoutSecrets(value.at(i)));
        return out;
    }
    if (!value.isObject()) return value;
    Json out = Json::MakeObject();
    for (size_t i = 0; i < value.objectSize(); ++i) {
        std::string key = value.keyAt(i);
        const Json& v = value.valueAt(i);
        std::string lower;
        for (char c : key) lower += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        bool secret = false;
        for (const char* word : {"password", "passwd", "passphrase", "secret", "token", "apikey", "api_key", "api-key", "accesskey", "access_key", "access-key", "privatekey",
                                 "private_key", "private-key", "pwd", "authorization", "community", "credential"})
            secret = secret || lower.find(word) != std::string::npos;
        if (lower == "environment" || lower == "env") {
            Json names = Json::MakeObject();
            for (size_t k = 0; v.isObject() && k < v.objectSize(); ++k) names.set(v.keyAt(k), kMasked);
            out.set(key, v.isObject() ? names : Json(kMasked));
        } else if (secret && !v.isBool() && !v.isNull() && !(v.isString() && v.asString().empty())) {
            out.set(key, kMasked);
        } else {
            out.set(key, WithoutSecrets(v));
        }
    }
    return out;
}

std::string Spelled(const std::string& text) {
    std::string out;
    for (char32_t c : DecodeUtf8(text)) {
        if (c == U'\n') {
            out += "\xE2\x8F\x8E\n";  // a return sign, and the end of the line itself
        } else if (c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0xAD || c == 0x034F || c == 0x061C || c == 0x115F || c == 0x1160 || c == 0x17B4 ||
                   c == 0x17B5 || (c >= 0x180B && c <= 0x180F) || (c >= 0x2000 && c <= 0x200F) || (c >= 0x2028 && c <= 0x202F) ||
                   (c >= 0x205F && c <= 0x206F) || c == 0x3000 || c == 0x3164 || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || c == 0xFFA0 ||
                   (c >= 0xFFF0 && c <= 0xFFFB) || c >= 0xE0000) {
            char code[16];
            std::snprintf(code, sizeof(code), "<U+%04X>", static_cast<unsigned>(c));
            out += code;
        } else {
            AppendUtf8(out, c);
        }
    }
    return out;
}

// --- Reading a pane

PaneText ReadPane(const Terminal& term, const std::string& since, int maxLines, bool screenOnly) {
    PaneText out;
    maxLines = std::clamp(maxLines, 1, kMaxLines);
    const int64_t cursorLine = term.screenTop() + term.cursorY();
    char cursor[96];
    std::snprintf(cursor, sizeof(cursor), "%llu.%lld.%d.%d", static_cast<unsigned long long>(term.version()),
                  static_cast<long long>(cursorLine), term.cols(), term.altScreen() ? 1 : 0);
    out.cursor = cursor;

    uint64_t version = 0;
    int64_t line = 0;
    int cols = 0, alt = 0;
    char dot = 0;
    std::istringstream parts(since.substr(0, sizeof(cursor)));
    const bool given = static_cast<bool>(parts >> version >> dot >> line >> dot >> cols >> dot >> alt);
    if (given && since == out.cursor) {
        out.unchanged = true;
        return out;
    }
    int64_t last = term.endLine() - 1;
    while (last > cursorLine && last > term.firstLine() && term.LineText(last).empty()) --last;
    int64_t first = term.firstLine();
    if (screenOnly || term.altScreen()) {
        first = term.screenTop();
        out.whole = true;
    } else if (given && cols == term.cols() && alt == 0 && version <= term.version() && line >= 0 && line <= last) {
        first = std::max<int64_t>(first, line);
        out.omitted = first - line;  // scrolled out of what is kept
    } else {
        out.whole = true;
    }
    if (last - first + 1 > maxLines) {
        if (!out.whole) out.omitted += last - maxLines + 1 - first;
        first = last - maxLines + 1;
    }
    if (out.whole) out.omitted = first - term.firstLine();
    // From the start of a line that was wrapped, and of a private key, which is only known by its first line.
    while (first > term.firstLine() && term.GetLine(first - 1).wrapped) --first;
    for (int64_t back = first - 1, stop = std::max(term.firstLine(), first - 200); back >= stop; --back) {
        if (back > term.firstLine() && term.GetLine(back - 1).wrapped) continue;
        std::u32string text = term.LineText(back);  // whole, in a pane it is too long for
        for (int64_t next = back; text.size() < 200 && next < last && term.GetLine(next).wrapped;) text += term.LineText(++next);
        if (text.find(U"PRIVATE KEY-----") == std::u32string::npos) continue;
        if (text.find(U"-----BEGIN") != std::u32string::npos) first = back;
        break;
    }
    std::string text;
    for (char32_t c : term.GetText(first, 0, last, term.cols(), false))
        if (c != U'\r') AppendUtf8(text, c);
    out.text = RedactSecrets(text);
    if (out.text.size() > kMaxRead) {
        size_t cut = out.text.find('\n', out.text.size() - kMaxRead);
        cut = cut == std::string::npos ? out.text.size() : cut + 1;
        out.omitted += std::count(out.text.begin(), out.text.begin() + static_cast<std::ptrdiff_t>(cut), '\n');
        out.text.erase(0, cut);
    }
    return out;
}

// --- Doing a request

namespace {

Json ErrorAnswer(const std::string& error, const std::string& message) {
    Json j = Json::MakeObject();
    j.set("ok", false);
    j.set("error", error);
    j.set("message", message);
    return j;
}

Outcome Pair(const Op& op, Access& access, const Hooks& hooks) {
    Outcome out;
    std::string code;
    const std::string request = access.Ask(op.args["name"].asString(), hooks.now(), code, out.error, out.message);
    if (request.empty()) return out;
    std::string why;
    const bool shown = hooks.showCode(request, PlainName(op.args["name"].asString()), code, why);
    std::fill(code.begin(), code.end(), '\0');
    if (!shown) {
        access.EndRequest(request, hooks.now());
        return Fail("failed", "The code couldn't be shown: " + why);
    }
    out.result.set("request", request);
    out.result.set("expires_in_s", static_cast<int>(Access::kCodeMs / 1000));
    out.result.set("next", "Termi-nous is showing the user a code of 8 letters and digits. Ask the user to type it to you, then: "
                           "termi-nous-agent pair_code request=" + request + " code=<the code>");
    return out;
}

Outcome PairCode(const Op& op, Access& access, const Hooks& hooks) {
    Outcome out;
    bool ended = false;
    const std::string request = op.args["request"].asString();
    const std::string token = access.Enter(request, op.args["code"].asString(), hooks.now(), ended, out.error, out.message);
    if (ended) hooks.hideCode(request);
    if (token.empty()) return out;
    hooks.agentsChanged();
    out.result.set("token", token);
    out.result.set("next", "Give the token as the environment variable TERMINOUS_AGENT_TOKEN. Don't write it to a file or show it.");
    return out;
}

Outcome Do(const Agent& agent, Op op, Access& access, const Hooks& hooks) {
    const Outcome gone = Fail("not_paired", "The user has disconnected you, or agent access was turned off. Ask before pairing again.");
    std::string allowed;
    bool standing = false;
    for (;;) {
        if (!access.IsIn(agent.id, hooks.now())) return gone;
        Outcome out = hooks.run(agent, op, allowed);
        if (out.question) {
            // Allowed for good, or asked. Done again after, when the question may have become another (the pane has
            // closed, or is now a different host's): then that is asked, as only the text shown was agreed to.
            if (!access.IsAllowed(agent.id, out.question->key)) {
                const int answer = hooks.ask(agent, *out.question);
                if (!access.IsIn(agent.id, hooks.now())) return gone;
                if (answer != 1 && answer != 2)
                    return Fail("denied", "The user said no, or didn't answer in a minute. Don't try another way to do it: ask them.");
                if (answer == 2) access.Allow(agent.id, out.question->key);
                standing = answer == 2;
            } else {
                standing = true;
            }
            allowed = out.question->text;
            continue;
        }
        if (!out.then) {
            // So that it doesn't tell the user they will be asked.
            if (standing) out.result.set("not_asked_again", true);
            return out;
        }
        op = std::move(*out.then);
        allowed.clear();
        if (!hooks.pause()) return gone;
    }
}

}  // namespace

std::string Serve(const std::string& text, Access& access, const Hooks& hooks) noexcept {
    try {
        Request request;
        std::string why;
        if (!ParseRequest(text, request, why)) return ErrorAnswer("bad_request", why).Dump(-1);
        Json results = Json::MakeArray();
        bool ok = true;
        size_t size = 0;
        for (const Op& op : request.ops) {
            Outcome out;
            if (op.name == "pair") {
                out = Pair(op, access, hooks);
            } else if (op.name == "pair_code") {
                out = PairCode(op, access, hooks);
            } else if (const std::optional<Agent> agent = access.Find(request.token, hooks.now()); !agent) {
                out = Fail("not_paired", "You aren't connected (any more). Tell the user why you want to be, then: termi-nous-agent pair name=<your name>");
            } else if (op.name == "unpair") {
                access.Remove(agent->id);
                hooks.agentsChanged();
            } else {
                out = Do(*agent, op, access, hooks);
            }
            Json result = out.error.empty() ? std::move(out.result) : ErrorAnswer(out.error, out.message);
            if (out.error.empty()) result.set("ok", true);
            size_t length = result.Dump(-1).size();
            if (size + length > kMaxAnswer) {
                result = ErrorAnswer("too_large", "It was done, but the answer is too big. Ask for less at once, such as with max_lines, filter or key.");
                length = 0;
            }
            size += length;
            result.set("op", op.name);
            const bool failed = !result["ok"].asBool();
            results.push(std::move(result));
            if (failed) ok = false;
            if (failed && !request.keepGoing) break;
        }
        Json answer = Json::MakeObject();
        answer.set("ok", ok);
        answer.set("results", std::move(results));
        return answer.Dump(-1);
    } catch (...) {
        LogError("Answering an AI agent", CurrentExceptionText());
        return R"({"ok":false,"error":"failed","message":"Something went wrong in Termi-nous. Its error log has more."})";
    }
}

}  // namespace tn::agent
