// The Password Managers plugin's workings that don't need Windows: reading what the password managers' command-line
// tools list, and finding entries. Nothing here ever holds a password.
#pragma once

#include <string>
#include <vector>

namespace tn::vault {

struct Entry {
    std::string source;  // "credman", "1password", "bitwarden", "keepass", "dashlane"
    std::string id;      // what the source finds it by
    std::string title, user;
    std::string where;   // for KeePassXC, the database it is in
    bool operator==(const Entry&) const = default;
};

// `op item list --categories Login --format json`.
std::vector<Entry> ParseOnePasswordList(const std::string& json);
// `bw list items`: logins only. Their passwords are in what it prints, and are left there.
std::vector<Entry> ParseBitwardenList(const std::string& json);
// `bw status`: "unauthenticated", "locked" or "unlocked", or "" if it can't be read.
std::string BitwardenStatus(const std::string& json);

// `keepassxc-cli export --format csv`: each entry's group, title and user name, from the columns its first row names.
// The id is the entry's path in the database without the root group's name ("Work/Router"), as `show` takes it, and
// the title is the same. Entries in the recycle bin are left out. The passwords it holds are left there, and each
// field read is wiped once used.
std::vector<Entry> ParseKeePassCsv(const std::string& csv, const std::string& database);
// `dcli password --output json`: Dashlane's logins. Their passwords are in what it prints, and are left there.
std::vector<Entry> ParseDashlaneList(const std::string& json);

// A command-line argument as Windows programs read it back: in quotes when it has a space or quote, with quotes and the
// backslashes before them escaped.
std::string QuoteArgument(const std::string& arg);

// The entries whose title or user name hold each word of `query`, whatever their case.
std::vector<Entry> FilterEntries(const std::vector<Entry>& entries, const std::string& query);

// What a tool printed, without the line ending after it.
void TrimLineEnd(std::string& s);

// Overwrites a string's characters before it is let go, so that a secret doesn't linger in freed memory.
void Wipe(std::string& s);

}  // namespace tn::vault
