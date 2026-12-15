// The Password Managers plugin's workings that don't need Windows: reading what the password managers' command-line
// tools list, and finding entries. Nothing here ever holds a password.
#pragma once

#include <string>
#include <vector>

namespace tn::vault {

struct Entry {
    std::string source;  // "credman", "1password", "bitwarden", "keepass", "dashlane", "keeper"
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
// `keeper list -l --format json`: Keeper Commander logins and credential records (both v2 and v3 schemas).
std::vector<Entry> ParseKeeperList(const std::string& json);
// Extracts the password field from `keeper get --format json -- <uid>` (v2 top-level "password" or v3 "fields"/"custom").
bool ParseKeeperPassword(const std::string& json, std::string& passwordOut);
// Keeper record UID: 1..64 URL-safe Base64 characters [A-Za-z0-9_-].
bool IsKeeperUid(const std::string& uid);
// Keeper Commander command arguments, prepending `--config <path>` when configured.
std::string KeeperArguments(const std::string& command, const std::string& configPath = {});
// Saving to Keeper: Commander is run in batch mode (KeeperArguments("--batch-mode", ...)) and given this line on its
// input, so the password never goes on its command line, where other programs could read it. Values are quoted for
// Commander's own splitting of a line (as a POSIX shell's).
std::string KeeperRecordAddLine(const std::string& title, const std::string& user, const std::string& password);

// How a KeePass database is opened, besides its master password: a key file, a YubiKey's challenge-response slot
// ("2", or "2:12345678" for the key with that serial number), and whether it has no password at all.
struct KeePassOptions {
    std::string keyFile, yubikey;
    bool noPassword = false;
    bool operator==(const KeePassOptions&) const = default;
};

// A YubiKey slot as keepassxc-cli's -y takes it: 1 or 2, then optionally a colon and the key's serial number.
bool IsYubiKeySlot(const std::string& slot);

// keepassxc-cli's command line after the program: the command (with its own options), quiet (no password prompt
// printed), the key file, the YubiKey slot (left out unless IsYubiKeySlot), --no-password, then the database.
std::string KeePassArguments(const std::string& command, const std::string& database, const KeePassOptions& options);

// A command-line argument as Windows programs read it back: in quotes when it has a space or quote, with quotes and the
// backslashes before them escaped.
std::string QuoteArgument(const std::string& arg);

// The entries whose title or user name hold each word of `query`, whatever their case.
std::vector<Entry> FilterEntries(const std::vector<Entry>& entries, const std::string& query);

// An entry as a host's saved password names it ("passwordFrom"): "op:<id>", "bw:<id>", "dashlane:<id>",
// "keeper:<uid>" or "keepass:<database>|<entry path>". Empty for one that can't be named so (Credential Manager's,
// which are "cred:" and listed by Termi-nous itself).
std::string SecretRef(const Entry& e);
// Back: the entry's source, id and (for KeePass) database. False if it isn't such a reference.
bool EntryFromRef(const std::string& ref, Entry& e);

// What a tool printed, without the line ending after it.
void TrimLineEnd(std::string& s);

// Overwrites a string's characters before it is let go, so that a secret doesn't linger in freed memory.
void Wipe(std::string& s);

// Helpers for creating new login items in external password managers (secrets passed via stdin JSON whenever possible).
std::string BuildOnePasswordCreateJson(const std::string& title, const std::string& username, const std::string& password);
std::string BuildBitwardenCreateJson(const std::string& title, const std::string& username, const std::string& password);
// Extracts the "id" field from JSON returned by `op item create --format json` or `bw create item`.
std::string ParseCreatedItemId(const std::string& jsonText);
// Extracts a created record UID from `keeper record-add` stdout.
std::string ParseKeeperCreatedUid(const std::string& output);
// Cleans a KeePassXC entry title/path; returns empty string if unsafe/empty.
std::string SanitizeKeePassEntryPath(const std::string& title);

}  // namespace tn::vault
