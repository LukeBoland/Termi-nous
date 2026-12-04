// The Everything plugin: find files and folders by name across all drives with Everything (voidtools), then put the
// path in the terminal, change to the folder, open a session there, or open the file.
#include <string>
#include <vector>

#include "../PluginKit.h"
#include "DialogKit.h"
#include "EverythingIpc.h"
#include "ShellPaths.h"
#include "Utf.h"

#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

#pragma comment(lib, "comctl32.lib")

namespace {

using namespace tn;
using namespace tn::everything;

enum : WORD {
    kIdQuery = 100, kIdResults, kIdStatus, kIdCd, kIdSession, kIdOpen, kIdShow, kIdCopy, kIdStart,
};
constexpr UINT_PTR kTimerSearch = 1;
constexpr unsigned kMaxResults = 200;

HWND g_window = nullptr;
std::vector<Hit> g_hits;
ShellKind g_shell = ShellKind::Other;  // of the session in use when the window opened
bool g_haveSession = false;

std::wstring EverythingProgram() {
    for (const wchar_t* p : {L"%ProgramFiles%\\Everything\\Everything.exe", L"%ProgramFiles(x86)%\\Everything\\Everything.exe",
                             L"%ProgramFiles%\\Everything 1.5a\\Everything64.exe"}) {
        wchar_t buf[MAX_PATH * 2];
        const DWORD n = ExpandEnvironmentStringsW(p, buf, MAX_PATH * 2);
        if (n == 0 || n > MAX_PATH * 2) continue;
        const DWORD a = GetFileAttributesW(buf);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) return buf;
    }
    return {};
}

HWND Item(int id) { return GetDlgItem(g_window, id); }

int Selected() {
    const int row = static_cast<int>(SendMessageW(Item(kIdResults), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    return row >= 0 && row < static_cast<int>(g_hits.size()) ? row : -1;
}

void SetStatus(const std::wstring& text) { SetDlgItemTextW(g_window, kIdStatus, text.c_str()); }

void UpdateButtons() {
    const bool any = Selected() >= 0;
    for (int id : {static_cast<int>(IDOK), static_cast<int>(kIdCd), static_cast<int>(kIdSession), static_cast<int>(kIdOpen),
                   static_cast<int>(kIdShow), static_cast<int>(kIdCopy)})
        EnableWindow(Item(id), any);
    // Typing into the terminal needs a session to type into.
    if (!g_haveSession) {
        EnableWindow(Item(IDOK), FALSE);
        EnableWindow(Item(kIdCd), FALSE);
    }
    const bool running = EverythingRunning();
    ShowWindow(Item(kIdStart), !running && !EverythingProgram().empty() ? SW_SHOW : SW_HIDE);
}

void Search() {
    const std::wstring query = Utf8ToWide(GetText(g_window, kIdQuery));
    HWND list = Item(kIdResults);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    g_hits.clear();
    if (query.empty()) {
        SetStatus(EverythingRunning() ? L"Type part of a name. Everything's search syntax works too, such as ext:log or "
                                        L"folder:src."
                                      : L"Everything isn't running. Start it to search.");
    } else {
        std::wstring error;
        if (!EverythingSearch(query, kMaxResults, g_hits, error)) {
            SetStatus(error + (EverythingRunning() ? L"" : L" Start it to search."));
        } else {
            for (size_t i = 0; i < g_hits.size(); ++i)
                SetRow(list, static_cast<int>(i), {g_hits[i].name + (g_hits[i].isFolder ? L"\\" : L""), g_hits[i].folder});
            SelectRow(list, 0, static_cast<int>(g_hits.size()));
            const size_t n = g_hits.size();
            SetStatus(n == 0 ? L"Nothing matches."
                      : n >= kMaxResults ? L"The first " + std::to_wstring(n) + L" matches. Type more to narrow them down."
                                         : std::to_wstring(n) + (n == 1 ? L" match." : L" matches."));
        }
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    UpdateButtons();
}

void Close() {
    if (!g_window) return;
    if (plugin::Host()) plugin::Host()->RemoveDialog(plugin::Host()->host, g_window);
    DestroyWindow(g_window);
    g_window = nullptr;
    g_hits.clear();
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
    const TnHostApi* host = plugin::Host();
    switch (id) {
        case IDOK:
            // A space after it, ready for what comes next on the line.
            if (!host->TypeIntoActiveSession(host->host, (PathForShell(full, g_shell) + " ").c_str(), 0)) return;
            break;
        case kIdCd:
            if (!host->TypeIntoActiveSession(host->host, CdCommand(folder, g_shell).c_str(), 1)) return;
            break;
        case kIdSession: host->OpenShellIn(host->host, folder.c_str()); break;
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
    }
    Close();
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
        case WM_INITDIALOG:
            return TRUE;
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
            else if (n->code == NM_DBLCLK) Act(g_haveSession ? IDOK : kIdOpen);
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
                case kIdCopy: Act(LOWORD(wParam)); return TRUE;
                case kIdStart: {
                    const std::wstring program = EverythingProgram();
                    if (!program.empty()) ShellExecuteW(hwnd, L"open", program.c_str(), L"-startup", nullptr, SW_SHOWNORMAL);
                    SetStatus(L"Starting Everything...");
                    SetTimer(hwnd, kTimerSearch, 1500, nullptr);
                    return TRUE;
                }
                case IDCANCEL: Close(); return TRUE;
            }
            return FALSE;
        case WM_CLOSE: Close(); return TRUE;
    }
    return FALSE;
}

void Show() {
    // The session in use decides how paths are written into it.
    g_haveSession = plugin::Host()->GetActiveSession(plugin::Host()->host, nullptr, [](void*, const TnActiveSession* s) {
        g_shell = ShellOf(s->kind ? s->kind : "", s->commandLine ? s->commandLine : "");
    }) != 0;
    if (g_window) {
        SetForegroundWindow(g_window);
        SetFocus(Item(kIdQuery));
        SendDlgItemMessageW(g_window, kIdQuery, EM_SETSEL, 0, -1);
        UpdateButtons();
        return;
    }
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    TemplateBuilder t(L"Find Files with Everything", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 360, 236);
    t.Add(kStatic, L"&Find:", kNoId, SS_LEFT, 8, 8, 24, 9);
    t.Add(kEditBox, L"", kIdQuery, WS_TABSTOP | ES_AUTOHSCROLL, 34, 6, 318, 13, WS_EX_CLIENTEDGE);
    t.Add(WC_LISTVIEWW, L"", kIdResults,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 24, 344, 150);
    t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 8, 178, 270, 9);
    t.Add(kButton, L"Start &Everything", kIdStart, WS_TABSTOP | BS_PUSHBUTTON, 282, 176, 70, 13);
    t.Add(kButton, L"&Insert path", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 8, 194, 64, 15);
    t.Add(kButton, L"&cd there", kIdCd, WS_TABSTOP | BS_PUSHBUTTON, 76, 194, 56, 15);
    t.Add(kButton, L"New &session there", kIdSession, WS_TABSTOP | BS_PUSHBUTTON, 136, 194, 80, 15);
    t.Add(kButton, L"&Open", kIdOpen, WS_TABSTOP | BS_PUSHBUTTON, 8, 214, 64, 15);
    t.Add(kButton, L"Show in fo&lder", kIdShow, WS_TABSTOP | BS_PUSHBUTTON, 76, 214, 70, 15);
    t.Add(kButton, L"Co&py path", kIdCopy, WS_TABSTOP | BS_PUSHBUTTON, 150, 214, 66, 15);
    t.Add(kButton, L"Close", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 298, 214, 54, 15);
    g_window = CreateDialogIndirectParamW(plugin::Module(), t.get(), plugin::MainWindow(), DialogProc, 0);
    if (!g_window) return;
    plugin::Host()->AddDialog(plugin::Host()->host, g_window);
    SetWindowSubclass(Item(kIdQuery), QueryProc, 1, 0);
    SetColumns(Item(kIdResults), {{L"Name", 36}, {L"Folder", 64}});
    SendMessageW(Item(kIdResults), LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
    // In the middle of the monitor in use.
    MONITORINFO mi{sizeof(mi)};
    RECT r{};
    GetWindowRect(g_window, &r);
    if (GetMonitorInfoW(plugin::ActiveMonitor(), &mi)) {
        const RECT& w = mi.rcWork;
        SetWindowPos(g_window, HWND_TOP, w.left + (w.right - w.left - (r.right - r.left)) / 2,
                     w.top + (w.bottom - w.top - (r.bottom - r.top)) / 3, 0, 0, SWP_NOSIZE);
    }
    Search();  // says what to do, or that Everything isn't running
    ShowWindow(g_window, SW_SHOW);
    SetForegroundWindow(g_window);
    SetFocus(Item(kIdQuery));
}

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    return 1;
}

void Unload() {
    Close();
    plugin::Host() = nullptr;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand find{"find", "Find Files with Everything...", "ctrl+shift+j"};
    add(context, &find);
}

void RunCommand(const char* id) {
    if (std::string(id) == "find") Show();
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "everything",
    "Everything Search",
    "Finds files and folders by name across all drives with Everything (voidtools), which must be running, then puts "
    "the path in the terminal, changes to the folder, opens a session there, or opens the file. Ctrl+Shift+J.",
    "1.0",
    Load,
    nullptr,
    Unload,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    Commands,
    RunCommand,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
