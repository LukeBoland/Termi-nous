#include "CommandLinesDialog.h"

#include <commctrl.h>

#include "Agents.h"
#include "DialogKit.h"
#include "Utf.h"

#pragma comment(lib, "comctl32.lib")

namespace tn::agents {

namespace {

enum : WORD { kIdList = 400, kIdFlagsLabel, kIdFlags, kIdOwnLabel, kIdOwn, kIdDefault };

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

    std::string DefaultLine(const CommandLineEntry& e) const { return ComposeCommandLine(e.head, Find(flags, e.group), e.tail); }

    std::string Line(const CommandLineEntry& e) const {
        const std::string own = CleanFlags(Find(lines, e.profileId));
        return own.empty() ? DefaultLine(e) : own;
    }

    // The list's command lines as they now are, and the hint in the box for one's own.
    void Refresh() {
        for (size_t i = 0; i < entries.size(); ++i) {
            const std::wstring text = Utf8ToWide(Line(entries[i]));
            LVITEMW item{};
            item.iSubItem = 1;
            item.pszText = const_cast<wchar_t*>(text.c_str());
            SendMessageW(List(), LVM_SETITEMTEXTW, i, reinterpret_cast<LPARAM>(&item));
        }
        if (row >= 0)
            SendDlgItemMessageW(hwnd, kIdOwn, EM_SETCUEBANNER, TRUE,
                                reinterpret_cast<LPARAM>(Utf8ToWide(DefaultLine(entries[static_cast<size_t>(row)])).c_str()));
    }

    void Load(int r) {
        if (r < 0 || r >= static_cast<int>(entries.size())) return;
        row = r;
        const CommandLineEntry& e = entries[static_cast<size_t>(r)];
        loading = true;
        SetText(hwnd, kIdFlagsLabel, "&Flags for every one of " + e.groupName + ", added to each command line:");
        SetText(hwnd, kIdFlags, Find(flags, e.group));
        SetText(hwnd, kIdOwnLabel, "&Command line for " + e.name + " only (empty: the default above, with those flags):");
        SetText(hwnd, kIdOwn, Find(lines, e.profileId));
        loading = false;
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
        if (CleanFlags(text).empty()) map.erase(key);
        else map[key] = text;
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
            SetDlgItemTextW(hwnd, kIdOwn, L"");  // EN_CHANGE forgets it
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
                      440, 262);
    t.Add(kStatic, L"What each agent and model runs. Choose one to change its flags or its command line.", kNoId,
          SS_LEFT, 10, 8, 420, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList, WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 10, 20,
          420, 124);
    t.Add(kStatic, L"", kIdFlagsLabel, SS_LEFT | SS_ENDELLIPSIS, 10, 152, 420, 9);
    t.Add(kEditBox, L"", kIdFlags, WS_TABSTOP | ES_AUTOHSCROLL, 10, 163, 420, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"", kIdOwnLabel, SS_LEFT | SS_ENDELLIPSIS, 10, 184, 420, 9);
    t.Add(kEditBox, L"", kIdOwn, WS_TABSTOP | ES_AUTOHSCROLL, 10, 195, 360, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"Use &default", kIdDefault, WS_TABSTOP | BS_PUSHBUTTON, 376, 194, 54, 15);
    t.Add(kStatic, L"Changes apply to sessions opened from now on. A llama.cpp server on another port than 8080 needs its "
                   L"address in the AI Assistant's settings.",
          kNoId, SS_LEFT, 10, 216, 420, 18);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 318, 240, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 376, 240, 54, 15);
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&EditCommandLines), &module);
    if (DialogBoxIndirectParamW(module, t.get(), owner, Window::Proc, reinterpret_cast<LPARAM>(&w)) != IDOK) return false;
    flags = w.flags;
    lines = w.lines;
    return true;
}

}  // namespace tn::agents
