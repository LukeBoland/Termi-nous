#include "CustomAgentsDialog.h"

#include <commctrl.h>
#include <commdlg.h>

#include "DialogKit.h"
#include "Utf.h"
#include "GuardedProc.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")

namespace tn::agents {

namespace {

HMODULE ThisModule() {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&ThisModule), &module);
    return module;
}

// --- Adding or changing one

enum : WORD { kIdName = 500, kIdPath, kIdBrowse, kIdOptions, kIdFolder, kIdPreview };

struct EditWindow {
    CustomAgent& agent;
    const std::vector<CustomAgent>& others;
    const AgentPreview& preview;
    std::wstring title;
    HWND hwnd = nullptr;

    CustomAgent FromBoxes() const {
        CustomAgent a = agent;
        a.name = GetText(hwnd, kIdName);
        a.path = GetText(hwnd, kIdPath);
        a.options = GetText(hwnd, kIdOptions);
        a.chooseFolder = IsDlgButtonChecked(hwnd, kIdFolder) == BST_CHECKED;
        return a;
    }

    void ShowPreview() {
        CustomAgent a = FromBoxes();
        CheckCustomAgent(a, others);  // tidied, as it will be run
        SetText(hwnd, kIdPreview, a.path.empty() ? std::string() : preview(a));
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SetText(hwnd, kIdName, agent.name);
        SetText(hwnd, kIdPath, agent.path);
        SetText(hwnd, kIdOptions, agent.options);
        CheckDlgButton(hwnd, kIdFolder, agent.chooseFolder ? BST_CHECKED : BST_UNCHECKED);
        ShowPreview();
    }

    void OnBrowse() {
        std::wstring path(32768, L'\0');
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = L"Programs and scripts (*.exe, *.com, *.cmd, *.bat)\0*.exe;*.com;*.cmd;*.bat\0All files\0*.*\0";
        ofn.lpstrFile = path.data();
        ofn.nMaxFile = static_cast<DWORD>(path.size());
        ofn.lpstrTitle = L"Choose the agent's program";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) SetDlgItemTextW(hwnd, kIdPath, path.c_str());
    }

    void OnOk() {
        CustomAgent a = FromBoxes();
        CustomAgentField field = CustomAgentField::Name;
        const std::string problem = CheckCustomAgent(a, others, &field);
        if (!problem.empty()) {
            MessageBoxW(hwnd, Utf8ToWide(problem).c_str(), title.c_str(), MB_OK | MB_ICONWARNING);
            const WORD box = field == CustomAgentField::Options ? kIdOptions
                             : field == CustomAgentField::Path  ? kIdPath
                                                                : kIdName;
            SetFocus(GetDlgItem(hwnd, box));
            SendDlgItemMessageW(hwnd, box, EM_SETSEL, 0, -1);
            return;
        }
        agent = a;
        EndDialog(hwnd, IDOK);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<EditWindow*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<EditWindow*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        const WORD id = LOWORD(wParam);
        if ((id == kIdName || id == kIdPath || id == kIdOptions) && HIWORD(wParam) == EN_CHANGE) {
            self->ShowPreview();
            return TRUE;
        }
        if (id == kIdFolder) return TRUE;
        if (id == kIdBrowse) {
            self->OnBrowse();
            return TRUE;
        }
        if (id == IDOK) {
            self->OnOk();
            return TRUE;
        }
        if (id == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
};

// --- Your agents

enum : WORD { kIdList = 520, kIdAdd, kIdEdit, kIdRemove };

struct ListWindow {
    std::vector<CustomAgent> agents;  // being edited; given back on OK
    const AgentPreview& preview;
    HWND hwnd = nullptr;

    HWND List() const { return GetDlgItem(hwnd, kIdList); }

    int Selected() const { return static_cast<int>(SendMessageW(List(), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED)); }

    void Fill(int select) {
        SendMessageW(List(), LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < agents.size(); ++i)
            SetRow(List(), static_cast<int>(i),
                   {Utf8ToWide(agents[i].name), Utf8ToWide(agents[i].path), Utf8ToWide(agents[i].options)});
        if (select >= static_cast<int>(agents.size())) select = static_cast<int>(agents.size()) - 1;
        if (select >= 0) SelectRow(List(), select, static_cast<int>(agents.size()));
        Enable();
    }

    void Enable() {
        const bool any = Selected() >= 0;
        EnableWindow(GetDlgItem(hwnd, kIdEdit), any);
        EnableWindow(GetDlgItem(hwnd, kIdRemove), any);
    }

    // The rest of them, for checking one's name against.
    std::vector<CustomAgent> Others(int except) const {
        std::vector<CustomAgent> out;
        for (size_t i = 0; i < agents.size(); ++i)
            if (static_cast<int>(i) != except) out.push_back(agents[i]);
        return out;
    }

    void OnAdd() {
        CustomAgent a;
        if (!EditCustomAgent(hwnd, a, agents, preview)) return;
        std::vector<std::string> taken;
        for (const CustomAgent& o : agents) taken.push_back(o.id);
        a.id = NewCustomAgentId(a.name, taken);
        agents.push_back(a);
        Fill(static_cast<int>(agents.size()) - 1);
    }

    void OnEdit() {
        const int row = Selected();
        if (row < 0) return;
        CustomAgent a = agents[static_cast<size_t>(row)];
        if (!EditCustomAgent(hwnd, a, Others(row), preview)) return;
        agents[static_cast<size_t>(row)] = a;
        Fill(row);
    }

    void OnRemove() {
        const int row = Selected();
        if (row < 0) return;
        agents.erase(agents.begin() + row);
        Fill(row);
        SetFocus(List());
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<ListWindow*>(lParam);
            self->hwnd = hwnd;
            CenterOnOwner(hwnd);
            SetColumns(self->List(), {{L"Name", 28}, {L"Program", 47}, {L"Options", 25}});
            self->Fill(0);
            return TRUE;
        }
        auto* self = reinterpret_cast<ListWindow*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* hdr = reinterpret_cast<const NMHDR*>(lParam);
            if (hdr->idFrom == kIdList && hdr->code == LVN_ITEMCHANGED) self->Enable();
            if (hdr->idFrom == kIdList && hdr->code == NM_DBLCLK) self->OnEdit();
            return FALSE;
        }
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdAdd: self->OnAdd(); return TRUE;
            case kIdEdit: self->OnEdit(); return TRUE;
            case kIdRemove: self->OnRemove(); return TRUE;
            case IDOK:
            case IDCANCEL: EndDialog(hwnd, LOWORD(wParam)); return TRUE;
            default: return FALSE;
        }
    }
};

}  // namespace

bool EditCustomAgent(HWND owner, CustomAgent& a, const std::vector<CustomAgent>& others, const AgentPreview& preview) {
    const std::wstring title = a.id.empty() ? L"AI Agents: Add an Agent" : L"AI Agents: Change " + Utf8ToWide(a.name);
    EditWindow w{a, others, preview, title};
    TemplateBuilder t(title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 340, 176);
    t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 10, 56, 9);
    t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 70, 8, 260, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"&Program:", kNoId, SS_LEFT, 10, 28, 56, 9);
    t.Add(kEditBox, L"", kIdPath, WS_TABSTOP | ES_AUTOHSCROLL, 70, 26, 204, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"&Browse...", kIdBrowse, WS_TABSTOP | BS_PUSHBUTTON, 278, 25, 52, 15);
    t.Add(kStatic, L"&Options:", kNoId, SS_LEFT, 10, 46, 56, 9);
    t.Add(kEditBox, L"", kIdOptions, WS_TABSTOP | ES_AUTOHSCROLL, 70, 44, 260, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic,
          L"The program's path, or its name if it is on the PATH: a program (.exe, .com) or a script (.cmd, .bat). The "
          L"options are given to it each time it starts.",
          kNoId, SS_LEFT, 70, 61, 260, 18);
    t.Add(kButton, L"&Ask for a project folder to start it in", kIdFolder, WS_TABSTOP | BS_AUTOCHECKBOX, 70, 82, 260, 11);
    t.Add(kStatic, L"It runs:", kNoId, SS_LEFT, 10, 100, 56, 9);
    // Text to select and scroll, like the command lines window's.
    t.Add(kEditBox, L"", kIdPreview, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY, 10, 111, 320, 34,
          WS_EX_CLIENTEDGE);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 218, 154, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 276, 154, 54, 15);
    return DialogBoxIndirectParamW(ThisModule(), t.get(), owner, GuardedDialogProc<EditWindow::Proc>, reinterpret_cast<LPARAM>(&w)) == IDOK;
}

bool ManageCustomAgents(HWND owner, std::vector<CustomAgent>& agents, const AgentPreview& preview) {
    ListWindow w{agents, preview};
    TemplateBuilder t(L"AI Agents: Your Agents", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 380,
                      206);
    t.Add(kStatic, L"Agents you added to the AI Agents tab. Their flags and command lines are in Command lines and flags.",
          kNoId, SS_LEFT, 10, 8, 360, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList, WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 10, 20,
          360, 130);
    t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 10, 156, 54, 15);
    t.Add(kButton, L"&Change...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 68, 156, 54, 15);
    t.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 126, 156, 54, 15);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 258, 182, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 316, 182, 54, 15);
    if (DialogBoxIndirectParamW(ThisModule(), t.get(), owner, GuardedDialogProc<ListWindow::Proc>, reinterpret_cast<LPARAM>(&w)) != IDOK)
        return false;
    agents = w.agents;
    return true;
}

}  // namespace tn::agents
