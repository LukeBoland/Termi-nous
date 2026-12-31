#include "CommandLinesDialog.h"

#include <commctrl.h>

#include "Agents.h"
#include "DialogKit.h"
#include "Utf.h"
#include "GuardedProc.h"

#pragma comment(lib, "comctl32.lib")

namespace tn::agents {

namespace {

enum : WORD {
    kIdList = 400,
    kIdFlagsLabel,
    kIdFlags,
    kIdOwnLabel,
    kIdOwn,
    kIdDefault,
    kIdStatus
};

struct Window {
    const std::vector<CommandLineEntry>& entries;
    std::map<std::string, std::string> flags, lines;  // being edited; given back on OK
    HWND hwnd = nullptr;
    int row = -1;          // the entry being edited
    bool loading = false;  // putting an entry's text in the boxes: not an edit

    HWND List() const { return GetDlgItem(hwnd, kIdList); }

    std::string Find(const std::map<std::string, std::string>& map, const std::string& key) const {
        const auto it = map.find(key);
        return it == map.end() ? std::string() : it->second;
    }

    bool HasOwnLine(const CommandLineEntry& e) const { return !CleanFlags(Find(lines, e.profileId)).empty(); }

    std::string DefaultLine(const CommandLineEntry& e) const {
        return ComposeCommandLine(e.head, Find(flags, e.group), e.tail);
    }

    std::string Line(const CommandLineEntry& e) const {
        const std::string own = CleanFlags(Find(lines, e.profileId));
        return own.empty() ? DefaultLine(e) : own;
    }

    // The list's command lines as they now are.
    void Refresh() {
        for (size_t i = 0; i < entries.size(); ++i) {
            const std::wstring text = Utf8ToWide(Line(entries[i]));
            LVITEMW item{};
            item.iSubItem = 1;
            item.pszText = const_cast<wchar_t*>(text.c_str());
            SendMessageW(List(), LVM_SETITEMTEXTW, i, reinterpret_cast<LPARAM>(&item));
        }
    }

    // The command line box holds the line the entry runs, as text to select and scroll through: its own if it
    // has one, else the default with its flags.
    void ShowLine() {
        if (row < 0) return;
        loading = true;
        SetText(hwnd, kIdOwn, Line(entries[static_cast<size_t>(row)]));
        loading = false;
    }

    // Labels, status note and enabled states: when an entry has a command line of its own, the flags box is disabled
    // and marked ignored, so that nothing is typed there to no effect.
    void UpdateState() {
        if (row < 0) return;
        const CommandLineEntry& e = entries[static_cast<size_t>(row)];
        const bool hasOwn = HasOwnLine(e);
        // An agent's copies (in Windows and in WSL) share its flags; a model or an agent you added has only its own.
        const std::string whose = "&Flags for " + (e.group == e.profileId ? e.name : "every " + e.groupName);
        SetText(hwnd, kIdFlagsLabel, whose + (hasOwn ? " (ignored: this entry has a command line of its own):" : ":"));
        SetText(hwnd, kIdOwnLabel, "&Command line for " + e.name + (hasOwn ? " (its own):" : " (edit only to replace the whole command line):"));
        SetText(hwnd, kIdStatus, hasOwn ? "This entry has a command line of its own, so its flags are ignored. Use default goes back to them."
                                        : "Using the default command line, with any flags above.");
        auto setEnabled = [&](WORD id, bool on) {
            HWND ctrl = GetDlgItem(hwnd, id);
            if (!on && GetFocus() == ctrl) SetFocus(GetDlgItem(hwnd, kIdOwn));
            EnableWindow(ctrl, on);
        };
        setEnabled(kIdFlags, !hasOwn);
        setEnabled(kIdDefault, hasOwn);
    }

    void Load(int r) {
        if (r < 0 || r >= static_cast<int>(entries.size())) return;
        row = r;
        const CommandLineEntry& e = entries[static_cast<size_t>(r)];
        loading = true;
        SetText(hwnd, kIdFlags, Find(flags, e.group));
        loading = false;
        ShowLine();
        UpdateState();
        Refresh();
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SetColumns(List(), {{L"Name", 32}, {L"Command line", 68}});
        for (size_t i = 0; i < entries.size(); ++i)
            SetRow(List(), static_cast<int>(i), {Utf8ToWide(entries[i].name), Utf8ToWide(Line(entries[i]))});
        const bool any = !entries.empty();
        for (const WORD id : {kIdFlags, kIdOwn, kIdDefault}) EnableWindow(GetDlgItem(hwnd, id), any);
        if (any) {
            SelectRow(List(), 0, static_cast<int>(entries.size()));
            Load(0);
        } else {
            SetText(hwnd, kIdFlagsLabel, "No agents or models are installed.");
        }
    }

    void OnEdit(WORD id) {
        if (loading || row < 0) return;
        const CommandLineEntry& e = entries[static_cast<size_t>(row)];
        std::map<std::string, std::string>& map = id == kIdFlags ? flags : lines;
        const std::string& key = id == kIdFlags ? e.group : e.profileId;
        const std::string text = GetText(hwnd, id);
        // A command line that is the default, or none, is no line of its own: the default follows the flags.
        const bool none = CleanFlags(text).empty() || (id == kIdOwn && CleanFlags(text) == DefaultLine(e));
        if (none) map.erase(key);
        else map[key] = text;
        if (id != kIdOwn && !HasOwnLine(e)) ShowLine();
        if (id == kIdOwn) UpdateState();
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
        if ((id == kIdFlags || id == kIdOwn) && HIWORD(wParam) == EN_CHANGE) {
            self->OnEdit(id);
            return TRUE;
        }
        if (id == kIdDefault) {
            if (self->row >= 0) self->lines.erase(self->entries[static_cast<size_t>(self->row)].profileId);
            self->ShowLine();
            self->UpdateState();
            self->Refresh();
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

bool EditCommandLines(HWND owner, const std::vector<CommandLineEntry>& entries, std::map<std::string, std::string>& flags,
                      std::map<std::string, std::string>& lines) {
    Window w{entries, flags, lines};
    TemplateBuilder t(L"AI Agents: Command Lines", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0,
                      440, 293);
    t.Add(kStatic, L"What each agent and model runs. Choose one to change its flags or its command line.", kNoId,
          SS_LEFT, 10, 8, 420, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList, WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 10, 20,
          420, 110);
    t.Add(kStatic, L"", kIdFlagsLabel, SS_LEFT | SS_ENDELLIPSIS, 10, 138, 420, 9);
    // Multi-line without ES_WANTRETURN: long flags wrap, pasted line breaks aren't truncated (CleanFlags turns them
    // into spaces), and Enter still presses OK.
    t.Add(kEditBox, L"", kIdFlags, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL, 10, 149, 420, 24,
          WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"", kIdOwnLabel, SS_LEFT | SS_ENDELLIPSIS, 10, 181, 420, 9);
    // Several lines, wrapped, with a scroll bar: a long command line can be read to its end and any part selected.
    // (Enter still presses OK; line breaks pasted in become spaces.)
    t.Add(kEditBox, L"", kIdOwn, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL, 10, 192, 360, 34,
          WS_EX_CLIENTEDGE);
    t.Add(kButton, L"Use &default", kIdDefault, WS_TABSTOP | BS_PUSHBUTTON, 376, 192, 54, 15);
    t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_ENDELLIPSIS, 10, 232, 420, 9);
    t.Add(kStatic, L"Changes apply to sessions opened from now on. A llama.cpp server on another port than 8080 needs its "
                   L"address in the AI Assistant's settings.",
          kNoId, SS_LEFT, 10, 246, 420, 18);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 318, 271, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 376, 271, 54, 15);
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&EditCommandLines), &module);
    if (DialogBoxIndirectParamW(module, t.get(), owner, GuardedDialogProc<Window::Proc>, reinterpret_cast<LPARAM>(&w)) != IDOK) return false;
    auto cleanMap = [](const std::map<std::string, std::string>& in) {
        std::map<std::string, std::string> out;
        for (const auto& [k, v] : in)
            if (const std::string c = CleanFlags(v); !c.empty()) out[k] = c;
        return out;
    };
    flags = cleanMap(w.flags);
    lines = cleanMap(w.lines);
    return true;
}

}  // namespace tn::agents
