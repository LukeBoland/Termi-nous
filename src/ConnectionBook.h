// Shared, version-controlled connection books: export, import and sync SSH/RDP/VNC/Telnet/Serial/FTP host inventories
// and quick command snippets across a team as clean JSONC files without secrets.
#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "Json.h"

namespace tn {

struct ConnectionBookRef {
    std::string path;
    bool overwrite = false;  // when true, book entries update existing local entries of the same name
};

struct ConnectionBookSummary {
    size_t added = 0;
    size_t updated = 0;
    size_t skipped = 0;
    bool changed() const { return added > 0 || updated > 0; }
};

// All top-level settings.json array keys carried by a connection book.
const std::vector<std::string>& ConnectionBookKeys();

// Parses settings.json's "connectionBooks" array (strings or {"path": "...", "overwrite": true}).
std::vector<ConnectionBookRef> ParseConnectionBookRefs(const Json& value);

// Whether a setting of this name holds a secret, such as "password" or "api_key".
bool IsSecretKeyName(const std::string& key);

// Set on a command that came with a book, until the user agrees to run it.
inline constexpr char kFromBook[] = "fromBook";

// Builds a shareable connection book JSON object from a settings.json root (strips any secret-like fields).
Json BuildConnectionBook(const Json& settingsRoot, const std::string& bookName = {});

// Validates a parsed connection book JSON object. Returns false with a reason if malformed.
bool ValidateConnectionBook(const Json& book, std::string& error);

// Merges `book` into `currentSettings`, returning only the top-level (key, array) pairs that changed.
// Idempotent: identical existing entries are neither re-added nor counted as updated.
std::vector<std::pair<std::string, Json>> MergeConnectionBook(const Json& currentSettings, const Json& book,
                                                              bool overwrite, ConnectionBookSummary& summary);

// Expands %ENV% variables in a book path (Windows) and resolves it to a wide path.
std::wstring ResolveConnectionBookPath(const std::string& path);

#ifdef _WIN32
// Exports the current settings.json connection inventories to `filePath`.
bool ExportConnectionBookFile(const std::wstring& filePath, const std::string& bookName, size_t& itemCount,
                              std::string& error);

// Imports a single connection book file into settings.json.
bool ImportConnectionBookFile(const std::wstring& filePath, bool overwrite, ConnectionBookSummary& summary,
                              std::string& error);

// Syncs all configured `books` into settings.json, collecting any warnings for missing/invalid files.
bool SyncConnectionBookFiles(const std::vector<ConnectionBookRef>& books, ConnectionBookSummary& total,
                             std::vector<std::string>& warnings);
#endif

}  // namespace tn
