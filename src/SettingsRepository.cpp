#include "SettingsRepository.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <set>

#include "Config.h"
#include "ConnectionBook.h"
#include "FileNames.h"
#include "SecretVault.h"
#include "Secrets.h"
#include "Utf.h"

#ifdef _WIN32
#include "Win32Common.h"

#include <shlobj.h>
#endif

namespace tn {

namespace {

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool HasControl(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
}

// Characters that don't show, or that turn the text around them: what is shown wouldn't be what is used.
bool HasInvisible(const std::string& s) {
    for (char32_t c : DecodeUtf8(s))
        if ((c >= 0x80 && c < 0xA0) || (c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E) ||
            (c >= 0x2060 && c <= 0x206F) || c == 0xFEFF || c == 0xFFFD)
            return true;
    return false;
}

bool IsLocalAddress(const std::string& a) {
    const auto slash = [&](size_t i) { return i < a.size() && (a[i] == '\\' || a[i] == '/'); };
    if (a.size() >= 3 && std::isalpha(static_cast<unsigned char>(a[0])) && a[1] == ':' && slash(2)) return true;
    // \\server\share, but not \\?\ and \\.\, which name devices.
    return a.size() >= 3 && slash(0) && slash(1) && !slash(2) && a[2] != '?' && a[2] != '.';
}

std::vector<std::string> Split(const std::string& s, char at) {
    std::vector<std::string> parts;
    for (size_t from = 0;;) {
        const size_t to = s.find(at, from);
        parts.push_back(s.substr(from, to - from));
        if (to == std::string::npos) return parts;
        from = to + 1;
    }
}

// A secret typed into free text: a value, a comment.
bool LooksSecret(const std::string& text) {
    using std::regex;
    constexpr auto icase = regex::ECMAScript | regex::icase;
    // None is a secret, though RedactSecrets would mask it: a reference to a saved one (or nothing at all), ssh's options
    // about passwords, a number of tokens, and git's credential helper.
    static const regex reference(
        R"((^|[\s=(:\[,{])(["'](?:vault|cred|op|bw|dashlane|keeper|keepass):[^"'\n]*["']|(?:vault|cred|op|bw|dashlane|keeper|keepass):[^"'\s,;@]+(?=[\s,;)}\]]|$)|""|''))",
        icase);
    static const regex harmless(
        R"(\b(?:(?:PasswordAuthentication|NumberOfPasswordPrompts|GSSAPIDelegateCredentials)(?:\s{0,4}=\s{0,4}|\s{1,4})(?:yes|no|\d{1,2}))"
        R"(|tokens(?:=|\s{1,4})[\d,*\-]{1,9}|credential\.helper(?:=|\s{1,4})[\w\-]{1,40})(?=["'\s,;]|$))",
        icase);
    // Passwords that programs take in ways RedactSecrets doesn't know, and names such as DB_PASS.
    static const regex others(
        R"((?:sshpass\s+-p|\s-pw\s)\s*[^\s<])"
        R"(|\b(?:mysql|mariadb)\w{0,16}\s(?:[^\n]{0,500}\s)?-p(?:[^\s"']|'[^'\n]|"[^"\s,}\]]))"
        R"(|\bcurl\S{0,8}\s[^\n]{0,500}(?:-u|--user)[\s=]*["']?[^\s:"']{0,200}:[^\s"'])"
        R"(|(?:^|[\s"'])/(?:p|pass):[^\s"'])"
        R"(|\b(?:\w{1,64}_|ssh|pg|db)?(?:pass|passphrase|passcode)["']?\s*[:=]\s*["']?[^\s<,;"'{}\]])"
        R"(|\b\w{1,64}_(?:key|pat|pw|auth)["']?\s*[:=]\s*["']?(?!~|[a-z]:[\\/]|%)[^\s<,;"'{}\]])",
        icase);
    try {
        const std::string rest = std::regex_replace(text, harmless, "");
        int count = 0;
        RedactSecrets(std::regex_replace(rest, reference, "$1[REDACTED]"), &count);  // what it leaves alone
        return count > 0 || std::regex_search(std::regex_replace(rest, reference, "$1<>"), others);
    } catch (const std::regex_error&) {
        return true;  // text that can't be searched isn't passed on unsearched
    }
}

// Whether what is under this name is a secret, whatever it looks like.
bool IsSecretName(const std::string& name, bool environment) {
    if (IsSecretKeyName(name)) return true;
    const std::string n = Lower(name);
    if (environment && (n == "pwd" || n == "oldpwd" || n.ends_with("public_key"))) return false;  // folders, and a key that isn't secret
    if (n == "passwordmanagers") return false;  // the paths of their databases; what is under it is looked at by its own name
    for (const char* word : {"password", "passwd", "passphrase", "pwd", "secret", "token", "apikey", "api_key", "api-key", "accesskey",
                             "access_key", "access-key", "privatekey", "private_key", "private-key", "credential", "community", "authorization"})
        if (n.find(word) != std::string::npos) return true;
    if (n == "authfrom" || n == "privacyfrom") return true;  // SNMP's, references as a rule
    if (!environment) return false;
    if (n.ends_with("pass") && !n.ends_with("bypass")) return true;  // SSHPASS
    for (const std::string end : {"pass", "key", "pat", "pw", "auth"})
        if (n == end || (n.size() > end.size() && n.compare(n.size() - end.size() - 1, std::string::npos, "_" + end) == 0)) return true;
    return false;
}

constexpr size_t kMostRestored = 8u << 20;

// Reads the text itself rather than Json's result, which has no comments and only the last of two same names. Only for
// text that Json::Parse takes: that bounds the depth, and what is checked here is little.
class SecretFinder {
public:
    explicit SecretFinder(const std::string& text) : s_(text) {
        if (s_.compare(0, 3, "\xEF\xBB\xBF") == 0) pos_ = 3;
        Value({}, {}, false, false);
        Space();
    }
    std::vector<std::string> found;

private:
    char At(size_t i) const { return i < s_.size() ? s_[i] : '\0'; }

    void Report(const std::string& where, size_t at) {
        if (at > counted_) {  // on from the last one: there may be many
            line_ += std::count(s_.begin() + static_cast<std::ptrdiff_t>(counted_), s_.begin() + static_cast<std::ptrdiff_t>(at), '\n');
            counted_ = at;
        }
        found.push_back(where + " (line " + std::to_string(line_) + ")");
    }

    void Space() {
        while (pos_ < s_.size()) {
            const size_t from = pos_;
            if (std::isspace(static_cast<unsigned char>(s_[pos_]))) {
                ++pos_;
                continue;
            }
            if (s_[pos_] != '/' || (At(pos_ + 1) != '/' && At(pos_ + 1) != '*')) return;
            const bool line = At(pos_ + 1) == '/';
            const size_t end = s_.find(line ? "\n" : "*/", pos_ + 2);
            pos_ = end == std::string::npos ? s_.size() : line ? end : end + 2;
            if (LooksSecret(s_.substr(from + 2, pos_ - from - 2))) Report("a comment", from);
        }
    }

    std::string String() {
        const size_t from = pos_++;
        while (pos_ < s_.size() && s_[pos_] != '"') pos_ += s_[pos_] == '\\' ? 2 : 1;
        pos_ = std::min(pos_ + 1, s_.size());
        Json value;
        Json::Parse(s_.substr(from, pos_ - from), value);
        return value.asString();
    }

    void Value(const std::string& path, const std::string& name, bool environment, bool secret) {
        Space();
        const size_t from = pos_;
        const std::string where = path.empty() ? "the file" : path;
        if (At(pos_) == '{' || At(pos_) == '[') {
            const bool object = s_[pos_++] == '{';
            for (size_t i = 0;; ++i) {
                Space();
                if (pos_ >= s_.size()) return;
                if (s_[pos_] == '}' || s_[pos_] == ']') {
                    ++pos_;
                    return;
                }
                const size_t before = pos_;
                if (!object) {
                    Value(path + "[" + std::to_string(i) + "]", name, environment, secret);
                } else if (s_[pos_] == '"') {
                    std::string key = String();
                    if (LooksSecret(key)) {
                        Report("a name in " + where, before);
                        key = "...";
                    }
                    Space();
                    if (At(pos_) == ':') ++pos_;
                    // Shown as it is but for what isn't readable, and cut short.
                    std::string shown = key.substr(0, 60);
                    for (char& c : shown)
                        if (static_cast<unsigned char>(c) < 0x20) c = '?';
                    Value(path.empty() ? shown : path + "." + shown, key, Lower(name) == "environment",
                          secret || IsSecretName(key, Lower(name) == "environment"));
                }
                Space();
                if (At(pos_) == ',') ++pos_;
                if (pos_ == before) ++pos_;  // not JSON: on to the end all the same
            }
        }
        if (At(pos_) == '"') {
            const std::string value = String();
            KeyChord chord;
            CredentialRef reference;
            if (value.empty() || ParseCredentialRef(value, reference)) return;
            // An action such as secretVault, with its keys.
            if (path.rfind("keybindings.", 0) == 0 && (value == "none" || ParseKeyChord(value, chord))) return;
            if (secret || LooksSecret(value)) Report(where, from);
            return;
        }
        while (pos_ < s_.size() && !std::strchr(",]}/ \t\r\n", s_[pos_])) ++pos_;
        // A number is a secret only under a name that is one's: "maxTokens" is a setting.
        const bool number = At(from) == '-' || std::isdigit(static_cast<unsigned char>(At(from)));
        if (number && secret && (environment || IsSecretKeyName(name))) Report(where, from);
    }

    const std::string& s_;
    size_t pos_ = 0, counted_ = 0;
    std::ptrdiff_t line_ = 1;  // of counted_
};

}  // namespace

SettingsRepository SettingsRepositoryFromJson(const Json& value) {
    SettingsRepository r{value["address"].asString(), value["branch"].asString(), value["folder"].asString(), {}};
    for (const SettingsUploadFile& f : SettingsUploadFiles()) {
        bool chosen = f.chosen;
        if (const Json& files = value["files"]; files.isArray()) {
            chosen = false;
            for (size_t i = 0; i < files.size(); ++i) chosen = chosen || files.at(i).asString() == f.name;
        }
        if (chosen) r.files.push_back(f.name);
    }
    return r;
}

Json SettingsRepositoryToJson(const SettingsRepository& repository) {
    Json files = Json::MakeArray();
    for (const std::string& f : repository.files) files.push(f);
    Json out = Json::MakeObject();
    out.set("address", repository.address);
    out.set("branch", repository.branch);
    out.set("folder", repository.folder);
    out.set("files", std::move(files));
    return out;
}

const std::vector<SettingsUploadFile>& SettingsUploadFiles() {
    static const std::vector<SettingsUploadFile> kFiles = {
        {"settings.json", "settings, profiles and hosts", true, true},
        {"launchers.json", "what PowerToys Run can open", true, false},
        {"workspaces.json", "named workspaces", true, true},
        {"workspace.json", "the open tabs and their folders", false, true},
    };
    return kFiles;
}

std::string RepositoryAddressProblem(const std::string& a) {
    if (a.empty()) return "Enter the repository's address.";
    if (a.size() > 2000 || HasControl(a) || HasInvisible(a)) return "The repository's address has characters that can't be used in one.";
    if (a[0] == '-') return "A repository's address can't begin with \"-\": git would take it for an option.";
    if (IsLocalAddress(a)) {
        return a.find_first_of("<>\"|?*") != std::string::npos || a.find(':', 2) != std::string::npos
                   ? "The repository's folder has characters that Windows doesn't allow in one." : "";
    }
    const std::string kinds = "Use an https:// or ssh:// address, user@host:path, or the full path of a folder on this PC or the network.";
    const std::string lower = Lower(a);
    if (lower.rfind("http://", 0) == 0) return "http:// isn't encrypted, so the settings could be read on the way. Use https://.";
    if (a.find(' ') != std::string::npos) return "The repository's address has a space in it. " + kinds;

    static const std::regex host(R"((?:[A-Za-z0-9](?:[A-Za-z0-9.\-]*[A-Za-z0-9])?|\[[0-9A-Fa-f:.]+\])(?::\d{1,5})?)");
    static const std::regex user(R"([A-Za-z0-9_][A-Za-z0-9._\-]*)");
    std::string address, path, login;
    const bool https = lower.rfind("https://", 0) == 0, ssh = lower.rfind("ssh://", 0) == 0;
    if (https || ssh) {
        const size_t from = a.find("//") + 2, slash = a.find('/', from);
        address = a.substr(from, slash - from);
        path = slash == std::string::npos ? "" : a.substr(slash + 1);
        const size_t at = address.rfind('@');
        if (at != std::string::npos) {
            login = address.substr(0, at);
            address.erase(0, at + 1);
            if (https || login.find(':') != std::string::npos)
                return "The address has a user name, password or token in it. Leave it out: it would be kept in settings.json and "
                       "uploaded. Git signs in by itself, with Git Credential Manager or an SSH key.";
        }
        if (https && a.find_first_of("?#") != std::string::npos) return "A repository's https:// address has no \"?\" or \"#\" in it.";
    } else {
        // user@host:path
        const size_t at = a.find('@'), colon = a.find(':', at == std::string::npos ? 0 : at);
        if (at == std::string::npos || colon == std::string::npos) return kinds;
        login = a.substr(0, at);
        if (login.find(':') != std::string::npos) return kinds;
        address = a.substr(at + 1, colon - at - 1);
        path = a.substr(colon + 1);
        if (address.find(':') != std::string::npos || (!path.empty() && path[0] == ':')) return kinds;
        if (login.empty()) return kinds;
    }
    if (!login.empty() && !std::regex_match(login, user)) return "The user name in the repository's address isn't one ssh takes.";
    if (!std::regex_match(address, host)) return "The repository's address has no usable host name in it. " + kinds;
    if (path.empty() || path[0] == '-') return "The repository's address doesn't say which repository. " + kinds;
    if (LooksSecret(a)) return "The repository's address looks as if it has a password or token in it. Leave it out: git signs in by itself.";
    return {};
}

std::string RepositoryBranchProblem(const std::string& branch) {
    if (branch.empty()) return {};
    // git check-ref-format's rules.
    const std::string bad = "\"" + branch + "\" isn't a name git allows for a branch.";
    if (branch.size() > 200 || HasControl(branch) || HasInvisible(branch)) return "The branch's name has characters that can't be used in one.";
    if (branch[0] == '-' || branch == "@" || branch == "HEAD" || branch.back() == '.' || branch.find("..") != std::string::npos ||
        branch.find("@{") != std::string::npos || branch.find_first_of(" ~^:?*[\\") != std::string::npos)
        return bad;
    for (const std::string& part : Split(branch, '/'))
        if (part.empty() || part[0] == '.' || (part.size() >= 5 && Lower(part).compare(part.size() - 5, 5, ".lock") == 0)) return bad;
    return {};
}

std::string RepositoryFolderProblem(const std::string& folder) {
    if (folder.empty()) return {};
    if (folder.size() > 200 || HasControl(folder) || HasInvisible(folder)) return "The folder's name has characters that can't be used in one.";
    std::string f = folder;
    std::replace(f.begin(), f.end(), '\\', '/');
    if (f[0] == '/' || f.find(':') != std::string::npos)
        return "The folder is one inside the repository, such as termi-nous or pcs/laptop, not one on a drive.";
    static const std::regex shortGit(R"(\.git|git~\d+)", std::regex::icase);
    for (const std::string& part : Split(f, '/')) {
        if (part == "." || part == "..") return "The folder can't have \".\" or \"..\" in it: it must stay inside the repository.";
        if (part.empty()) return "The folder has a part without a name.";
        // A name with a dot or space at its end is the same folder as without, to Windows.
        const size_t last = part.find_last_not_of(". ");
        if (std::regex_match(part.substr(0, last == std::string::npos ? 0 : last + 1), shortGit))
            return "\"" + part + "\" is where git keeps its own files.";
        if (WindowsFileName(part) != part) return "\"" + part + "\" can't be a folder's name on Windows.";
    }
    return {};
}

std::vector<std::string> FindSecretSettings(const std::string& text) {
    Json json;
    std::string error;
    if (!Json::Parse(text, json, &error)) return {"the whole file, which can't be checked, as it isn't valid JSON (" + error + ")"};
    return SecretFinder(text).found;
}

std::string ExplainGitOutput(const std::string& said) {
    const auto has = [&](const char* words) { return said.find(words) != std::string::npos; };
    if (has("could not read Username") || has("could not read Password") || has("Authentication failed") || has("Permission denied (publickey"))
        return "Git isn't signed in to this repository's server. Run git ls-remote with the address in a terminal and sign in there, then try again.\n\n";
    if (has("Repository not found"))
        return "There is no repository at this address, or the account that git is signed in with can't see it.\n\n";
    return {};
}

std::string RedactGitOutput(const std::string& text) {
    // A server's messages come through git too. Codes that change how a terminal shows them are taken out.
    static const std::regex codes("\x1b\\[[0-9;?]*[A-Za-z]");
    static const std::regex login(R"((://)[^\s/@]{1,500}@)");
    // Read as UTF-8 first: a character written in more bytes than it needs would only show after the search.
    const std::string tail = WideToUtf8(Utf8ToWide(text.size() > 4000 ? text.substr(text.size() - 4000) : text));
    std::string out;
    try {
        out = RedactSecrets(std::regex_replace(std::regex_replace(tail, codes, ""), login, "$1[REDACTED]@"));
    } catch (const std::regex_error&) {
        return "[REDACTED]";
    }
    std::erase_if(out, [](char c) { return static_cast<unsigned char>(c) < 0x20 && c != '\n'; });
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    if (out.size() > 1200) out = "..." + WideToUtf8(Utf8ToWide(out.substr(out.size() - 1200)));
    return out;
}

std::string RestoredFileProblem(const std::string& name, const std::string& text) {
    if (text.size() > kMostRestored) return name + " in the repository is too large (over 8 MB).";
    std::string again;
    bool valid = true;
    for (char32_t c : DecodeUtf8(text)) {
        valid = valid && c <= 0x10FFFF && !(c >= 0xD800 && c <= 0xDFFF);
        AppendUtf8(again, c);
    }
    if (!valid || again != text) return name + " in the repository isn't text in UTF-8.";
    Json json;
    std::string error;
    if (!Json::Parse(text, json, &error)) return name + " in the repository isn't valid JSON (" + error + ").";
    const char* const list = name == "workspace.json" ? "tabs" : name == "workspaces.json" ? "workspaces" : nullptr;
    if (!json.isObject() || (list && !json[list].isArray())) return name + " in the repository isn't what Termi-nous writes there.";
    return {};
}

std::string RestoredName(const std::string& name) {
    std::string out;
    size_t n = 0;
    for (char32_t c : DecodeUtf8(name)) {
        if (++n > 40) return out + "...";
        std::string one;
        AppendUtf8(one, c);
        out += HasControl(one) || HasInvisible(one) ? "?" : one;
    }
    return out;
}

std::vector<std::string> RestoredDifferences(const std::string& name, const std::string& now, const std::string& restored) {
    Json before, after;
    Json::Parse(now, before);
    Json::Parse(restored, after);
    const auto line = [&](const std::string& what, const std::vector<std::string>& names) {
        std::string out = what;
        for (size_t i = 0; i < names.size() && i < 5; ++i) out += (i ? ", " : ": ") + RestoredName(names[i]);
        return names.size() > 5 ? out + " and " + std::to_string(names.size() - 5) + " more" : out;
    };
    // The entries of a list that aren't in the one here under their name.
    const auto changed = [](const Json& old, const Json& list) {
        std::set<std::string> here;
        for (size_t i = 0; old.isArray() && i < old.size(); ++i) here.insert(old.at(i).Dump(0));
        std::vector<std::string> names;
        for (size_t i = 0; list.isArray() && i < list.size(); ++i) {
            const std::string entry = list.at(i)["name"].asString();
            if (!entry.empty() && !here.count(list.at(i).Dump(0))) names.push_back(entry);
        }
        return names;
    };
    std::vector<std::string> out;
    if (name == "workspace.json") {
        std::vector<std::string> profiles;
        const std::function<void(const Json&)> walk = [&](const Json& node) {
            if (node["type"].asString("pane") == "split") {
                walk(node["first"]);
                walk(node["second"]);
            } else if (node.isObject()) {
                profiles.push_back(node["profile"].asString());
            }
        };
        for (size_t i = 0; i < after["tabs"].size(); ++i) walk(after["tabs"].at(i)["tree"]);
        if (!profiles.empty()) out.push_back(line("started with Termi-nous (" + std::to_string(profiles.size()) + ")", profiles));
        return out;
    }
    if (name == "workspaces.json") {
        const std::vector<std::string> names = changed(before["workspaces"], after["workspaces"]);
        if (!names.empty()) out.push_back(line("named workspaces", names));
        return out;
    }
    static const std::vector<std::string> kFirst = {"profiles", "defaults", "commands", "editorCommand", "connectionBooks", "hosts", "tunnels",
                                                    "hostLookup", "defaultProfile", "checkForUpdates", "auditLogging", "logDirectory",
                                                    "disabledPlugins"};
    static const std::vector<std::string> kLooks = {
        "fontFace", "fontSize", "scrollback", "padding", "cursorBlink", "theme", "iconPack", "iconPacks", "backdrop", "opacity",
        "backgroundImageOpacity", "backgroundImageStretch", "copyOnSelect", "notifications", "tabBarAutoHide", "tabBarMonitor", "panelWidthPercent",
        "panelHeightPercent", "sectionOrder", "hiddenSections", "schemes", "lastUpdateCheck", "settingsRepository"};
    // Looked up here, as a file from elsewhere may have any number of names, and Json looks along them all for each.
    std::map<std::string, const Json*> old, given;
    std::vector<std::string> keys = kFirst;
    std::set<std::string> known(kLooks.begin(), kLooks.end());
    known.insert(kFirst.begin(), kFirst.end());
    for (const auto& [j, values] : {std::pair(&after, &given), std::pair(&before, &old)})
        for (size_t i = 0; j->isObject() && i < j->objectSize(); ++i) {
            values->emplace(j->keyAt(i), &j->valueAt(i));
            if (known.insert(j->keyAt(i)).second) keys.push_back(j->keyAt(i));
        }
    const Json none;
    const auto in = [&](const std::map<std::string, const Json*>& values, const std::string& key) -> const Json& {
        const auto at = values.find(key);
        return at == values.end() ? none : *at->second;
    };
    for (const std::string& key : keys)
        if (in(old, key).Dump(0) != in(given, key).Dump(0)) out.push_back(line(RestoredName(key), changed(in(old, key), in(given, key))));
    constexpr size_t kMost = 14;
    if (out.size() > kMost) {
        const size_t more = out.size() - kMost;
        out.resize(kMost);
        out.push_back("and " + std::to_string(more) + " more");
    }
    return out;
}

std::vector<std::string> SecretReferences(const std::string& text) {
    std::vector<std::string> found;
    std::set<std::string> seen;
    const std::function<void(const Json&)> walk = [&](const Json& j) {
        CredentialRef reference;
        const std::string value = j.asString();
        if (ParseCredentialRef(value, reference) && reference.kind != CredentialRef::Manager && seen.insert(value).second)
            found.push_back(value);
        for (size_t i = 0; i < j.size(); ++i) walk(j.isObject() ? j.valueAt(i) : j.at(i));
    };
    Json json;
    if (Json::Parse(text, json)) walk(json);
    return found;
}

#ifdef _WIN32

namespace {

namespace fs = std::filesystem;

bool IsFile(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool ReadBytes(const fs::path& path, std::string& bytes) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    bytes.assign(std::istreambuf_iterator<char>(in), {});
    return !in.bad();
}

bool SameName(const std::string& a, const std::string& b) {
    const std::wstring x = Utf8ToWide(a), y = Utf8ToWide(b);
    return CompareStringOrdinal(x.c_str(), static_cast<int>(x.size()), y.c_str(), static_cast<int>(y.size()), TRUE) == CSTR_EQUAL;
}

// The empty folder given to git as the one with hooks.
std::string NoHooks(const std::wstring& work) {
    std::string path = WideToUtf8(work) + "/no-hooks";
    std::replace(path.begin(), path.end(), '\\', '/');
    return path;
}

// Termi-nous' environment without what would lead git to another repository or have it run or log something else.
std::wstring GitEnvironment(const std::wstring& work, bool local) {
    static const wchar_t* const kKept[] = {L"GIT_SSH", L"GIT_SSH_COMMAND", L"GIT_SSH_VARIANT", L"GIT_AUTHOR_NAME", L"GIT_AUTHOR_EMAIL",
                                           L"GIT_COMMITTER_NAME", L"GIT_COMMITTER_EMAIL", L"GIT_CONFIG_GLOBAL", L"GIT_CONFIG_SYSTEM",
                                           L"GIT_CONFIG_NOSYSTEM", L"GIT_SSL_CAINFO", L"GIT_SSL_CAPATH"};
    std::wstring out;
    const auto add = [&](const std::wstring& entry) { (out += entry) += L'\0'; };
    if (wchar_t* const all = GetEnvironmentStringsW()) {
        for (const wchar_t* e = all; *e; e += wcslen(e) + 1) {
            const std::wstring entry = e, name = entry.substr(0, entry.find(L'=', 1));
            if (_wcsnicmp(name.c_str(), L"GIT_", 4) == 0 &&
                std::none_of(std::begin(kKept), std::end(kKept), [&](const wchar_t* k) { return _wcsicmp(k, name.c_str()) == 0; }))
                continue;
            if (_wcsicmp(name.c_str(), L"SSH_ASKPASS_REQUIRE") == 0) continue;
            add(entry);
        }
        FreeEnvironmentStringsW(all);
    }
    add(std::wstring(L"GIT_ALLOW_PROTOCOL=") + (local ? L"file" : L"https:ssh"));
    add(L"GIT_TERMINAL_PROMPT=0");
    add(L"GIT_NO_LAZY_FETCH=1");
    add(L"GIT_CEILING_DIRECTORIES=" + work);
    add(L"SSH_ASKPASS_REQUIRE=force");  // or ssh would ask in a console that nobody sees
    out += L'\0';
    return out;
}

}  // namespace

bool KeepOwnSettings(const SettingsRepository& own, const std::string& now, std::string& text, std::string& error) {
    Json mine, theirs;
    Json::Parse(now, mine);  // one that can't be read has nothing to keep
    if (!Json::Parse(text, theirs, &error)) return false;
    const std::pair<std::string, Json> kept[] = {{"settingsRepository", SettingsRepositoryToJson(own)},
                                                 {"lastUpdateCheck", mine["lastUpdateCheck"].asString()},
                                                 // Whether agents may control this computer isn't for a file from elsewhere to say.
                                                 {"agentAccess", mine["agentAccess"].asBool()}};
    for (const auto& [key, value] : kept) {
        const bool none = (value.isString() && value.asString().empty()) || (value.isBool() && !value.asBool());
        if (theirs[key].Dump(0) == value.Dump(0) || (none && !theirs.has(key))) continue;
        text = SetTopLevelJson(text, key, value);
        if (Json::Parse(text, theirs, &error) && theirs[key].Dump(0) == value.Dump(0)) continue;
        error = "settings.json in the repository has " + key + " in it in a way that can't be changed.";
        return false;
    }
    return true;
}

bool ReplaceSettingsFiles(const std::wstring& folder, const std::vector<std::pair<std::string, std::string>>& files,
                          std::vector<std::string>& backups, std::string& error) {
    struct Item {
        std::wstring path, temp, backup;  // no backup: there was no such file
        bool replaced = false;
    };
    std::vector<Item> items;
    backups.clear();
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t stamp[64];
    swprintf_s(stamp, L".before-restore-%04d-%02d-%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    const auto why = [](const std::string& what) { return what + ": " + WideToUtf8(LastErrorMessage()); };
    const auto move = [](const std::wstring& from, const std::wstring& to) {
        return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    };
    const auto undo = [&](const std::string& problem) {
        bool whole = true;
        for (const Item& i : items) {
            DeleteFileW(i.temp.c_str());
            if (i.replaced && i.backup.empty()) whole = DeleteFileW(i.path.c_str()) && whole;
            else if (i.replaced) whole = CopyFileW(i.backup.c_str(), i.temp.c_str(), FALSE) && move(i.temp, i.path) && whole;
        }
        error = problem + "\n\n";
        if (whole) {
            for (const Item& i : items)
                if (!i.backup.empty()) DeleteFileW(i.backup.c_str());
            backups.clear();
            error += "Nothing was changed.";
        } else {
            error += "Not every file could be put back as it was. The copies made before are in " + WideToUtf8(folder) + ":";
            for (const std::string& b : backups) error += "\n- " + b;
        }
        return false;
    };
    for (const auto& [name, text] : files) {
        const std::wstring wide = Utf8ToWide(name), path = folder + L"\\" + wide;
        items.push_back({path, path + L".restore.tmp", {}});
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_FILE_NOT_FOUND) {
            const std::wstring base = wide.substr(0, wide.rfind(L'.')) + stamp;
            std::wstring copy = base + L".json";
            for (int n = 2; !CopyFileW(path.c_str(), (folder + L"\\" + copy).c_str(), TRUE); ++n) {
                if (GetLastError() != ERROR_FILE_EXISTS || n > 99) return undo(why("Couldn't make a copy of " + name));
                copy = base + L"-" + std::to_wstring(n) + L".json";
            }
            items.back().backup = folder + L"\\" + copy;
            backups.push_back(WideToUtf8(copy));
        }
        std::ofstream out(fs::path(items.back().temp), std::ios::binary | std::ios::trunc);
        if (!out.write(text.data(), static_cast<std::streamsize>(text.size())) || !out.flush()) {
            out.close();
            return undo("Couldn't write " + name + ". The disk may be full, or the folder read-only.");
        }
    }
    for (size_t i = 0; i < items.size(); ++i) {
        if (!move(items[i].temp, items[i].path)) return undo(why("Couldn't replace " + files[i].first));
        items[i].replaced = true;
    }
    return true;
}

std::wstring GitOnPath(const std::wstring& path, const std::wstring& currentFolder) {
    const auto plain = [](std::wstring folder) {
        std::replace(folder.begin(), folder.end(), L'/', L'\\');
        while (!folder.empty() && folder.back() == L'\\') folder.pop_back();
        return folder;
    };
    for (size_t from = 0; from <= path.size();) {
        const size_t to = std::min(path.find(L';', from), path.size());
        std::wstring folder = path.substr(from, to - from);
        from = to + 1;
        std::erase(folder, L'"');
        folder = plain(folder);
        if (!IsLocalAddress(WideToUtf8(folder) + "\\") || _wcsicmp(folder.c_str(), plain(currentFolder).c_str()) == 0) continue;
        if (IsFile(folder + L"\\git.exe")) return folder + L"\\git.exe";
    }
    return {};
}

std::wstring FindGit() {
    std::vector<std::wstring> places;
    for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
        wchar_t path[MAX_PATH] = {};
        DWORD size = sizeof(path);
        if (RegGetValueW(root, L"SOFTWARE\\GitForWindows", L"InstallPath", RRF_RT_REG_SZ, nullptr, path, &size) == ERROR_SUCCESS)
            places.push_back(path);
    }
    for (const GUID& id : {FOLDERID_ProgramFiles, FOLDERID_UserProgramFiles}) {
        PWSTR folder = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &folder))) places.push_back(std::wstring(folder) + L"\\Git");
        CoTaskMemFree(folder);
    }
    for (const std::wstring& p : places)
        if (IsLocalAddress(WideToUtf8(p)) && IsFile(p + L"\\cmd\\git.exe")) return p + L"\\cmd\\git.exe";
    std::wstring path(GetEnvironmentVariableW(L"PATH", nullptr, 0), L'\0');
    path.resize(GetEnvironmentVariableW(L"PATH", path.data(), static_cast<DWORD>(path.size())));
    return GitOnPath(path, LaunchFolder());
}

std::wstring QuoteForCommandLine(const std::wstring& argument) {
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) return argument;
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t c : argument) {
        if (c == L'"') out.append(slashes + 1, L'\\');  // doubled, and one for the quotation mark
        slashes = c == L'\\' ? slashes + 1 : 0;
        out += c;
    }
    out.append(slashes, L'\\');
    return out + L'"';
}

SettingsGit::SettingsGit(std::wstring git, std::wstring work, const std::atomic<bool>& cancel,
                         std::function<void(const char*)> step, std::chrono::milliseconds limit)
    : git_(std::move(git)), work_(std::move(work)), cancel_(cancel), step_(std::move(step)), limit_(limit) {}

SettingsGit::~SettingsGit() {
    std::error_code ec;
    fs::remove_all(work_, ec);
}

std::vector<std::string> SettingsGit::Paths() const {
    std::vector<std::string> out;
    for (const auto& [name, bytes] : files_) out.push_back((to_.folder.empty() ? "" : to_.folder + "/") + name);
    return out;
}

// Runs git in the work folder, without a window. What it reads and prints goes through files there, so that nothing
// waits for a pipe that another program holds open.
bool SettingsGit::Git(const std::vector<std::string>& arguments, const std::string& input, std::string& output,
                         std::string& error) {
    output.clear();
    if (cancel_) {
        error = "Stopped.";
        return false;
    }
    std::vector<std::string> all = {"-c", "core.hooksPath=" + NoHooks(work_), "-c", "core.fsmonitor=false", "-c", "submodule.recurse=false",
                                    "-c", "gc.auto=0", "-c", "maintenance.auto=false", "-c", "user.useConfigOnly=true"};
    all.insert(all.end(), arguments.begin(), arguments.end());
    std::wstring command = QuoteForCommandLine(git_);
    for (const std::string& a : all) command += L" " + QuoteForCommandLine(Utf8ToWide(a));
    if (command.size() > 32000) {
        error = "The command for git is too long.";
        return false;
    }

    const std::wstring files[] = {work_ + L"\\in", work_ + L"\\out", work_ + L"\\err"};
    {
        std::ofstream in(fs::path(files[0]), std::ios::binary | std::ios::trunc);
        if (!in.write(input.data(), static_cast<std::streamsize>(input.size())) || !in.flush()) {
            error = "Couldn't write to " + WideToUtf8(work_) + ".";
            return false;
        }
    }
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE handles[3];
    bool opened = true;
    for (int i = 0; i < 3; ++i) {
        handles[i] = CreateFileW(files[i].c_str(), i == 0 ? GENERIC_READ : GENERIC_WRITE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa, i == 0 ? OPEN_EXISTING : CREATE_ALWAYS, 0, nullptr);
        opened = opened && handles[i] != INVALID_HANDLE_VALUE;
    }
    const auto closeFiles = [&] {
        for (HANDLE& h : handles)
            if (h != INVALID_HANDLE_VALUE) CloseHandle(std::exchange(h, INVALID_HANDLE_VALUE));
    };
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SIZE_T listSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &listSize);
    std::vector<char> listMemory(listSize);
    const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(listMemory.data());
    // Only these three handles, as Termi-nous has others that git and what it starts have no business holding.
    const bool listed = InitializeProcThreadAttributeList(list, 1, 0, &listSize) != FALSE;
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = handles[0];
    si.StartupInfo.hStdOutput = handles[1];
    si.StartupInfo.hStdError = handles[2];
    si.lpAttributeList = list;
    PROCESS_INFORMATION pi{};
    std::wstring environment = GitEnvironment(work_, IsLocalAddress(to_.address));
    bool started = opened && job && listed && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
                   UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr) &&
                   CreateProcessW(git_.c_str(), command.data(), nullptr, nullptr, TRUE,
                                  CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                                  environment.data(), work_.c_str(), &si.StartupInfo, &pi);
    if (started && !AssignProcessToJobObject(job, pi.hProcess)) {  // it couldn't be stopped with all it starts
        const DWORD why = GetLastError();
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        SetLastError(why);
        started = false;
    }
    const std::string why = started ? std::string() : WideToUtf8(LastErrorMessage());
    if (listed) DeleteProcThreadAttributeList(list);
    closeFiles();
    if (!started) {
        if (job) CloseHandle(job);
        error = "Couldn't run git: " + why;
        return false;
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    constexpr uintmax_t kMostOutput = 64u << 20;
    std::string stopped;
    while (WaitForSingleObject(pi.hProcess, 50) == WAIT_TIMEOUT) {
        std::error_code ec, ec2;
        const uintmax_t printed = fs::file_size(files[1], ec), said = fs::file_size(files[2], ec2);
        if (cancel_) stopped = "Stopped.";
        else if (std::chrono::steady_clock::now() > deadline_) stopped = "Git took too long, so it was stopped.";
        else if ((!ec && printed > kMostOutput) || (!ec2 && said > kMostOutput)) stopped = "Git printed too much, so it was stopped.";
        else continue;
        break;
    }
    TerminateJobObject(job, 1);  // with whatever it left running
    WaitForSingleObject(pi.hProcess, 5000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(job);
    if (!stopped.empty()) {
        error = stopped;
        return false;
    }
    std::string said;
    if (!ReadBytes(files[1], output) || !ReadBytes(files[2], said)) {
        error = "Couldn't read what git printed.";
        return false;
    }
    if (code == 0) return true;
    said = RedactGitOutput(said);
    error = ExplainGitOutput(said) + "Git said:\n" + (said.empty() ? "nothing, but ended with code " + std::to_string(code) : said);
    return false;
}

bool SettingsGit::Look(Remote& remote, std::string& error) {
    std::string out;
    if (!Git({"ls-remote", "--symref", "--", to_.address, "HEAD", "refs/heads/*"}, {}, out, error)) return false;
    remote = {};
    for (const std::string& line : Split(out, '\n')) {
        const size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        const std::string what = line.substr(0, tab), name = line.substr(tab + 1);
        if (name == "HEAD" && what.rfind("ref: refs/heads/", 0) == 0) remote.defaultBranch = what.substr(16);
        if (name.rfind("refs/heads/", 0) != 0) continue;
        remote.empty = false;
        if (!to_.branch.empty() && name == "refs/heads/" + to_.branch) remote.tip = what;
    }
    return true;
}

bool SettingsGit::Clone(bool withBranch, std::string& error) {
    std::error_code ec;
    fs::remove_all(fs::path(work_) / "repository", ec);
    std::vector<std::string> arguments = {"clone", "--bare", "--quiet", "--no-local", "--depth=1", "--single-branch", "--no-tags", "--template="};
    if (withBranch) arguments.push_back("--branch=" + to_.branch);
    arguments.insert(arguments.end(), {"--", to_.address, "repository"});
    std::string out;
    return Git(arguments, {}, out, error);
}

// What an upload and a restore begin with: checks where it is, and finds the branch.
bool SettingsGit::Open(const SettingsRepository& to, Remote& remote, std::string& error) {
    deadline_ = std::chrono::steady_clock::now() + limit_;
    to_ = to;
    for (std::string* text : {&to_.address, &to_.folder}) std::replace(text->begin(), text->end(), '\\', '/');
    for (const std::string& problem : {RepositoryAddressProblem(to.address), RepositoryBranchProblem(to.branch), RepositoryFolderProblem(to.folder)})
        if (!problem.empty()) {
            error = problem;
            return false;
        }
    std::error_code ec;
    fs::remove_all(work_, ec);
    fs::create_directories(fs::path(work_) / "no-hooks", ec);
    if (ec) {
        error = "Couldn't make the folder " + WideToUtf8(work_) + ".";
        return false;
    }
    step_("Asking the repository for its branches...");
    if (!Look(remote, error)) return false;
    if (!to_.branch.empty()) {
        if (remote.empty || !remote.tip.empty()) return true;
        error = "The repository has no branch called " + to_.branch + ". Make it there first, or leave the branch empty for the default one.";
        return false;
    }
    if (remote.empty) {
        // Only cloning tells what an empty repository's first branch is to be called.
        std::string head;
        if (!Clone(false, error) || !Line({"symbolic-ref", "HEAD"}, {}, head, error)) return false;
        if (head.rfind("refs/heads/", 0) == 0) remote.defaultBranch = head.substr(11);
    }
    to_.branch = remote.defaultBranch;
    if (!to_.branch.empty() && RepositoryBranchProblem(to_.branch).empty()) return true;
    error = "The repository doesn't say which branch is its default. Enter the branch.";
    return false;
}

bool SettingsGit::Prepare(const SettingsRepository& to, const std::wstring& folder, std::string& error) {
    step_("Looking for secrets in the files...");
    files_.clear();
    std::string secrets;
    size_t count = 0;
    for (const SettingsUploadFile& f : SettingsUploadFiles()) {
        if (std::find(to.files.begin(), to.files.end(), f.name) == to.files.end()) continue;
        std::string bytes;
        if (!ReadBytes(fs::path(folder) / f.name, bytes)) {
            error = std::string("Couldn't read ") + f.name + ".";
            return false;
        }
        for (const std::string& where : FindSecretSettings(bytes))
            if (++count <= 10) secrets += std::string("\n- ") + f.name + ": " + where;
        files_.emplace_back(f.name, std::move(bytes));
    }
    if (files_.empty()) {
        error = "Choose at least one file.";
        return false;
    }
    if (count > 0) {
        if (count > 10) secrets += "\n- and " + std::to_string(count - 10) + " more";
        error = "Nothing was uploaded, as there seems to be a secret in:\n" + secrets +
                "\n\nPut it in the Secret Vault (Secret Vault... in the command palette), and \"vault:<name>\" in its place.";
        return false;
    }
    Remote remote;
    return Open(to, remote, error);
}

bool SettingsGit::Fetch(const SettingsRepository& from, RestoredSettings& got, std::string& error) {
    got = {};
    error.clear();
    Remote remote;
    if (!Open(from, remote, error)) return false;
    if (remote.empty) {
        error = "The repository is empty, so there is nothing to restore.";
        return false;
    }
    step_("Fetching the branch...");
    std::string tree, about;
    if (!Clone(true, error) || !Line({"rev-parse", "--verify", "refs/heads/" + to_.branch + "^{tree}"}, {}, tree, error) ||
        !Line({"rev-list", "--max-count=1", "--date=format-local:%Y-%m-%d %H:%M", "--format=%h%x09%cd", "refs/heads/" + to_.branch}, {}, about, error))
        return false;
    about = about.substr(about.find('\n') + 1);  // after "commit <id>"
    got.commit = about.substr(0, about.find('\t'));
    got.date = about.substr(got.commit.size() + (got.commit.size() < about.size()));

    std::vector<Entry> entries;
    const auto find = [&](const std::string& name) {
        return std::find_if(entries.begin(), entries.end(), [&](const Entry& e) { return e.name == name; });
    };
    if (!List(tree, entries, error)) return false;
    if (!to_.folder.empty())
        for (const std::string& part : Split(to_.folder, '/')) {
            const auto there = find(part);
            if (there == entries.end() || there->type != "tree") {
                error = there == entries.end() ? "The repository has no folder " + to_.folder + " on the branch " + to_.branch + "."
                                               : part + " in the repository is a link or something else that isn't a folder.";
                return false;
            }
            const std::string id = there->id;
            if (!List(id, entries, error)) return false;
        }
    for (const SettingsUploadFile& f : SettingsUploadFiles()) {
        if (!f.restored || std::find(from.files.begin(), from.files.end(), f.name) == from.files.end()) continue;
        const auto there = find(f.name);
        if (there == entries.end()) {
            got.missing.push_back(f.name);
            continue;
        }
        if (there->type != "blob" || there->mode == "120000") {
            error = std::string(f.name) + " in the repository is a link or something else that isn't a file.";
            return false;
        }
        std::string size, text;
        if (!Line({"cat-file", "-s", there->id}, {}, size, error)) return false;
        if (size.empty() || size.size() > 9 || size.find_first_not_of("0123456789") != std::string::npos || std::stoul(size) > kMostRestored) error = RestoredFileProblem(f.name, std::string(kMostRestored + 1, ' '));
        else if (!Git({"--git-dir=repository", "cat-file", "blob", there->id}, {}, text, error)) return false;
        else error = RestoredFileProblem(f.name, text);
        if (!error.empty()) return false;
        got.files.emplace_back(f.name, std::move(text));
    }
    if (!got.files.empty()) return true;
    error = "None of the ticked files is " + (to_.folder.empty() ? "at the top of the repository" : "in " + to_.folder + " in the repository") +
            ", branch " + to_.branch + ".";
    return false;
}

// Runs git in the clone, without the line end after what it prints.
bool SettingsGit::Line(std::vector<std::string> arguments, const std::string& input, std::string& output, std::string& error) {
    arguments.insert(arguments.begin(), "--git-dir=repository");
    if (!Git(arguments, input, output, error)) return false;
    while (!output.empty() && output.back() == '\n') output.pop_back();
    return true;
}

bool SettingsGit::List(const std::string& tree, std::vector<Entry>& entries, std::string& error) {
    entries.clear();
    std::string out;
    if (!Git({"--git-dir=repository", "ls-tree", "-z", tree}, {}, out, error)) return false;
    for (const std::string& line : Split(out, '\0')) {
        if (line.empty()) continue;
        const size_t a = line.find(' '), b = line.find(' ', a + 1), tab = line.find('\t');
        if (a == std::string::npos || b == std::string::npos || tab == std::string::npos || !(a < b && b < tab)) {
            error = "Couldn't read what is in the repository.";
            return false;
        }
        entries.push_back({line.substr(0, a), line.substr(a + 1, b - a - 1), line.substr(b + 1, tab - b - 1), line.substr(tab + 1)});
    }
    return true;
}

// Makes the tree that is `tree` (nothing: an empty one) with the files put in, `depth` folders down.
bool SettingsGit::PutFiles(const std::string& tree, size_t depth, std::string& newTree, std::string& error) {
    std::vector<Entry> entries;
    if (!tree.empty() && !List(tree, entries, error)) return false;
    const std::vector<std::string> folders = to_.folder.empty() ? std::vector<std::string>() : Split(to_.folder, '/');
    // Puts one name in, in the place of an ordinary file or folder at most: a link could lead anywhere.
    const auto put = [&](const std::string& name, bool isFolder, const std::function<bool(const std::string&, std::string&)>& make) {
        Entry* there = nullptr;
        for (Entry& e : entries) {
            if (e.name == name) there = &e;
            else if (SameName(e.name, name)) {
                error = "The repository has " + e.name + " already, which Windows takes for the same as " + name + ".";
                return false;
            }
        }
        if (there && (there->type != (isFolder ? "tree" : "blob") || there->mode == "120000")) {
            error = name + " in the repository is a link or something else that isn't " + (isFolder ? "a folder" : "a file") + ", so nothing was put there.";
            return false;
        }
        std::string id;
        if (!make(there ? there->id : std::string(), id)) return false;
        if (there) there->id = id;
        else entries.push_back({isFolder ? "040000" : "100644", isFolder ? "tree" : "blob", id, name});
        return true;
    };
    if (depth < folders.size()) {
        if (!put(folders[depth], true, [&](const std::string& old, std::string& id) { return PutFiles(old, depth + 1, id, error); })) return false;
    } else {
        for (size_t i = 0; i < files_.size(); ++i)
            if (!put(files_[i].first, false, [&](const std::string&, std::string& id) {
                    id = blobs_[i];
                    return true;
                }))
                return false;
    }
    std::string input;
    for (const Entry& e : entries) (input += e.mode + " " + e.type + " " + e.id + "\t" + e.name) += '\0';
    return Line({"mktree", "-z", "--missing"}, input, newTree, error);
}

bool SettingsGit::Upload(bool& changed, std::string& error) {
    deadline_ = std::chrono::steady_clock::now() + limit_;
    changed = false;
    const std::string branch = "refs/heads/" + to_.branch;
    const auto line = [&](const std::vector<std::string>& arguments, const std::string& input, std::string& out) {
        return Line(arguments, input, out, error);
    };
    for (int tries = 0;; ++tries) {
        step_("Fetching the branch...");
        Remote remote;
        if (!Look(remote, error)) return false;
        if (!remote.empty && remote.tip.empty()) {
            error = "The repository has no branch called " + to_.branch + " any more.";
            return false;
        }
        std::string base, tree, newTree, commit, out;
        if (!Clone(!remote.empty, error)) return false;
        if (!remote.empty && (!line({"rev-parse", "--verify", branch + "^{commit}"}, {}, base) ||
                              !line({"rev-parse", "--verify", base + "^{tree}"}, {}, tree)))
            return false;

        step_("Comparing the files...");
        blobs_.clear();
        for (const auto& [name, bytes] : files_) {
            if (!line({"hash-object", "-w", "--no-filters", "--stdin"}, bytes, out)) return false;
            blobs_.push_back(out);
        }
        if (!PutFiles(tree, 0, newTree, error)) return false;
        if (newTree == tree) return true;
        for (const char* who : {"GIT_AUTHOR_IDENT", "GIT_COMMITTER_IDENT"})
            if (!line({"var", who}, {}, out)) {
                if (!cancel_ && std::chrono::steady_clock::now() < deadline_)
                    error = "Git doesn't know who you are, which every commit says. Tell it once, in any terminal, then try again:\n\n"
                            "git config --global user.name \"Your Name\"\ngit config --global user.email you@example.com";
                return false;
            }
        std::vector<std::string> make = {"commit-tree", newTree, "-m", "Termi-nous settings"};
        if (!base.empty()) make.insert(make.end(), {"-p", base});
        if (!line(make, {}, commit)) return false;

        step_("Sending...");
        std::vector<std::string> push = {"push", "--quiet", "--no-verify", "--no-signed", "--no-follow-tags", "--recurse-submodules=no"};
        if (IsLocalAddress(to_.address)) {
            // The receiving end runs on this PC too then: without that repository's hooks and commands either.
            std::string hooks;  // as git's sh takes it within '...'
            for (char c : NoHooks(work_)) hooks += c == '\'' ? "'\\''" : std::string(1, c);
            push.push_back("--receive-pack=git -c 'core.hooksPath=" + hooks + "' -c core.fsmonitor=false -c receive.autogc=false "
                           "-c core.alternateRefsCommand=: -c receive.denyCurrentBranch=refuse receive-pack");
        }
        push.insert(push.end(), {"--", to_.address, commit + ":" + branch});  // no "+": never over what is there
        if (line(push, {}, out)) {
            changed = true;
            return true;
        }
        if (cancel_ || std::chrono::steady_clock::now() > deadline_) {
            error += " The files may have arrived all the same: look at the repository.";
            return false;
        }
        std::string whyNot = error;
        Remote now;
        if (!Look(now, error) || now.tip == (remote.empty ? std::string() : base)) {
            error = whyNot;
            return false;
        }
        if (tries > 0) {
            error = "The branch was changed by something else during the upload, twice, so nothing was uploaded. Try again.";
            return false;
        }
    }
}

#endif

}  // namespace tn
