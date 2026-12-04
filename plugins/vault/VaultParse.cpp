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

}  // namespace tn::vault
