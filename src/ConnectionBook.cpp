#include "ConnectionBook.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "Config.h"
#include "HostLookup.h"
#include "Utf.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace tn {

namespace {

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Defensive copy of a host/command object with any secret-like keys removed so books never leak credentials.
Json SanitizeBookEntry(const Json& entry) {
    if (entry.isArray()) {  // a host's entries for a plugin
        Json out = Json::MakeArray();
        for (size_t i = 0; i < entry.size(); ++i) out.push(SanitizeBookEntry(entry.at(i)));
        return out;
    }
    if (!entry.isObject()) return entry;
    Json out = Json::MakeObject();
    for (size_t i = 0; i < entry.objectSize(); ++i) {
        const std::string& k = entry.keyAt(i);
        if (IsSecretKeyName(k) || k == kFromBook) continue;
        out.set(k, SanitizeBookEntry(entry.valueAt(i)));  // hostLookup has the plugins' settings within
    }
    return out;
}

// The lists of hosts: "hostLookup", and those that the plugins had before it.
bool IsHostList(const std::string& key) { return key != "tunnels" && key != "serialPorts" && key != "commands"; }

std::string EntryIdentity(const std::string& sectionKey, const Json& entry) {
    if (!entry.isObject()) return {};
    std::string id = entry["name"].asString();
    if (id.empty() && sectionKey == "commands") id = entry["command"].asString();
    return LowerAscii(id);
}

bool ReadFileUtf8(const std::wstring& path, std::string& textOut, std::string& error) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) {
        error = "Couldn't open \"" + WideToUtf8(path) + "\".";
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    textOut = ss.str();
    if (textOut.size() >= 3 && static_cast<unsigned char>(textOut[0]) == 0xEF &&
        static_cast<unsigned char>(textOut[1]) == 0xBB && static_cast<unsigned char>(textOut[2]) == 0xBF) {
        textOut.erase(0, 3);
    }
    return true;
}

}  // namespace

bool IsSecretKeyName(const std::string& key) {
    const std::string k = LowerAscii(key);
    return k == "password" || k == "passphrase" || k == "secret" || k == "token" || k == "apikey" || k == "api_key";
}

const std::vector<std::string>& ConnectionBookKeys() {
    static const std::vector<std::string> kKeys = {
        "hosts", "tunnels", "rdpHosts", "vncHosts", "telnetHosts", "serialPorts", "ftpSites",
        "rconServers", "webConsoles", "hostLookup", "commands",
    };
    return kKeys;
}

std::vector<ConnectionBookRef> ParseConnectionBookRefs(const Json& value) {
    std::vector<ConnectionBookRef> out;
    if (!value.isArray()) return out;
    for (size_t i = 0; i < value.size(); ++i) {
        const Json& item = value.at(i);
        if (item.isString()) {
            const std::string p = item.asString();
            if (!p.empty()) out.push_back({p, false});
        } else if (item.isObject()) {
            const std::string p = item["path"].asString();
            if (!p.empty()) out.push_back({p, item["overwrite"].asBool(false)});
        }
    }
    return out;
}

Json BuildConnectionBook(const Json& settings, const std::string& bookName) {
    const Json settingsRoot = WithChanges(settings, HostsInOnePlace(settings));
    Json book = Json::MakeObject();
    book.set("format", "termi-nous-connection-book");
    book.set("version", 1);
    if (!bookName.empty()) book.set("name", bookName);
    for (const std::string& key : ConnectionBookKeys()) {
        const Json& arr = settingsRoot[key];
        if (!arr.isArray() || arr.size() == 0) continue;
        Json cleaned = Json::MakeArray();
        for (size_t i = 0; i < arr.size(); ++i) {
            if (!arr.at(i).isObject()) continue;
            cleaned.push(SanitizeBookEntry(arr.at(i)));
        }
        if (cleaned.size() > 0) book.set(key, std::move(cleaned));
    }
    return book;
}

bool ValidateConnectionBook(const Json& book, std::string& error) {
    error.clear();
    if (!book.isObject()) {
        error = "A connection book must be a JSON object.";
        return false;
    }
    if (book.has("format") && book["format"].asString() != "termi-nous-connection-book") {
        error = "Unrecognized connection book format: " + book["format"].asString();
        return false;
    }
    bool anyKnown = false;
    for (const std::string& key : ConnectionBookKeys()) {
        if (!book.has(key)) continue;
        anyKnown = true;
        const Json& arr = book[key];
        if (!arr.isArray()) {
            error = "\"" + key + "\" in the connection book must be a JSON array.";
            return false;
        }
        for (size_t i = 0; i < arr.size(); ++i) {
            if (!arr.at(i).isObject() || EntryIdentity(key, arr.at(i)).empty()) {
                error = "Entry " + std::to_string(i + 1) + " in \"" + key + "\" must be an object with a \"name\".";
                return false;
            }
        }
    }
    if (!anyKnown) {
        error = "The connection book has no recognized host or command lists.";
        return false;
    }
    return true;
}

std::vector<std::pair<std::string, Json>> MergeConnectionBook(const Json& currentSettings, const Json& book,
                                                              bool overwrite, ConnectionBookSummary& summary) {
    std::vector<std::pair<std::string, Json>> changes;
    if (!book.isObject()) return changes;

    Json hosts = Json::MakeObject();
    for (const std::string& key : ConnectionBookKeys())
        if (IsHostList(key) && book[key].isArray()) hosts.set(key, SanitizeBookEntry(book[key]));
    HostsMerged counts;
    changes = MergeHosts(currentSettings, hosts, overwrite, counts);
    summary.added += counts.added;
    summary.updated += counts.updated;
    summary.skipped += counts.skipped;

    for (const std::string& key : ConnectionBookKeys()) {
        if (IsHostList(key) || !book.has(key) || !book[key].isArray()) continue;
        const Json& incoming = book[key];
        Json merged = Json::MakeArray();
        const Json& existing = currentSettings[key];
        if (existing.isArray()) {
            for (size_t i = 0; i < existing.size(); ++i) merged.push(existing.at(i));
        }

        bool sectionChanged = false;
        for (size_t i = 0; i < incoming.size(); ++i) {
            Json item = SanitizeBookEntry(incoming.at(i));
            const std::string id = EntryIdentity(key, item);
            if (id.empty()) continue;

            size_t matchIndex = merged.size();
            for (size_t j = 0; j < merged.size(); ++j) {
                if (EntryIdentity(key, merged.at(j)) == id) {
                    matchIndex = j;
                    break;
                }
            }

            // The same as here, also if the user has agreed to run it since.
            const bool same = matchIndex < merged.size() && SanitizeBookEntry(merged.at(matchIndex)).Dump(0) == item.Dump(0);
            if (key == "commands") item.set(kFromBook, true);
            if (matchIndex == merged.size()) {
                merged.push(item);
                ++summary.added;
                sectionChanged = true;
            } else if (overwrite) {
                if (!same) {
                    // Rebuild array with the updated entry in place so order is preserved.
                    Json next = Json::MakeArray();
                    for (size_t j = 0; j < merged.size(); ++j) next.push(j == matchIndex ? item : merged.at(j));
                    merged = std::move(next);
                    ++summary.updated;
                    sectionChanged = true;
                } else {
                    ++summary.skipped;
                }
            } else {
                ++summary.skipped;
            }
        }

        if (sectionChanged) changes.emplace_back(key, std::move(merged));
    }
    return changes;
}

std::wstring ResolveConnectionBookPath(const std::string& path) {
    std::wstring w = Utf8ToWide(path);
#ifdef _WIN32
    if (!w.empty() && w.find(L'%') != std::wstring::npos) {
        wchar_t buf[MAX_PATH * 4];
        const DWORD n = ExpandEnvironmentStringsW(w.c_str(), buf, static_cast<DWORD>(std::size(buf)));
        if (n > 0 && n <= std::size(buf)) w.assign(buf);
    }
#endif
    return w;
}

#ifdef _WIN32
namespace {

bool ReadCurrentSettingsJson(Json& rootOut, std::string& error) {
    std::string text;
    if (!ReadFileUtf8(SettingsPath(), text, error)) {
        rootOut = Json::MakeObject();
        error.clear();
        return true;
    }
    if (!Json::Parse(text, rootOut, &error) || !rootOut.isObject()) {
        if (error.empty()) error = "settings.json isn't a JSON object.";
        return false;
    }
    return true;
}

}  // namespace

bool ExportConnectionBookFile(const std::wstring& filePath, const std::string& bookName, size_t& itemCount,
                              std::string& error) {
    itemCount = 0;
    Json root;
    if (!ReadCurrentSettingsJson(root, error)) return false;
    const Json book = BuildConnectionBook(root, bookName);
    for (const std::string& key : ConnectionBookKeys()) {
        if (book.has(key) && book[key].isArray()) itemCount += book[key].size();
    }
    std::error_code ec;
    const std::filesystem::path p(filePath);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "Couldn't write \"" + WideToUtf8(filePath) + "\".";
        return false;
    }
    const std::string text = book.Dump(2) + "\n";
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out.good()) {
        error = "Couldn't finish writing the connection book.";
        return false;
    }
    return true;
}

bool ImportConnectionBookFile(const std::wstring& filePath, bool overwrite, ConnectionBookSummary& summary,
                              std::string& error) {
    std::string bookText;
    if (!ReadFileUtf8(filePath, bookText, error)) return false;
    Json book;
    if (!Json::Parse(bookText, book, &error)) {
        error = "Couldn't parse connection book: " + error;
        return false;
    }
    if (!ValidateConnectionBook(book, error)) return false;

    Json current;
    if (!ReadCurrentSettingsJson(current, error)) return false;
    const auto changes = MergeConnectionBook(current, book, overwrite, summary);
    if (changes.empty()) return true;
    return UpdateSettingsFile(changes, &error);
}

bool SyncConnectionBookFiles(const std::vector<ConnectionBookRef>& books, ConnectionBookSummary& total,
                             std::vector<std::string>& warnings) {
    total = {};
    if (books.empty()) return true;
    std::string err;
    Json working;
    if (!ReadCurrentSettingsJson(working, err)) {
        warnings.push_back("Connection book sync: " + err);
        return false;
    }

    std::vector<std::pair<std::string, Json>> finalChanges;
    for (const ConnectionBookRef& ref : books) {
        const std::wstring resolved = ResolveConnectionBookPath(ref.path);
        std::string bookText, readErr;
        if (!ReadFileUtf8(resolved, bookText, readErr)) {
            warnings.push_back("Connection book not found: " + ref.path);
            continue;
        }
        Json book;
        std::string parseErr;
        if (!Json::Parse(bookText, book, &parseErr) || !ValidateConnectionBook(book, parseErr)) {
            warnings.push_back("Connection book \"" + ref.path + "\": " + parseErr);
            continue;
        }
        const auto stepChanges = MergeConnectionBook(working, book, ref.overwrite, total);
        for (const auto& [k, v] : stepChanges) {
            working.set(k, v);
            bool replaced = false;
            for (auto& existing : finalChanges) {
                if (existing.first == k) {
                    existing.second = v;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) finalChanges.emplace_back(k, v);
        }
    }

    if (finalChanges.empty()) return true;
    if (!UpdateSettingsFile(finalChanges, &err)) {
        warnings.push_back("Couldn't save synced connection books: " + err);
        return false;
    }
    return true;
}
#endif

}  // namespace tn
