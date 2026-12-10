// The Serial Ports window: the saved configurations, and the box for editing one.
#include "SerialDialog.h"

#include "DialogKit.h"

#include <algorithm>
#include <cstdlib>

#include "SerialPorts.h"
#include "Timezone.h"
#include "Utf.h"

namespace tn {

namespace {

enum : WORD {
    kIdName = 140,
    kIdPortName = 180, kIdBaud, kIdDataBits, kIdParity, kIdStopBits, kIdFlow, kIdNewline, kIdCharDelay, kIdLineDelay,
    kIdEcho, kIdProduction, kIdTimezone,
    kIdList = 300, kIdAdd, kIdEdit, kIdRemove,
};

constexpr const wchar_t* kAskPort = L"Ask each time";

struct Choice {
    const wchar_t* text;
    const char* value;
};
constexpr Choice kDataBitsChoices[] = {{L"5", "5"}, {L"6", "6"}, {L"7", "7"}, {L"8", "8"}};
constexpr Choice kParityChoices[] = {
    {L"None", "none"}, {L"Odd", "odd"}, {L"Even", "even"}, {L"Mark", "mark"}, {L"Space", "space"}};
constexpr Choice kStopBitsChoices[] = {{L"1", "1"}, {L"1.5", "1.5"}, {L"2", "2"}};
constexpr Choice kFlowChoices[] = {
    {L"None", "none"}, {L"XON/XOFF", "xonxoff"}, {L"RTS/CTS", "rtscts"}, {L"DTR/DSR", "dtrdsr"}};
constexpr Choice kNewlineChoices[] = {{L"CR", "cr"}, {L"LF", "lf"}, {L"CR LF", "crlf"}};

template <size_t N>
void FillChoices(HWND hwnd, int id, const Choice (&choices)[N], const std::string& value) {
    for (size_t i = 0; i < N; ++i) {
        SendDlgItemMessageW(hwnd, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choices[i].text));
        if (value == choices[i].value) SendDlgItemMessageW(hwnd, id, CB_SETCURSEL, i, 0);
    }
}

template <size_t N>
std::string GetChoice(HWND hwnd, int id, const Choice (&choices)[N]) {
    const LRESULT i = SendDlgItemMessageW(hwnd, id, CB_GETCURSEL, 0, 0);
    return i >= 0 && i < static_cast<LRESULT>(N) ? choices[i].value : std::string();
}

// The modal dialog for one serial configuration.
struct SerialEditor {
    SerialPreset preset;
    const std::vector<SerialPreset>* all = nullptr;
    int index = -1;  // the configuration's position in `all`, or -1 when adding
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Serial Port" : L"Edit Serial Port",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 244, 214);
        const DWORD list = WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, edit = WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL;
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 50, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 64, 10, 170, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 10, 30, 50, 9);
        t.Add(kComboBox, L"", kIdPortName, edit, 64, 28, 170, 120);
        t.Add(kStatic, L"&Speed (baud):", kNoId, SS_LEFT, 10, 50, 52, 9);
        t.Add(kComboBox, L"", kIdBaud, edit, 64, 48, 56, 120);
        t.Add(kStatic, L"&Data bits:", kNoId, SS_LEFT, 130, 50, 48, 9);
        t.Add(kComboBox, L"", kIdDataBits, list, 180, 48, 54, 80);
        t.Add(kStatic, L"P&arity:", kNoId, SS_LEFT, 10, 68, 50, 9);
        t.Add(kComboBox, L"", kIdParity, list, 64, 66, 56, 80);
        t.Add(kStatic, L"S&top bits:", kNoId, SS_LEFT, 130, 68, 48, 9);
        t.Add(kComboBox, L"", kIdStopBits, list, 180, 66, 54, 80);
        t.Add(kStatic, L"&Flow control:", kNoId, SS_LEFT, 10, 86, 52, 9);
        t.Add(kComboBox, L"", kIdFlow, list, 64, 84, 56, 80);
        t.Add(kStatic, L"&Enter sends:", kNoId, SS_LEFT, 130, 86, 48, 9);
        t.Add(kComboBox, L"", kIdNewline, list, 180, 84, 54, 80);
        t.Add(kStatic, L"Delay per &character:", kNoId, SS_LEFT, 10, 108, 70, 9);
        t.Add(kEditBox, L"", kIdCharDelay, WS_TABSTOP | ES_NUMBER, 86, 106, 34, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"ms,  per &line:", kNoId, SS_LEFT, 126, 108, 50, 9);
        t.Add(kEditBox, L"", kIdLineDelay, WS_TABSTOP | ES_NUMBER, 180, 106, 34, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"ms", kNoId, SS_LEFT, 218, 108, 16, 9);
        t.Add(kButton, L"S&how what is typed (local echo)", kIdEcho, WS_TABSTOP | BS_AUTOCHECKBOX, 10, 128, 220, 11);
        t.Add(kStatic, L"Time&zone:", kNoId, SS_LEFT, 10, 146, 50, 9);
        t.Add(kComboBox, L"", kIdTimezone, edit, 64, 144, 170, 120);
        t.Add(kButton, L"P&roduction system (show warning banner)", kIdProduction, WS_TABSTOP | BS_AUTOCHECKBOX,
              10, 164, 220, 11);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 122, 190, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 180, 190, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, Proc,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            reinterpret_cast<SerialEditor*>(lParam)->hwnd = hwnd;
            reinterpret_cast<SerialEditor*>(lParam)->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<SerialEditor*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK) self->OnOk();
        else if (LOWORD(wParam) == IDCANCEL) EndDialog(hwnd, IDCANCEL);
        else return FALSE;
        return TRUE;
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        const SerialSettings& s = preset.serial;
        SetText(hwnd, kIdName, preset.name);
        auto addPort = [&](const std::wstring& text) {
            SendDlgItemMessageW(hwnd, kIdPortName, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        };
        addPort(kAskPort);
        std::wstring current = s.port.empty() ? kAskPort : Utf8ToWide(s.port);
        for (const auto& port : EnumerateSerialPorts()) {
            const std::wstring text = Utf8ToWide(port.description.empty() ? port.name : port.name + " - " + port.description);
            addPort(text);
            if (port.name == s.port) current = text;
        }
        SetDlgItemTextW(hwnd, kIdPortName, current.c_str());
        for (const wchar_t* baud : {L"300", L"1200", L"2400", L"4800", L"9600", L"19200", L"38400", L"57600", L"115200",
                                    L"230400", L"460800", L"921600"})
            SendDlgItemMessageW(hwnd, kIdBaud, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(baud));
        SetText(hwnd, kIdBaud, std::to_string(s.baudRate));
        FillChoices(hwnd, kIdDataBits, kDataBitsChoices, std::to_string(s.dataBits));
        FillChoices(hwnd, kIdParity, kParityChoices, s.parity);
        FillChoices(hwnd, kIdStopBits, kStopBitsChoices, s.stopBits);
        FillChoices(hwnd, kIdFlow, kFlowChoices, s.flowControl);
        FillChoices(hwnd, kIdNewline, kNewlineChoices, s.newline);
        for (int id : {kIdCharDelay, kIdLineDelay}) SendDlgItemMessageW(hwnd, id, EM_LIMITTEXT, 5, 0);
        SetText(hwnd, kIdCharDelay, std::to_string(s.charDelayMs));
        SetText(hwnd, kIdLineDelay, std::to_string(s.lineDelayMs));
        CheckDlgButton(hwnd, kIdEcho, s.localEcho ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hwnd, kIdProduction, preset.production ? BST_CHECKED : BST_UNCHECKED);
        for (const std::string& tz : CommonTimezones())
            SendDlgItemMessageW(hwnd, kIdTimezone, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(tz).c_str()));
        SetText(hwnd, kIdTimezone, preset.timezone);
    }

    void OnOk() {
        SerialPreset p;
        SerialSettings& s = p.serial;
        p.name = GetText(hwnd, kIdName);
        s.port = GetText(hwnd, kIdPortName);
        if (s.port == WideToUtf8(kAskPort)) s.port.clear();
        else s.port = s.port.substr(0, s.port.find(' '));  // without the description
        std::transform(s.port.begin(), s.port.end(), s.port.begin(),
                       [](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); });
        s.baudRate = std::atoi(GetText(hwnd, kIdBaud).c_str());
        s.dataBits = std::atoi(GetChoice(hwnd, kIdDataBits, kDataBitsChoices).c_str());
        s.parity = GetChoice(hwnd, kIdParity, kParityChoices);
        s.stopBits = GetChoice(hwnd, kIdStopBits, kStopBitsChoices);
        s.flowControl = GetChoice(hwnd, kIdFlow, kFlowChoices);
        s.newline = GetChoice(hwnd, kIdNewline, kNewlineChoices);
        s.charDelayMs = std::atoi(GetText(hwnd, kIdCharDelay).c_str());
        s.lineDelayMs = std::atoi(GetText(hwnd, kIdLineDelay).c_str());
        s.localEcho = IsDlgButtonChecked(hwnd, kIdEcho) == BST_CHECKED;
        p.production = IsDlgButtonChecked(hwnd, kIdProduction) == BST_CHECKED;
        p.timezone = GetText(hwnd, kIdTimezone);
        std::string error = ValidateSerial(p);
        for (size_t i = 0; error.empty() && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].name == p.name)
                error = "There is already a serial port called \"" + p.name + "\".";
        }
        if (!error.empty()) {
            MessageBoxW(hwnd, Utf8ToWide(error).c_str(), L"Termi-nous", MB_ICONWARNING);
            return;
        }
        preset = p;
        EndDialog(hwnd, IDOK);
    }
};

// The list of configurations.
struct ListDialog {
    std::vector<SerialPreset> presets;
    HWND hwnd = nullptr;
    int startEditing = -2;  // -1 adds one at once

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<ListDialog*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<ListDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_NOTIFY) {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom != kIdList) return FALSE;
            if (n->code == LVN_ITEMCHANGED) self->UpdateButtons();
            else if (n->code == NM_DBLCLK && self->Selected() >= 0) self->Edit(self->Selected());
            else if (n->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE) self->Remove();
            return TRUE;
        }
        if (msg == kMsgStart) {
            self->Edit(self->startEditing);
            return TRUE;
        }
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdAdd: self->Edit(-1); return TRUE;
            case kIdEdit:
                if (self->Selected() >= 0) self->Edit(self->Selected());
                return TRUE;
            case kIdRemove: self->Remove(); return TRUE;
            case IDOK: EndDialog(hwnd, IDOK); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }
    static constexpr UINT kMsgStart = WM_APP + 1;

    HWND List() const { return GetDlgItem(hwnd, kIdList); }
    int Selected() const {
        return static_cast<int>(SendMessageW(List(), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    }
    void OnInit() {
        CenterOnOwner(hwnd);
        SetColumns(List(), {{L"Name", 42}, {L"Port", 28}, {L"Settings", 30}});
        Fill(0);
        if (startEditing != -2) PostMessageW(hwnd, kMsgStart, 0, 0);
    }
    void Fill(int selected) {
        HWND list = List();
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < presets.size(); ++i) {
            const SerialPreset& p = presets[i];
            SetRow(list, static_cast<int>(i),
                   {Utf8ToWide(p.name), p.serial.port.empty() ? std::wstring(kAskPort) : Utf8ToWide(p.serial.port),
                    Utf8ToWide(DescribeSerial(p.serial))});
        }
        SelectRow(list, selected, static_cast<int>(presets.size()));
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        UpdateButtons();
    }
    void UpdateButtons() {
        const bool any = Selected() >= 0;
        EnableWindow(GetDlgItem(hwnd, kIdEdit), any);
        EnableWindow(GetDlgItem(hwnd, kIdRemove), any);
    }
    void Edit(int index) {
        if (index >= static_cast<int>(presets.size())) return;
        SerialEditor editor;
        editor.all = &presets;
        editor.index = index;
        if (index >= 0) editor.preset = presets[static_cast<size_t>(index)];
        if (!editor.Run(hwnd)) return;
        if (index >= 0) {
            presets[static_cast<size_t>(index)] = editor.preset;
        } else {
            presets.push_back(editor.preset);
            index = static_cast<int>(presets.size()) - 1;
        }
        Fill(index);
    }
    void Remove() {
        const int index = Selected();
        if (index < 0 || index >= static_cast<int>(presets.size())) return;
        presets.erase(presets.begin() + index);
        Fill(index);
    }
};

}  // namespace

bool EditSerialPresets(HWND owner, std::vector<SerialPreset>& presets, bool addOne) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    ListDialog d;
    d.presets = presets;
    d.startEditing = addOne ? -1 : -2;
    TemplateBuilder t(L"Serial Ports", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 270, 196);
    t.Add(kStatic, L"Saved serial &ports:", kNoId, SS_LEFT, 8, 8, 180, 9);
    t.Add(WC_LISTVIEWW, L"", kIdList,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 19, 190, 140);
    t.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 206, 19, 56, 15);
    t.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 206, 38, 56, 15);
    t.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 206, 57, 56, 15);
    t.Add(kStatic, L"Without a fixed port, you choose one each time you open a session.", kNoId, SS_LEFT, 8, 162, 254, 9);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 150, 176, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 208, 176, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, ListDialog::Proc,
                                reinterpret_cast<LPARAM>(&d)) != IDOK)
        return false;
    presets = d.presets;
    return true;
}

}  // namespace tn
