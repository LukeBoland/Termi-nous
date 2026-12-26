#include "FindFiles.h"

#include <atomic>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

#include "ErrorLog.h"
#include "DialogKit.h"
#include "FileSearch.h"
#include "ShellPaths.h"
#include "Utf.h"
#include "GuardedProc.h"

#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

namespace tn {

namespace {

using namespace tn::filesearch;

enum : WORD {
    kIdQuery = 100, kIdResults, kIdStatus, kIdCd, kIdSession, kIdOpen, kIdShow, kIdCopy, kIdUnused, kIdUpload,
};
constexpr UINT_PTR kTimerSearch = 1;
constexpr UINT kMsgFallbackDone = WM_APP + 1;
constexpr unsigned kMaxResults = 200;
constexpr wchar_t kTitle[] = L"Find Files";

FindFilesHost g_host;
HWND g_window = nullptr;
std::vector<Hit> g_hits;
ShellKind g_shell = ShellKind::Other;
std::wstring g_cwd;  // the active session's folder as a Windows path, for the scan; empty if it has none
bool g_ssh = false;  // the session in use is SSH: its remote files sidebar can take an upload

// The built-in search on a thread of its own, cancelled at each keystroke and ended when the window closes.
std::thread g_worker;
std::mutex g_workerLock;
std::condition_variable g_workerCv;
std::atomic<bool> g_cancel{false};
std::atomic<unsigned> g_generation{0};
bool g_workerQuit = false, g_hasWork = false;
std::wstring g_workQuery, g_workRoot;
unsigned g_workGen = 0;
HWND g_workTarget = nullptr;

std::mutex g_resultLock;
unsigned g_resultGen = 0;
std::vector<Hit> g_resultHits;
FallbackSource g_resultSource = FallbackSource::None;
std::wstring g_resultError;
bool g_resultOk = false;

HWND Item(int id) { return GetDlgItem(g_window, id); }

int Selected() {
    const int row = static_cast<int>(SendMessageW(Item(kIdResults), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    return row >= 0 && row < static_cast<int>(g_hits.size()) ? row : -1;
}

void SetStatus(const std::wstring& text) { SetDlgItemTextW(g_window, kIdStatus, text.c_str()); }

std::string CurrentProviderName() {
    return g_host.activeSearchProvider ? g_host.activeSearchProvider() : std::string();
}

std::wstring IdleHelperText(const std::string& provider) {
    if (!provider.empty()) {
        const std::wstring wprov = Utf8ToWide(provider);
        if (provider == "Everything") {
            return L"Search provider: Everything \u2014 type part of a name to search all drives (* ? ext: folder: file: work).";
        }
        return L"Search provider: " + wprov + L" \u2014 type part of a name to search (* ? ext: folder: file: work).";
    }
    if (!g_cwd.empty()) {
        return L"Search provider: Windows Search & current folder \u2014 type part of a name (* ? ext: folder: file: work).";
    }
    return L"Search provider: Windows Search \u2014 type part of a name (* ? ext: folder: file: work).";
}

void UpdateSearchCue(const std::string& provider) {
    if (!g_window) return;
    std::wstring cue;
    if (!provider.empty()) {
        cue = provider == "Everything" ? L"Search all drives with Everything (* ? ext: folder: file:)..."
                                       : L"Search files with " + Utf8ToWide(provider) + L"...";
    } else {
        cue = g_cwd.empty() ? L"Search with Windows Search (* ? ext: folder: file:)..."
                            : L"Search with Windows Search & current folder (* ? ext: folder: file:)...";
    }
    SendDlgItemMessageW(g_window, kIdQuery, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
}

void UpdateButtons() {
    const bool any = Selected() >= 0;
    for (int id : {static_cast<int>(IDOK), static_cast<int>(kIdCd), static_cast<int>(kIdSession), static_cast<int>(kIdOpen),
                   static_cast<int>(kIdShow), static_cast<int>(kIdCopy)})
        EnableWindow(Item(id), any);
    if (!g_host.haveSession) {  // typing into the terminal needs a session to type into
        EnableWindow(Item(IDOK), FALSE);
        EnableWindow(Item(kIdCd), FALSE);
    }
    EnableWindow(Item(kIdUpload), any && g_ssh);
}

void StopWorker() {
    g_cancel.store(true);
    ++g_generation;
    {
        std::lock_guard<std::mutex> lock(g_workerLock);
        g_workerQuit = true;
        g_hasWork = false;
        g_workTarget = nullptr;
    }
    g_workerCv.notify_all();
    if (g_worker.joinable()) g_worker.join();
    std::lock_guard<std::mutex> lock(g_workerLock);
    g_workerQuit = false;
}

void EnsureWorker() {
    if (g_worker.joinable()) return;
    g_worker = std::thread([] {
        for (;;) {
            std::wstring query, root;
            unsigned gen = 0;
            HWND target = nullptr;
            {
                std::unique_lock<std::mutex> lock(g_workerLock);
                g_workerCv.wait(lock, [] { return g_workerQuit || g_hasWork; });
                if (g_workerQuit) return;
                query = std::move(g_workQuery);
                root = std::move(g_workRoot);
                gen = g_workGen;
                target = g_workTarget;
                g_hasWork = false;
                g_cancel.store(false);
            }
            std::vector<Hit> hits;
            FallbackSource source = FallbackSource::None;
            std::wstring error;
            bool ok = false;
            std::string why;
            if (!Guarded("Finding files", [&] { ok = FallbackSearch(query, root, kMaxResults, hits, source, error, &g_cancel); }, &why))
                error = L"The search stopped because of an unexpected error: " + Utf8ToWide(why);
            if (g_cancel.load() || gen != g_generation.load()) continue;
            {
                std::lock_guard<std::mutex> lock(g_resultLock);
                g_resultGen = gen;
                g_resultHits = std::move(hits);
                g_resultSource = source;
                g_resultError = std::move(error);
                g_resultOk = ok;
            }
            if (target) PostMessageW(target, kMsgFallbackDone, static_cast<WPARAM>(gen), 0);
        }
    });
}

void StartBuiltIn(const std::wstring& query) {
    EnsureWorker();
    const unsigned gen = ++g_generation;
    g_cancel.store(true);
    {
        std::lock_guard<std::mutex> lock(g_workerLock);
        g_workQuery = query;
        g_workRoot = g_cwd;
        g_workGen = gen;
        g_workTarget = g_window;
        g_hasWork = true;
    }
    g_workerCv.notify_one();
}

std::wstring SourceSuffix(FallbackSource source) {
    switch (source) {
        case FallbackSource::WindowsSearch: return L" (Windows Search)";
        case FallbackSource::FolderScan: return L" (folder scan)";
        case FallbackSource::Both: return L" (Windows Search and folder)";
        case FallbackSource::None: return L"";
    }
    return L"";
}

void ShowResults(std::vector<Hit> hits, const std::wstring& suffix) {
    HWND list = Item(kIdResults);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    g_hits = std::move(hits);
    for (size_t i = 0; i < g_hits.size(); ++i)
        SetRow(list, static_cast<int>(i), {g_hits[i].name + (g_hits[i].isFolder ? L"\\" : L""), g_hits[i].folder});
    SelectRow(list, 0, static_cast<int>(g_hits.size()));
    const size_t n = g_hits.size();
    SetStatus(n == 0 ? L"Nothing matches" + suffix + L"."
              : n >= kMaxResults ? L"The first " + std::to_wstring(n) + L" matches" + suffix + L". Type more to narrow them down."
                                 : std::to_wstring(n) + (n == 1 ? L" match" : L" matches") + suffix + L".");
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    UpdateButtons();
}

Hit HitFromPath(const std::string& utf8, bool isFolder) {
    std::wstring path = Utf8ToWide(utf8);
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
    Hit h;
    h.isFolder = isFolder;
    const size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        h.name = path;
    } else {
        h.folder = path.substr(0, slash == 2 && path[1] == L':' ? 3 : slash);  // C:\ keeps its backslash
        h.name = path.substr(slash + 1);
    }
    return h;
}

void Search() {
    const std::wstring query = Utf8ToWide(GetText(g_window, kIdQuery));
    const std::string activeProvider = CurrentProviderName();
    UpdateSearchCue(activeProvider);
    g_cancel.store(true);
    ++g_generation;
    if (query.empty()) {
        HWND list = Item(kIdResults);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        g_hits.clear();
        SetStatus(IdleHelperText(activeProvider));
        UpdateButtons();
        return;
    }
    // A plugin's search takes over when it answers (Everything, while it runs).
    std::vector<std::pair<std::string, bool>> matches;
    std::string provider;
    if (g_host.pluginSearch && g_host.pluginSearch(WideToUtf8(query), kMaxResults, matches, provider)) {
        std::vector<Hit> hits;
        for (const auto& [path, folder] : matches) hits.push_back(HitFromPath(path, folder));
        ShowResults(std::move(hits), L" (" + Utf8ToWide(provider) + L")");
        return;
    }
    SetStatus(g_cwd.empty() ? L"Searching with Windows Search..."
                            : L"Searching with Windows Search & current folder...");
    StartBuiltIn(query);
    UpdateButtons();
}

void OnBuiltInDone(unsigned gen) {
    if (!g_window || gen != g_generation.load()) return;
    std::vector<Hit> hits;
    FallbackSource source = FallbackSource::None;
    std::wstring error;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(g_resultLock);
        if (g_resultGen != gen) return;
        hits = std::move(g_resultHits);
        source = g_resultSource;
        error = std::move(g_resultError);
        ok = g_resultOk;
    }
    if (!ok) {
        SendMessageW(Item(kIdResults), LVM_DELETEALLITEMS, 0, 0);
        g_hits.clear();
        SetStatus(error.empty() ? L"The search failed." : error);
        UpdateButtons();
        return;
    }
    ShowResults(std::move(hits), SourceSuffix(source));
}

void CopyText(const std::wstring& text) {
    if (!OpenClipboard(g_window)) return;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* p = GlobalLock(mem)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

void Act(int id) {
    const int row = Selected();
    if (row < 0) return;
    const Hit hit = g_hits[static_cast<size_t>(row)];
    const std::string full = WideToUtf8(hit.full());
    const std::string folder = WideToUtf8(hit.isFolder ? hit.full() : hit.folder);
    switch (id) {
        case IDOK:  // a space after it, ready for what comes next on the line
            if (!g_host.typeIntoActive || !g_host.typeIntoActive(PathForShell(full, g_shell) + " ", false)) return;
            break;
        case kIdCd:
            if (!g_host.typeIntoActive || !g_host.typeIntoActive(CdCommand(folder, g_shell), true)) return;
            break;
        case kIdSession:
            if (g_host.openShellIn) g_host.openShellIn(folder);
            break;
        case kIdOpen: ShellExecuteW(g_window, L"open", hit.full().c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
        case kIdShow:
            if (PIDLIST_ABSOLUTE item = ILCreateFromPathW(hit.full().c_str())) {
                SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
                ILFree(item);
            }
            break;
        case kIdCopy:
            CopyText(hit.full());
            SetStatus(L"Copied " + hit.full());
            return;  // the window stays, for another
        case kIdUpload: {
            // To the SSH plugin's remote files sidebar, which asks first and shows the transfer.
            std::string why;
            if (!g_host.uploadToSsh || !g_host.uploadToSsh(full, why)) {
                SetStatus(Utf8ToWide(why.empty() ? "The SSH plugin couldn't take the upload." : why));
                return;  // the window stays, saying why
            }
            break;
        }
    }
    CloseFindFiles();
}

// Up and Down in the search box move through the results, so that the keyboard never has to leave it.
LRESULT CALLBACK QueryProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (msg == WM_KEYDOWN && (wParam == VK_DOWN || wParam == VK_UP || wParam == VK_NEXT || wParam == VK_PRIOR)) {
        SendMessageW(Item(kIdResults), msg, wParam, lParam);
        return 0;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_INITDIALOG: return TRUE;
        case kMsgFallbackDone: OnBuiltInDone(static_cast<unsigned>(wParam)); return TRUE;
        case WM_TIMER:
            if (wParam == kTimerSearch) {
                KillTimer(hwnd, kTimerSearch);
                Search();
            }
            return TRUE;
        case WM_NOTIFY: {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom != kIdResults) return FALSE;
            if (n->code == LVN_ITEMCHANGED) UpdateButtons();
            else if (n->code == NM_DBLCLK) Act(g_host.haveSession ? IDOK : kIdOpen);
            return TRUE;
        }
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case kIdQuery:
                    if (HIWORD(wParam) == EN_CHANGE) SetTimer(hwnd, kTimerSearch, 120, nullptr);  // once typing pauses
                    return TRUE;
                case IDOK:
                case kIdCd:
                case kIdSession:
                case kIdOpen:
                case kIdShow:
                case kIdCopy:
                case kIdUpload: Act(LOWORD(wParam)); return TRUE;
                case IDHELP: OpenHelp(HelpAt{"Find Files"}); return TRUE;
                case IDCANCEL: CloseFindFiles(); return TRUE;
            }
            return FALSE;
        case WM_CLOSE: CloseFindFiles(); return TRUE;
    }
    return FALSE;
}

}  // namespace

HWND FindFilesWindow() { return g_window; }

void CloseFindFiles() {
    StopWorker();
    if (!g_window) return;
    DestroyWindow(g_window);
    g_window = nullptr;
    g_hits.clear();
}

void ShowFindFiles(FindFilesHost host) {
    g_host = std::move(host);
    // The session in use decides how paths are written into it, and which folder the scan looks in.
    g_shell = ShellOf(g_host.kind, g_host.commandLine);
    g_cwd = g_host.haveSession ? LocalFolderFromCwd(g_host.workingDirectory) : std::wstring();
    g_ssh = g_host.haveSession && g_host.kind == "ssh";
    if (g_window) {
        const std::string provider = CurrentProviderName();
        UpdateSearchCue(provider);
        if (GetText(g_window, kIdQuery).empty()) SetStatus(IdleHelperText(provider));
        SetForegroundWindow(g_window);
        SetFocus(Item(kIdQuery));
        SendDlgItemMessageW(g_window, kIdQuery, EM_SETSEL, 0, -1);
        UpdateButtons();
        return;
    }
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    TemplateBuilder t(kTitle, WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 360, 236);
    t.Add(kStatic, L"&Find:", kNoId, SS_LEFT, 8, 8, 24, 9);
    t.Add(kEditBox, L"", kIdQuery, WS_TABSTOP | ES_AUTOHSCROLL, 34, 6, 318, 13, WS_EX_CLIENTEDGE);
    t.Add(WC_LISTVIEWW, L"", kIdResults,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 24, 344, 150);
    t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 8, 178, 344, 9);
    t.Add(kButton, L"&Insert path", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 8, 194, 64, 15);
    t.Add(kButton, L"&cd there", kIdCd, WS_TABSTOP | BS_PUSHBUTTON, 76, 194, 56, 15);
    t.Add(kButton, L"New &session there", kIdSession, WS_TABSTOP | BS_PUSHBUTTON, 136, 194, 80, 15);
    t.Add(kButton, L"&Open", kIdOpen, WS_TABSTOP | BS_PUSHBUTTON, 8, 214, 64, 15);
    t.Add(kButton, L"Show in fo&lder", kIdShow, WS_TABSTOP | BS_PUSHBUTTON, 76, 214, 70, 15);
    t.Add(kButton, L"Co&py path", kIdCopy, WS_TABSTOP | BS_PUSHBUTTON, 150, 214, 66, 15);
    t.Add(kButton, L"Upload to S&FTP", kIdUpload, WS_TABSTOP | BS_PUSHBUTTON, 220, 214, 74, 15);
    t.Add(kButton, L"&Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 298, 194, 54, 15);
    t.Add(kButton, L"Close", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 298, 214, 54, 15);
    g_window = CreateDialogIndirectParamW(GetModuleHandleW(nullptr), t.get(), g_host.owner, GuardedDialogProc<DialogProc>, 0);
    if (!g_window) return;
    SetWindowSubclass(Item(kIdQuery), GuardedSubclassProc<QueryProc>, 1, 0);
    SetColumns(Item(kIdResults), {{L"Name", 36}, {L"Folder", 64}});
    SendMessageW(Item(kIdResults), LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
    // In the middle of the monitor in use, a third of the way down.
    MONITORINFO mi{sizeof(mi)};
    RECT r{};
    GetWindowRect(g_window, &r);
    if (GetMonitorInfoW(g_host.monitor ? g_host.monitor : MonitorFromWindow(g_host.owner, MONITOR_DEFAULTTONEAREST), &mi)) {
        const RECT& w = mi.rcWork;
        SetWindowPos(g_window, HWND_TOP, w.left + (w.right - w.left - (r.right - r.left)) / 2,
                     w.top + (w.bottom - w.top - (r.bottom - r.top)) / 3, 0, 0, SWP_NOSIZE);
    }
    Search();
    ShowWindow(g_window, SW_SHOW);
    SetForegroundWindow(g_window);
    SetFocus(Item(kIdQuery));
}

}  // namespace tn
