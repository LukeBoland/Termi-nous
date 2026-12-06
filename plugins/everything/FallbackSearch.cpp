#include "FallbackSearch.h"

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <deque>
#include <filesystem>
#include <unordered_set>

#include "Utf.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#define DBINITCONSTANTS
#include <initguid.h>
#include <oledb.h>
#include <oledberr.h>
#include <oleauto.h>
#endif

namespace tn::everything {

namespace {

std::wstring LowerW(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring NormalizeSlashes(std::wstring s) {
    for (wchar_t& c : s)
        if (c == L'/') c = L'\\';
    return s;
}

std::wstring TrimSlashesEnd(std::wstring s) {
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    return s;
}

bool Cancelled(const std::atomic<bool>* cancel) { return cancel && cancel->load(std::memory_order_relaxed); }

std::wstring ExtensionOf(const std::wstring& name) {
    const size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos || dot == 0 || dot + 1 >= name.size()) return {};
    return LowerW(name.substr(dot + 1));
}

// Escapes a literal string for a Windows Search SQL LIKE pattern (single quotes doubled, LIKE metacharacters bracketed).
std::wstring EscapeLikeLiteral(const std::wstring& text) {
    std::wstring out;
    out.reserve(text.size() + 8);
    for (wchar_t c : text) {
        if (c == L'\'') out += L"''";
        else if (c == L'%' || c == L'_' || c == L'[') {
            out.push_back(L'[');
            out.push_back(c);
            out.push_back(L']');
        } else {
            out.push_back(c);
        }
    }
    return out;
}

// Turns a user wildcard pattern (* and ?) into a Windows Search SQL LIKE pattern.
std::wstring WildcardToLike(const std::wstring& pattern) {
    std::wstring out;
    out.reserve(pattern.size() + 8);
    for (wchar_t c : pattern) {
        if (c == L'*') out.push_back(L'%');
        else if (c == L'?') out.push_back(L'_');
        else if (c == L'\'') out += L"''";
        else if (c == L'%' || c == L'_' || c == L'[') {
            out.push_back(L'[');
            out.push_back(c);
            out.push_back(L']');
        } else {
            out.push_back(c);
        }
    }
    return out;
}

// Extracts alphanumeric word tokens from a search term for Windows Search's indexed CONTAINS() predicate.
std::vector<std::wstring> IndexTokens(const std::wstring& term) {
    std::vector<std::wstring> tokens;
    std::wstring cur;
    for (wchar_t c : term) {
        if (std::iswalnum(c)) {
            cur.push_back(c);
        } else if (!cur.empty()) {
            tokens.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty()) tokens.push_back(std::move(cur));
    return tokens;
}

std::wstring SimpleStarExt(const std::wstring& term) {
    if (term.size() < 3 || term[0] != L'*' || term[1] != L'.') return {};
    const std::wstring ext = term.substr(2);
    for (wchar_t c : ext)
        if (!std::iswalnum(c)) return {};
    return ext;
}

std::wstring EscapeSqlLiteral(const std::wstring& text) {
    std::wstring out;
    out.reserve(text.size() + 4);
    for (wchar_t c : text) {
        if (c == L'\'') out += L"''";
        else out.push_back(c);
    }
    return out;
}

void AddExtensions(const std::wstring& list, std::vector<std::wstring>& out) {
    size_t i = 0;
    while (i < list.size()) {
        size_t semi = list.find(L';', i);
        if (semi == std::wstring::npos) semi = list.size();
        std::wstring ext = LowerW(list.substr(i, semi - i));
        while (!ext.empty() && ext.front() == L'.') ext.erase(0, 1);
        if (!ext.empty() && std::find(out.begin(), out.end(), ext) == out.end()) out.push_back(std::move(ext));
        i = semi + 1;
    }
}

void SplitPath(const std::wstring& full, std::wstring& folder, std::wstring& name) {
    std::wstring clean = NormalizeSlashes(full);
    while (clean.size() > 3 && clean.back() == L'\\') clean.pop_back();
    const size_t sep = clean.rfind(L'\\');
    if (sep == std::wstring::npos) {
        folder.clear();
        name = std::move(clean);
    } else if (sep == 2 && clean.size() >= 3 && clean[1] == L':') {
        folder = clean.substr(0, 3);
        name = clean.substr(3);
    } else {
        folder = clean.substr(0, sep);
        name = clean.substr(sep + 1);
    }
}

std::wstring UserProfileFolder() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH * 2);
    if (n > 0 && n < MAX_PATH * 2) return std::wstring(buf, n);
#endif
    return {};
}

}  // namespace

ParsedQuery ParseQuery(const std::wstring& query) {
    ParsedQuery q;
    size_t i = 0;
    const size_t n = query.size();
    while (i < n) {
        while (i < n && std::iswspace(query[i])) ++i;
        if (i >= n) break;
        std::wstring token;
        if (query[i] == L'"') {
            ++i;
            while (i < n && query[i] != L'"') token.push_back(query[i++]);
            if (i < n && query[i] == L'"') ++i;
            if (!token.empty()) q.terms.push_back(LowerW(std::move(token)));
            continue;
        }
        while (i < n && !std::iswspace(query[i])) {
            if (query[i] == L'"') {
                ++i;
                while (i < n && query[i] != L'"') token.push_back(query[i++]);
                if (i < n && query[i] == L'"') ++i;
            } else {
                token.push_back(query[i++]);
            }
        }
        const std::wstring lower = LowerW(token);
        if (lower.rfind(L"ext:", 0) == 0) {
            AddExtensions(lower.substr(4), q.extensions);
        } else if (lower.rfind(L"folder:", 0) == 0) {
            q.foldersOnly = true;
            if (lower.size() > 7) q.terms.push_back(lower.substr(7));
        } else if (lower.rfind(L"file:", 0) == 0) {
            q.filesOnly = true;
            if (lower.size() > 5) q.terms.push_back(lower.substr(5));
        } else if (!lower.empty()) {
            q.terms.push_back(lower);
        }
    }
    return q;
}

bool WildcardMatch(const std::wstring& text, const std::wstring& pattern) {
    size_t ti = 0, pi = 0;
    size_t star = std::wstring::npos, match = 0;
    while (ti < text.size()) {
        if (pi < pattern.size() && (pattern[pi] == L'?' || std::towlower(pattern[pi]) == std::towlower(text[ti]))) {
            ++ti;
            ++pi;
        } else if (pi < pattern.size() && pattern[pi] == L'*') {
            star = pi++;
            match = ti;
        } else if (star != std::wstring::npos) {
            pi = star + 1;
            ti = ++match;
        } else {
            return false;
        }
    }
    while (pi < pattern.size() && pattern[pi] == L'*') ++pi;
    return pi == pattern.size();
}

bool MatchesQuery(const ParsedQuery& q, const std::wstring& name, const std::wstring& folder, bool isFolder) {
    if (q.empty()) return false;
    if (q.foldersOnly && !isFolder) return false;
    if (q.filesOnly && isFolder) return false;
    if (!q.extensions.empty()) {
        if (isFolder) return false;
        const std::wstring ext = ExtensionOf(name);
        if (std::find(q.extensions.begin(), q.extensions.end(), ext) == q.extensions.end()) return false;
    }
    const std::wstring lowerName = LowerW(name);
    std::wstring lowerFull;
    for (const std::wstring& term : q.terms) {
        const bool byPath = term.find(L'\\') != std::wstring::npos || term.find(L'/') != std::wstring::npos;
        const std::wstring normTerm = byPath ? NormalizeSlashes(term) : term;
        const std::wstring* target = &lowerName;
        if (byPath) {
            if (lowerFull.empty()) {
                std::wstring full = folder.empty() ? name : folder + (folder.back() == L'\\' ? L"" : L"\\") + name;
                lowerFull = LowerW(NormalizeSlashes(std::move(full)));
            }
            target = &lowerFull;
        }
        const bool wildcard = normTerm.find(L'*') != std::wstring::npos || normTerm.find(L'?') != std::wstring::npos;
        if (wildcard) {
            if (!WildcardMatch(*target, normTerm)) return false;
        } else {
            if (target->find(normTerm) == std::wstring::npos) return false;
        }
    }
    return true;
}

std::wstring BuildWindowsSearchSql(const ParsedQuery& q, unsigned maxResults) {
    if (q.empty() || maxResults == 0) return {};
    const unsigned top = std::min(maxResults * 2u, 500u);
    std::wstring sql =
        L"SELECT TOP " + std::to_wstring(top) +
        L" System.ItemName, System.ItemFolderPathDisplay, System.ItemType, System.ItemPathDisplay "
        L"FROM SystemIndex WHERE SCOPE='file:'";
    if (q.foldersOnly && !q.filesOnly) sql += L" AND System.ItemType = 'Directory'";
    else if (q.filesOnly && !q.foldersOnly) sql += L" AND System.ItemType <> 'Directory'";
    if (!q.extensions.empty()) {
        sql += L" AND (";
        for (size_t i = 0; i < q.extensions.size(); ++i) {
            if (i > 0) sql += L" OR ";
            sql += L"System.FileExtension = '." + EscapeSqlLiteral(q.extensions[i]) + L"'";
        }
        sql += L")";
    }
    for (const std::wstring& term : q.terms) {
        const bool byPath = term.find(L'\\') != std::wstring::npos || term.find(L'/') != std::wstring::npos;
        const std::wstring norm = byPath ? NormalizeSlashes(term) : term;
        const wchar_t* col = byPath ? L"System.ItemPathDisplay" : L"System.ItemName";
        if (!byPath) {
            const std::wstring ext = SimpleStarExt(norm);
            if (!ext.empty()) {
                sql += L" AND System.FileExtension = '." + EscapeSqlLiteral(ext) + L"'";
                continue;
            }
        }
        // Use Windows Search's indexed CONTAINS() predicate on alphanumeric tokens (prefix match) instead of leading-%
        // LIKE, which forces a slow full-index scan. Exact substring/wildcard filtering still runs in MatchesQuery.
        const std::vector<std::wstring> tokens = IndexTokens(norm);
        if (!tokens.empty()) {
            for (const std::wstring& tok : tokens) {
                sql += L" AND CONTAINS(";
                sql += col;
                sql += L", '\"" + EscapeSqlLiteral(tok) + L"*\"')";
            }
        } else {
            const bool wildcard = norm.find(L'*') != std::wstring::npos || norm.find(L'?') != std::wstring::npos;
            sql += L" AND ";
            sql += col;
            sql += wildcard ? (L" LIKE '" + WildcardToLike(norm) + L"'") : (L" LIKE '%" + EscapeLikeLiteral(norm) + L"%'");
        }
    }
    sql += L" ORDER BY System.DateModified DESC";
    return sql;
}

std::wstring LocalFolderFromCwd(const std::string& cwd) {
    if (cwd.empty()) return {};
    std::wstring w = Utf8ToWide(cwd);
    // Windows drive path (C:\...) or UNC path (\\server\share or \\wsl.localhost\...).
    if (w.size() >= 2 && std::iswalpha(w[0]) && w[1] == L':') return TrimSlashesEnd(NormalizeSlashes(std::move(w)));
    if (w.size() >= 3 && w[0] == L'\\' && w[1] == L'\\') return TrimSlashesEnd(std::move(w));
    // WSL /mnt/<drive>/... path.
    if (w.size() >= 6 && w.rfind(L"/mnt/", 0) == 0 && std::iswalpha(w[5]) && (w.size() == 6 || w[6] == L'/')) {
        std::wstring out;
        out.push_back(static_cast<wchar_t>(std::towupper(w[5])));
        out += L":\\";
        if (w.size() > 7) out += NormalizeSlashes(w.substr(7));
        return TrimSlashesEnd(std::move(out));
    }
    return {};
}

bool WindowsSearch(const std::wstring& query, unsigned maxResults, std::vector<Hit>& out, std::wstring& error,
                   const std::atomic<bool>* cancel) {
    out.clear();
    error.clear();
    const ParsedQuery q = ParseQuery(query);
    if (q.empty() || maxResults == 0) return true;
    const std::wstring sql = BuildWindowsSearchSql(q, maxResults);
    if (sql.empty()) return true;

#ifndef _WIN32
    (void)cancel;
    error = L"Windows Search is only available on Windows.";
    return false;
#else
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool uninit = SUCCEEDED(comHr);
    if (FAILED(comHr) && comHr != RPC_E_CHANGED_MODE) {
        error = L"Couldn't initialize COM for Windows Search.";
        return false;
    }

    auto release = [](auto*& p) {
        if (p) {
            p->Release();
            p = nullptr;
        }
    };

    IDBInitialize* dbInit = nullptr;
    IDBProperties* dbProps = nullptr;
    IDBCreateSession* createSession = nullptr;
    IDBCreateCommand* createCmd = nullptr;
    ICommandText* cmdText = nullptr;
    IRowset* rowset = nullptr;
    IAccessor* accessor = nullptr;
    HACCESSOR hAccessor = DB_NULL_HACCESSOR;

    auto cleanup = [&]() {
        if (accessor && hAccessor != DB_NULL_HACCESSOR) {
            accessor->ReleaseAccessor(hAccessor, nullptr);
            hAccessor = DB_NULL_HACCESSOR;
        }
        release(accessor);
        release(rowset);
        release(cmdText);
        release(createCmd);
        release(createSession);
        release(dbProps);
        if (dbInit) {
            dbInit->Uninitialize();
            release(dbInit);
        }
        if (uninit) CoUninitialize();
    };

    CLSID clsid{};
    if (FAILED(CLSIDFromProgID(L"Search.CollatorDSO", &clsid))) {
        cleanup();
        error = L"Windows Search isn't available on this PC.";
        return false;
    }
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_IDBInitialize, reinterpret_cast<void**>(&dbInit)))) {
        cleanup();
        error = L"Couldn't connect to Windows Search.";
        return false;
    }
    if (SUCCEEDED(dbInit->QueryInterface(IID_IDBProperties, reinterpret_cast<void**>(&dbProps)))) {
        DBPROP prop{};
        prop.dwPropertyID = DBPROP_INIT_PROVIDERSTRING;
        prop.dwOptions = DBPROPOPTIONS_REQUIRED;
        prop.vValue.vt = VT_BSTR;
        prop.vValue.bstrVal = SysAllocString(L"Application=Windows");
        DBPROPSET propSet{};
        propSet.guidPropertySet = DBPROPSET_DBINIT;
        propSet.cProperties = 1;
        propSet.rgProperties = &prop;
        dbProps->SetProperties(1, &propSet);
        SysFreeString(prop.vValue.bstrVal);
    }
    if (FAILED(dbInit->Initialize())) {
        cleanup();
        error = L"Windows Search isn't running.";
        return false;
    }
    if (FAILED(dbInit->QueryInterface(IID_IDBCreateSession, reinterpret_cast<void**>(&createSession))) ||
        FAILED(createSession->CreateSession(nullptr, IID_IDBCreateCommand, reinterpret_cast<IUnknown**>(&createCmd))) ||
        FAILED(createCmd->CreateCommand(nullptr, IID_ICommandText, reinterpret_cast<IUnknown**>(&cmdText)))) {
        cleanup();
        error = L"Couldn't start a Windows Search query.";
        return false;
    }
    if (FAILED(cmdText->SetCommandText(DBGUID_DEFAULT, sql.c_str()))) {
        cleanup();
        error = L"Windows Search couldn't prepare that query.";
        return false;
    }
    // Cap Windows Search query execution so an unindexed pattern can never stall the fallback worker.
    ICommandProperties* cmdProps = nullptr;
    if (SUCCEEDED(cmdText->QueryInterface(IID_ICommandProperties, reinterpret_cast<void**>(&cmdProps)))) {
        DBPROP timeout{};
        timeout.dwPropertyID = DBPROP_COMMANDTIMEOUT;
        timeout.dwOptions = DBPROPOPTIONS_OPTIONAL;
        timeout.vValue.vt = VT_I4;
        timeout.vValue.lVal = 2;
        DBPROPSET propSet{};
        propSet.guidPropertySet = DBPROPSET_ROWSET;
        propSet.cProperties = 1;
        propSet.rgProperties = &timeout;
        cmdProps->SetProperties(1, &propSet);
        cmdProps->Release();
    }
    if (FAILED(cmdText->Execute(nullptr, IID_IRowset, nullptr, nullptr, reinterpret_cast<IUnknown**>(&rowset))) || !rowset) {
        cleanup();
        error = L"Windows Search couldn't run that query.";
        return false;
    }
    if (FAILED(rowset->QueryInterface(IID_IAccessor, reinterpret_cast<void**>(&accessor)))) {
        cleanup();
        error = L"Couldn't read Windows Search results.";
        return false;
    }

    struct RowData {
        wchar_t* name;
        DBSTATUS nameStatus;
        wchar_t* folder;
        DBSTATUS folderStatus;
        wchar_t* type;
        DBSTATUS typeStatus;
        wchar_t* fullPath;
        DBSTATUS fullPathStatus;
    };
    DBBINDING bindings[4]{};
    const size_t valOffsets[4] = {offsetof(RowData, name), offsetof(RowData, folder), offsetof(RowData, type),
                                  offsetof(RowData, fullPath)};
    const size_t stOffsets[4] = {offsetof(RowData, nameStatus), offsetof(RowData, folderStatus), offsetof(RowData, typeStatus),
                                 offsetof(RowData, fullPathStatus)};
    for (int i = 0; i < 4; ++i) {
        bindings[i].iOrdinal = static_cast<DBORDINAL>(i + 1);
        bindings[i].obValue = valOffsets[i];
        bindings[i].obStatus = stOffsets[i];
        bindings[i].dwPart = DBPART_VALUE | DBPART_STATUS;
        bindings[i].dwMemOwner = DBMEMOWNER_CLIENTOWNED;
        bindings[i].eParamIO = DBPARAMIO_NOTPARAM;
        bindings[i].wType = DBTYPE_WSTR | DBTYPE_BYREF;
    }
    if (FAILED(accessor->CreateAccessor(DBACCESSOR_ROWDATA, 4, bindings, 0, &hAccessor, nullptr))) {
        cleanup();
        error = L"Couldn't bind Windows Search columns.";
        return false;
    }

    while (out.size() < maxResults && !Cancelled(cancel)) {
        DBCOUNTITEM obtained = 0;
        HROW* rows = nullptr;
        const HRESULT hr = rowset->GetNextRows(DB_NULL_HCHAPTER, 0, 32, &obtained, &rows);
        if (FAILED(hr) || obtained == 0) {
            if (rows) CoTaskMemFree(rows);
            break;
        }
        for (DBCOUNTITEM r = 0; r < obtained && out.size() < maxResults && !Cancelled(cancel); ++r) {
            RowData data{};
            if (SUCCEEDED(rowset->GetData(rows[r], hAccessor, &data))) {
                std::wstring name = (data.nameStatus == DBSTATUS_S_OK && data.name) ? data.name : L"";
                std::wstring folder = (data.folderStatus == DBSTATUS_S_OK && data.folder) ? data.folder : L"";
                const std::wstring type = (data.typeStatus == DBSTATUS_S_OK && data.type) ? data.type : L"";
                const std::wstring full = (data.fullPathStatus == DBSTATUS_S_OK && data.fullPath) ? data.fullPath : L"";
                if ((name.empty() || folder.empty()) && !full.empty()) SplitPath(full, folder, name);
                const bool isFolder = LowerW(type) == L"directory";
                if (!name.empty() && !folder.empty() && MatchesQuery(q, name, folder, isFolder)) {
                    out.push_back({std::move(name), std::move(folder), isFolder});
                }
            }
            if (data.name) CoTaskMemFree(data.name);
            if (data.folder) CoTaskMemFree(data.folder);
            if (data.type) CoTaskMemFree(data.type);
            if (data.fullPath) CoTaskMemFree(data.fullPath);
        }
        rowset->ReleaseRows(obtained, rows, nullptr, nullptr, nullptr);
        CoTaskMemFree(rows);
        if (hr == DB_S_ENDOFROWSET) break;
    }

    cleanup();
    return true;
#endif
}

bool DirectoryScanSearch(const std::wstring& query, const std::wstring& rootFolder, unsigned maxResults,
                         std::vector<Hit>& out, const std::atomic<bool>* cancel, unsigned maxEntries, unsigned maxMs) {
    out.clear();
    const ParsedQuery q = ParseQuery(query);
    if (q.empty() || rootFolder.empty() || maxResults == 0) return false;

    const std::wstring root = TrimSlashesEnd(NormalizeSlashes(rootFolder));
    const auto start = std::chrono::steady_clock::now();
    unsigned visited = 0;

#ifdef _WIN32
    const DWORD rootAttr = GetFileAttributesW(root.c_str());
    if (rootAttr == INVALID_FILE_ATTRIBUTES || !(rootAttr & FILE_ATTRIBUTE_DIRECTORY)) return false;

    std::deque<std::wstring> queue;
    queue.push_back(root);
    while (!queue.empty() && out.size() < maxResults && visited < maxEntries && !Cancelled(cancel)) {
        if (maxMs > 0 && (visited & 63) == 0) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
            if (elapsed.count() >= static_cast<long long>(maxMs)) break;
        }
        std::wstring dir = std::move(queue.front());
        queue.pop_front();
        std::wstring pattern = dir + (dir.back() == L'\\' ? L"*" : L"\\*");
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                    FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (Cancelled(cancel)) break;
            if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0')))
                continue;
            ++visited;
            const bool isFolder = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            const bool isReparse = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            std::wstring name(fd.cFileName);
            if (MatchesQuery(q, name, dir, isFolder)) {
                out.push_back({name, dir, isFolder});
                if (out.size() >= maxResults) break;
            }
            if (isFolder && !isReparse && visited < maxEntries) {
                queue.push_back(dir + (dir.back() == L'\\' ? L"" : L"\\") + name);
            }
        } while (FindNextFileW(h, &fd) && visited < maxEntries && out.size() < maxResults);
        FindClose(h);
    }
    return true;
#else
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) return false;
    std::deque<std::filesystem::path> queue;
    queue.push_back(std::filesystem::path(root));
    while (!queue.empty() && out.size() < maxResults && visited < maxEntries && !Cancelled(cancel)) {
        if (maxMs > 0 && (visited & 63) == 0) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
            if (elapsed.count() >= static_cast<long long>(maxMs)) break;
        }
        const std::filesystem::path dir = std::move(queue.front());
        queue.pop_front();
        const std::wstring dirStr = dir.wstring();
        for (const auto& entry : std::filesystem::directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (Cancelled(cancel) || visited >= maxEntries || out.size() >= maxResults) break;
            ++visited;
            const bool isSymlink = entry.is_symlink(ec);
            const bool isFolder = !isSymlink && entry.is_directory(ec);
            const std::wstring name = entry.path().filename().wstring();
            if (MatchesQuery(q, name, dirStr, isFolder)) out.push_back({name, dirStr, isFolder});
            if (isFolder) queue.push_back(entry.path());
        }
    }
    return true;
#endif
}

bool FallbackSearch(const std::wstring& query, const std::wstring& rootFolder, unsigned maxResults,
                    std::vector<Hit>& out, FallbackSource& source, std::wstring& error,
                    const std::atomic<bool>* cancel) {
    out.clear();
    error.clear();
    source = FallbackSource::None;
    const ParsedQuery q = ParseQuery(query);
    if (q.empty() || maxResults == 0) return true;

    std::unordered_set<std::wstring> seen;
    bool scanOk = false;
    bool scanAdded = false;
    // Scan the active session's folder first: it is fast, catches unindexed/fresh files, and ranks project files first.
    if (!rootFolder.empty() && !Cancelled(cancel)) {
        std::vector<Hit> scanHits;
        scanOk = DirectoryScanSearch(query, rootFolder, maxResults, scanHits, cancel);
        for (Hit& h : scanHits) {
            if (out.size() >= maxResults) break;
            if (seen.insert(LowerW(h.full())).second) {
                out.push_back(std::move(h));
                scanAdded = true;
            }
        }
    }
    if (Cancelled(cancel)) return false;

    bool wsOk = false;
    bool wsAdded = false;
    std::wstring wsError;
    if (out.size() < maxResults && !Cancelled(cancel)) {
        std::vector<Hit> wsHits;
        wsOk = WindowsSearch(query, maxResults, wsHits, wsError, cancel);
        if (Cancelled(cancel)) return false;
        for (Hit& h : wsHits) {
            if (out.size() >= maxResults) break;
            if (seen.insert(LowerW(h.full())).second) {
                out.push_back(std::move(h));
                wsAdded = true;
            }
        }
    }

    // Last resort when there was no active folder and Windows Search wasn't available: scan %USERPROFILE%.
    if (rootFolder.empty() && !wsOk && !Cancelled(cancel)) {
        const std::wstring home = UserProfileFolder();
        if (!home.empty()) {
            std::vector<Hit> scanHits;
            scanOk = DirectoryScanSearch(query, home, maxResults, scanHits, cancel);
            for (Hit& h : scanHits) {
                if (out.size() >= maxResults) break;
                if (seen.insert(LowerW(h.full())).second) {
                    out.push_back(std::move(h));
                    scanAdded = true;
                }
            }
        }
    }

    if ((wsOk && scanAdded) || (wsAdded && scanOk)) source = FallbackSource::Both;
    else if (wsOk && (wsAdded || !scanOk)) source = FallbackSource::WindowsSearch;
    else if (scanOk) source = FallbackSource::FolderScan;
    else {
        error = wsError.empty() ? L"No fallback search source is available." : wsError;
        return false;
    }
    return true;
}

}  // namespace tn::everything
