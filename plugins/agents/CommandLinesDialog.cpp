#include "CommandLinesDialog.h"

#include <commctrl.h>

#include "Agents.h"
#include "DialogKit.h"
#include "Utf.h"
#include "GuardedProc.h"

#pragma comment(lib, "comctl32.lib")

namespace tn::agents {

namespace {

enum : WORD { kIdList = 400, kIdFlagsLabel, kIdFlags, kIdRunsLabel, kIdRuns };

struct Window {
    const std::vector<CommandLineEntry>& entries;
    std::map<std::string, std::string> flags;  // being edited; given back on OK
    HWND hwnd = nullptr;
    int row = -1;          // the entry being edited
    bool loading = false;  // putting an entry's flags in the box: not an edit

    HWND List() const { return GetDlgItem(hwnd, kIdList); }

    std::string Flags(const CommandLineEntry& e) const {
        const auto it = flags.find(e.group);
        return it == flags.end() ? std::string() : it->second;
    }

    std::string Line(const CommandLineEntry& e) const { return ComposeCommandLine(e.head, Flags(e), e.tail); }

    // The command lines as they now are, in the list and, for the entry being edited, whole in the box below.
    void Refresh() {
        for (size_t i = 0; i < entries.size(); ++i) {
            const std::wstring text = Utf8ToWide(Line(entries[i]));
            LVITEMW item{};
            item.iSubItem = 1;
            item.pszText = const_cast<wchar_t*>(text.c_str());
            SendMessageW(List(), LVM_SETITEMTEXTW, i, reinterpret_cast<LPARAM>(&item));
        }
        if (row >= 0) SetText(hwnd, kIdRuns, Line(entries[static_cast<size_t>(row)]));
    }

    void Load(int r) {
        if (r < 0 || r >= static_cast<int>(entries.size())) return;
        row = r;
        const CommandLineEntry& e = entries[static_cast<size_t>(r)];
        // An agent's copies (in Windows and in WSL) share its flags; a model or an agent you added has only its own.
        SetText(hwnd, kIdFlagsLabel, "&Flags for " + (e.group == e.profileId ? e.name : "every " + e.groupName) + ":");
        loading = true;
        SetText(hwnd, kIdFlags, Flags(e));
        loading = false;
        Refresh();
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SetColumns(List(), {{L"Name", 32}, {L"Command line", 68}});
        for (size_t i = 0; i < entries.size(); ++i)
            SetRow(List(), static_cast<int>(i), {Utf8ToWide(entries[i].name), Utf8ToWide(Line(entries[i]))});
        if (!entries.empty()) {
            SelectRow(List(), 0, static_cast<int>(entries.size()));
            Load(0);
        } else {
            for (const WORD id : {kIdFlags, kIdRuns}) EnableWindow(GetDlgItem(hwnd, id), FALSE);
            SetText(hwnd, kIdFlagsLabel, "No agents or models are installed.");
        }
    }

    void OnEdit() {
        if (loading || row < 0) return;
        const std::string& key = entries[static_cast<size_t>(row)].group;
        const std::string text = CleanFlags(GetText(hwnd, kIdFlags));
        if (text.empty()) flags.erase(key);
        else flags[key] = text;
        Refresh();
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<Window*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* hdr = reinterpret_cast<const NMHDR*>(lParam);
            if (hdr->idFrom == kIdList && hdr->code == LVN_ITEMCHANGED) {
                const auto* change = reinterpret_cast<const NMLISTVIEW*>(lParam);
                if ((change->uNewState & LVIS_SELECTED) && !(change->uOldState & LVIS_SELECTED)) self->Load(change->iItem);
            }
            return FALSE;
        }
        if (msg != WM_COMMAND) return FALSE;
        const WORD id = LOWORD(wParam);
        if (id == kIdFlags && HIWORD(wParam) == EN_CHANGE) {
            self->OnEdit();
            return TRUE;
        }
        if (id == IDOK || id == IDCANCEL) {
            EndDialog(hwnd, id);
            return TRUE;
        }
        return FALSE;
    }
};

}  // namespace

bool EditCommandLines(HWND owner, const std::vector<CommandLineEntry>& entries, std::map<std::string, std::string>& flags) {
    Window w{entries, flags};
    TemplateBuilder t(L"AI Agents: Command Lines", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0,
                      440, 290);
    t.Add(kStatic, L"What each agent and model runs. Choose one to change its flags.", kNoId, SS_LEFT, 10, 8, 420, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList, WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 10, 20,
          420, 110);
    // Several lines without ES_WANTRETURN: long text wraps, pasted line breaks don't cut the flags short (CleanFlags
    // makes them spaces), and Enter still presses OK.
    t.Add(kStatic, L"", kIdFlagsLabel, SS_LEFT | SS_ENDELLIPSIS, 10, 138, 420, 9);
    t.Add(kEditBox, L"", kIdFlags, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL, 10, 149, 420, 34,
          WS_EX_CLIENTEDGE);
    // To read to its end and copy from, not to edit.
    t.Add(kStatic, L"&Runs:", kIdRunsLabel, SS_LEFT, 10, 191, 420, 9);
    t.Add(kEditBox, L"", kIdRuns, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY, 10, 202, 420, 34,
          WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"Changes apply to sessions opened from now on. The AI Assistant looks for llama.cpp's server on ports 9931 "
                   L"and 8080: on another, put its address in the AI Assistant's settings.",
          kNoId, SS_LEFT, 10, 244, 420, 18);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 318, 268, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 376, 268, 54, 15);
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&EditCommandLines), &module);
    if (DialogBoxIndirectParamW(module, t.get(), owner, GuardedDialogProc<Window::Proc>, reinterpret_cast<LPARAM>(&w)) != IDOK) return false;
    flags = w.flags;
    return true;
}

}  // namespace tn::agents
