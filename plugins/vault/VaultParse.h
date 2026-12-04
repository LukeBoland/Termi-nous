// The Password Managers plugin's workings that don't need Windows: reading what the password managers' command-line
// tools list, and finding entries. Nothing here ever holds a password.
#pragma once

#include <string>
#include <vector>

namespace tn::vault {

struct Entry {
    std::string source;  // "credman", "1password", "bitwarden"
    std::string id;      // what the source finds it by
    std::string title, user;
    bool operator==(const Entry&) const = default;
};

// `op item list --categories Login --format json`.
std::vector<Entry> ParseOnePasswordList(const std::string& json);
// `bw list items`: logins only. Their passwords are in what it prints, and are left there.
std::vector<Entry> ParseBitwardenList(const std::string& json);
// `bw status`: "unauthenticated", "locked" or "unlocked", or "" if it can't be read.
std::string BitwardenStatus(const std::string& json);

// The entries whose title or user name hold each word of `query`, whatever their case.
std::vector<Entry> FilterEntries(const std::vector<Entry>& entries, const std::string& query);

// What a tool printed, without the line ending after it.
void TrimLineEnd(std::string& s);

// Overwrites a string's characters before it is let go, so that a secret doesn't linger in freed memory.
void Wipe(std::string& s);

}  // namespace tn::vault
