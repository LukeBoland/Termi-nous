#include "VaultParse.h"

#include <algorithm>
#include <cctype>
#include <sstream>

#include "Json.h"

namespace tn::vault {

namespace {

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return s;
}

}  // namespace

std::vector<Entry> ParseOnePasswordList(const std::string& json) {
    std::vector<Entry> out;
    Json root;
    if (!Json::Parse(json, root) || !root.isArray()) return out;
    for (size_t i = 0; i < root.size(); ++i) {
        const Json& item = root.at(i);
        const std::string id = item["id"].asString();
        if (id.empty()) continue;
        std::string title = item["title"].asString();
        const std::string vault = item["vault"]["name"].asString();
        if (!vault.empty()) title += " (" + vault + ")";
        // For a login, 1Password puts its user name here.
        out.push_back({"1password", id, title, item["additional_information"].asString()});
    }
    return out;
}

std::vector<Entry> ParseBitwardenList(const std::string& json) {
    std::vector<Entry> out;
    Json root;
    if (!Json::Parse(json, root) || !root.isArray()) return out;
    for (size_t i = 0; i < root.size(); ++i) {
        const Json& item = root.at(i);
        if (item["type"].asInt(0) != 1 || !item["login"].isObject()) continue;  // 1: a login
        const std::string id = item["id"].asString();
        if (id.empty()) continue;
        out.push_back({"bitwarden", id, item["name"].asString(), item["login"]["username"].asString()});
    }
    return out;
}

namespace {

// One CSV record (RFC 4180: quoted fields may hold commas, quotes doubled, and line breaks) from `pos`, which is moved
// past it. False at the end.
bool CsvRecord(const std::string& csv, size_t& pos, std::vector<std::string>& fields) {
    fields.clear();
    if (pos >= csv.size()) return false;
    std::string field;
    bool quoted = false;
    while (pos < csv.size()) {
        const char c = csv[pos++];
        if (quoted) {
            if (c == '"') {
                if (pos < csv.size() && csv[pos] == '"') {
                    field.push_back('"');
                    ++pos;
                } else {
                    quoted = false;
                }
            } else {
                field.push_back(c);
            }
        } else if (c == '"') {
            quoted = true;
        } else if (c == ',') {
            fields.push_back(field);
            Wipe(field);
        } else if (c == '\r' || c == '\n') {
            if (c == '\r' && pos < csv.size() && csv[pos] == '\n') ++pos;
            break;
        } else {
            field.push_back(c);
        }
    }
    fields.push_back(field);
    Wipe(field);
    return true;
}

void WipeAll(std::vector<std::string>& fields) {
    for (std::string& f : fields) Wipe(f);
    fields.clear();
}

}  // namespace

std::vector<Entry> ParseKeePassCsv(const std::string& csv, const std::string& database) {
    std::vector<Entry> out;
    size_t pos = 0;
    std::vector<std::string> fields;
    if (!CsvRecord(csv, pos, fields)) return out;
    int group = -1, title = -1, user = -1;
    for (size_t i = 0; i < fields.size(); ++i) {
        const std::string name = Lower(fields[i]);
        if (name == "group") group = static_cast<int>(i);
        else if (name == "title") title = static_cast<int>(i);
        else if (name == "username") user = static_cast<int>(i);
    }
    if (group < 0 || title < 0) return out;
    const size_t need = static_cast<size_t>(std::max({group, title, user})) + 1;
    while (CsvRecord(csv, pos, fields)) {
        if (fields.size() >= need && !fields[static_cast<size_t>(title)].empty()) {
            // The group's path starts with the root group's name, which `show` doesn't take.
            std::string path = fields[static_cast<size_t>(group)];
            const size_t slash = path.find('/');
            path = slash == std::string::npos ? std::string() : path.substr(slash + 1);
            const bool binned = path == "Recycle Bin" || path.rfind("Recycle Bin/", 0) == 0;
            if (!binned) {
                const std::string id = (path.empty() ? "" : path + "/") + fields[static_cast<size_t>(title)];
                out.push_back({"keepass", id, id, user >= 0 ? fields[static_cast<size_t>(user)] : "", database});
            }
        }
        WipeAll(fields);
    }
    return out;
}

std::vector<Entry> ParseDashlaneList(const std::string& json) {
    std::vector<Entry> out;
    Json root;
    if (!Json::Parse(json, root) || !root.isArray()) return out;
    for (size_t i = 0; i < root.size(); ++i) {
        const Json& item = root.at(i);
        const std::string id = item["id"].asString();
        if (id.empty()) continue;
        std::string title = item["title"].asString();
        if (title.empty()) title = item["url"].asString();
        std::string user = item["login"].asString();
        if (user.empty()) user = item["email"].asString();
        out.push_back({"dashlane", id, title, user});
    }
    return out;
}

bool IsKeeperUid(const std::string& uid) {
    if (uid.empty() || uid.size() > 64) return false;
    for (unsigned char c : uid) {
        if (!std::isalnum(c) && c != '_' && c != '-') return false;
    }
    return true;
}

namespace {

// Quoted as a POSIX shell (and Python's shlex, which Commander splits a line with) takes it: in single quotes, a
// single quote itself closed, given in double quotes, and opened again.
std::string ShellQuote(const std::string& s) {
    std::string out = "'";
    for (const char c : s) {
        if (c == '\'') out += "'\"'\"'";
        else out += c;
    }
    return out + "'";
}

}  // namespace

std::string KeeperRecordAddLine(const std::string& title, const std::string& user, const std::string& password) {
    std::string line = "record-add --record-type=login --title=" + ShellQuote(title);
    if (!user.empty()) line += " " + ShellQuote("login=" + user);
    line += " " + ShellQuote("password=" + password) + "\n";
    return line;
}

std::string KeeperArguments(const std::string& command, const std::string& configPath) {
    if (configPath.empty()) return command;
    return "--config " + QuoteArgument(configPath) + " " + command;
}

namespace {

bool IsKeeperCredentialType(const std::string& type) {
    const std::string t = Lower(type);
    return t.empty() || t == "login" || t == "general" || t == "servercredentials" || t == "databasecredentials" ||
           t == "sshkeys" || t == "pamuser" || t == "pammachine" || t == "pamdatabase" || t == "pamdirectory";
}

bool ExtractKeeperFieldPassword(const Json& arr, std::string& out) {
    if (!arr.isArray()) return false;
    for (size_t i = 0; i < arr.size(); ++i) {
        const Json& f = arr.at(i);
        if (!f.isObject()) continue;
        const std::string type = Lower(f["type"].asString());
        if (type != "password" && type != "secret") continue;
        const Json& val = f["value"];
        if (val.isString() && !val.asString().empty()) {
            out = val.asString();
            return true;
        }
        if (val.isArray() && val.size() > 0 && val.at(0).isString() && !val.at(0).asString().empty()) {
            out = val.at(0).asString();
            return true;
        }
    }
    return false;
}

}  // namespace

std::vector<Entry> ParseKeeperList(const std::string& json) {
    std::vector<Entry> out;
    Json root;
    if (!Json::Parse(json, root) || !root.isArray()) return out;
    for (size_t i = 0; i < root.size(); ++i) {
        const Json& item = root.at(i);
        if (!item.isObject()) continue;
        std::string uid = item["record_uid"].asString();
        if (uid.empty()) uid = item["uid"].asString();
        if (!IsKeeperUid(uid)) continue;
        if (!IsKeeperCredentialType(item["type"].asString())) continue;
        std::string title = item["title"].asString();
        if (title.empty()) title = uid;
        std::string user = item["login"].asString();
        if (user.empty()) user = item["description"].asString();
        out.push_back({"keeper", uid, title, user});
    }
    return out;
}

bool ParseKeeperPassword(const std::string& json, std::string& passwordOut) {
    Wipe(passwordOut);
    Json root;
    if (!Json::Parse(json, root) || !root.isObject()) return false;
    if (root["password"].isString() && !root["password"].asString().empty()) {
        passwordOut = root["password"].asString();
        return true;
    }
    if (ExtractKeeperFieldPassword(root["fields"], passwordOut)) return true;
    if (ExtractKeeperFieldPassword(root["custom"], passwordOut)) return true;
    return false;
}

std::string QuoteArgument(const std::string& arg) {
    if (!arg.empty() && arg.find_first_of(" \t\"") == std::string::npos) return arg;
    std::string out = "\"";
    size_t backslashes = 0;
    for (const char c : arg) {
        if (c == '\\') {
            ++backslashes;
            continue;
        }
        out.append(c == '"' ? backslashes * 2 + 1 : backslashes, '\\');
        backslashes = 0;
        out.push_back(c);
    }
    out.append(backslashes * 2, '\\');
    return out + "\"";
}

bool IsYubiKeySlot(const std::string& slot) {
    if (slot.empty() || (slot[0] != '1' && slot[0] != '2')) return false;
    if (slot.size() == 1) return true;
    if (slot[1] != ':' || slot.size() == 2 || slot.size() > 14) return false;
    return std::all_of(slot.begin() + 2, slot.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::string KeePassArguments(const std::string& command, const std::string& database, const KeePassOptions& options) {
    std::string args = command + " -q";
    if (!options.keyFile.empty()) args += " -k " + QuoteArgument(options.keyFile);
    if (IsYubiKeySlot(options.yubikey)) args += " -y " + options.yubikey;
    if (options.noPassword) args += " --no-password";
    return args + " " + QuoteArgument(database);
}

std::string BitwardenStatus(const std::string& json) {
    Json root;
    if (!Json::Parse(json, root) || !root.isObject()) return {};
    return root["status"].asString();
}

std::vector<Entry> FilterEntries(const std::vector<Entry>& entries, const std::string& query) {
    std::vector<std::string> words;
    std::istringstream in(Lower(query));
    for (std::string w; in >> w;) words.push_back(w);
    std::vector<Entry> out;
    for (const Entry& e : entries) {
        const std::string text = Lower(e.title + " " + e.user);
        if (std::all_of(words.begin(), words.end(), [&](const std::string& w) { return text.find(w) != std::string::npos; }))
            out.push_back(e);
    }
    return out;
}

std::string SecretRef(const Entry& e) {
    if (e.id.empty()) return {};
    if (e.source == "1password") return "op:" + e.id;
    if (e.source == "bitwarden") return "bw:" + e.id;
    if (e.source == "dashlane") return "dashlane:" + e.id;
    if (e.source == "keeper") return "keeper:" + e.id;
    if (e.source == "keepass" && !e.where.empty() && e.where.find('|') == std::string::npos) return "keepass:" + e.where + "|" + e.id;
    return {};
}

bool EntryFromRef(const std::string& ref, Entry& e) {
    static const std::pair<const char*, const char*> kinds[] = {
        {"op:", "1password"}, {"bw:", "bitwarden"}, {"dashlane:", "dashlane"}, {"keeper:", "keeper"}, {"keepass:", "keepass"}};
    for (const auto& [prefix, source] : kinds) {
        const std::string p = prefix;
        if (ref.rfind(p, 0) != 0) continue;
        std::string id = ref.substr(p.size()), where;
        if (std::any_of(id.begin(), id.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; }))
            return false;
        if (p == "keepass:") {
            const size_t bar = id.find('|');
            if (bar == std::string::npos || bar == 0 || bar + 1 == id.size()) return false;
            where = id.substr(0, bar);
            id = id.substr(bar + 1);
        }
        // Never taken by a tool as an option of its own.
        if (id.empty() || id[0] == '-' || (p == "keeper:" && !IsKeeperUid(id))) return false;
        e = Entry{source, id, id, "", where};
        return true;
    }
    return false;
}

void TrimLineEnd(std::string& s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) {
        s.back() = '\0';
        s.pop_back();
    }
}

void Wipe(std::string& s) {
    volatile char* p = s.data();
    for (size_t i = 0; i < s.size(); ++i) p[i] = 0;
    s.clear();
}

std::string BuildOnePasswordCreateJson(const std::string& title, const std::string& username, const std::string& password) {
    Json root = Json::MakeObject();
    root.set("title", title);
    root.set("category", "LOGIN");
    Json fields = Json::MakeArray();
    if (!username.empty()) {
        Json u = Json::MakeObject();
        u.set("id", "username");
        u.set("type", "STRING");
        u.set("purpose", "USERNAME");
        u.set("label", "username");
        u.set("value", username);
        fields.push(std::move(u));
    }
    Json p = Json::MakeObject();
    p.set("id", "password");
    p.set("type", "CONCEALED");
    p.set("purpose", "PASSWORD");
    p.set("label", "password");
    p.set("value", password);
    fields.push(std::move(p));
    root.set("fields", std::move(fields));
    return root.Dump(0);
}

std::string BuildBitwardenCreateJson(const std::string& title, const std::string& username, const std::string& password) {
    Json root = Json::MakeObject();
    root.set("type", 1);
    root.set("name", title);
    Json login = Json::MakeObject();
    login.set("username", username);
    login.set("password", password);
    root.set("login", std::move(login));
    return root.Dump(0);
}

std::string ParseCreatedItemId(const std::string& jsonText) {
    Json root;
    if (!Json::Parse(jsonText, root) || !root.isObject()) return {};
    const std::string id = root["id"].asString();
    if (id.empty() || id[0] == '-') return {};
    for (unsigned char c : id) {
        if (c < 0x20 || c == 0x7F) return {};
    }
    return id;
}

std::string ParseKeeperCreatedUid(const std::string& output) {
    Json root;
    if (Json::Parse(output, root) && root.isObject()) {
        const std::string uid = root["record_uid"].asString();
        if (IsKeeperUid(uid)) return uid;
    }
    std::istringstream in(output);
    std::string line, candidate;
    while (std::getline(in, line)) {
        TrimLineEnd(line);
        std::istringstream words(line);
        std::string tok;
        while (words >> tok) {
            if (tok.size() >= 16 && IsKeeperUid(tok)) candidate = tok;
        }
    }
    return candidate;
}

std::string SanitizeKeePassEntryPath(const std::string& title) {
    std::string s = title;
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '/')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '/')) s.pop_back();
    if (s.empty() || s.size() > 256 || s.front() == '-') return {};
    if (s.find('|') != std::string::npos || s.find("..") != std::string::npos) return {};
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F) return {};
    }
    return s;
}

}  // namespace tn::vault
