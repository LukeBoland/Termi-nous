// File search built into Termi-nous: Windows Search (SystemIndex), supplemented with a bounded breadth-first scan of
// the active session's folder. A plugin with SearchFiles (such as Everything Search) answers instead when it can.
#pragma once

#include <atomic>
#include <string>
#include <vector>

namespace tn::filesearch {

struct Hit {
    std::wstring name, folder;
    bool isFolder = false;
    std::wstring full() const { return folder.empty() ? name : folder + (folder.back() == L'\\' ? L"" : L"\\") + name; }
};


struct ParsedQuery {
    std::vector<std::wstring> terms;       // lowercased substrings, path fragments or * / ? patterns
    std::vector<std::wstring> extensions;  // lowercased extensions without leading '.', from ext:a;b
    bool foldersOnly = false;
    bool filesOnly = false;

    bool empty() const { return terms.empty() && extensions.empty() && !foldersOnly && !filesOnly; }
};

enum class FallbackSource { None, WindowsSearch, FolderScan, Both };

// Parses a search box query, supporting simple Everything-style tokens: multiple words, "quoted phrases",
// * and ? wildcards, ext:cpp;h, folder: and file:.
ParsedQuery ParseQuery(const std::wstring& query);

// Case-insensitive wildcard matching supporting * and ?.
bool WildcardMatch(const std::wstring& text, const std::wstring& pattern);

// Whether an entry matches a parsed query.
bool MatchesQuery(const ParsedQuery& q, const std::wstring& name, const std::wstring& folder, bool isFolder);

// Builds a Windows Search SQL query against SystemIndex (SCOPE='file:') for `q`. Empty when `q` is empty.
std::wstring BuildWindowsSearchSql(const ParsedQuery& q, unsigned maxResults);

// Turns a session's workingDirectory into a Windows folder path when possible (passes C:\... and \\... through,
// translates /mnt/c/... to C:\..., returns empty for other POSIX paths).
std::wstring LocalFolderFromCwd(const std::string& cwd);

// Queries the Windows Search index via OLE DB (Search.CollatorDSO). False with a reason if Windows Search cannot be
// queried on this machine.
bool WindowsSearch(const std::wstring& query, unsigned maxResults, std::vector<Hit>& out, std::wstring& error,
                   const std::atomic<bool>* cancel = nullptr);

// Breadth-first scan of `rootFolder` for entries matching `query`, skipping reparse points and bounded by entry count
// and elapsed time so large trees stay responsive.
bool DirectoryScanSearch(const std::wstring& query, const std::wstring& rootFolder, unsigned maxResults,
                         std::vector<Hit>& out, const std::atomic<bool>* cancel = nullptr,
                         unsigned maxEntries = 25000, unsigned maxMs = 1500);

// Runs Windows Search and supplements with DirectoryScanSearch (on `rootFolder`, or %USERPROFILE% if Windows Search
// failed and `rootFolder` is empty), deduplicating paths case-insensitively.
bool FallbackSearch(const std::wstring& query, const std::wstring& rootFolder, unsigned maxResults,
                    std::vector<Hit>& out, FallbackSource& source, std::wstring& error,
                    const std::atomic<bool>* cancel = nullptr);

}  // namespace tn::filesearch
