#include "SettingsDialog.h"

#include <commctrl.h>
#include <commdlg.h>
#include <uxtheme.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "DialogKit.h"
#include "SerialPorts.h"
#include "Utf.h"

// Themed controls.
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace tn {

namespace {

enum : WORD {
    kIdTabs = 90,
    kIdList = 100, kIdUp, kIdDown, kIdAutoHide, kIdFocused, kIdPointer, kIdTerminal,
    kIdHosts = 120, kIdAdd, kIdEdit, kIdRemove,
    kIdShortcuts = 200, kIdCapture, kIdClear, kIdDefault, kIdResetAll,
    kIdPlugins = 210, kIdPluginSettings, kIdPluginFolder, kIdPluginAbout,
    kIdSerials = 130, kIdSerialAdd, kIdSerialEdit, kIdSerialRemove,
    kIdPortName = 180, kIdBaud, kIdDataBits, kIdParity, kIdStopBits, kIdFlow, kIdNewline, kIdCharDelay, kIdLineDelay,
    kIdEcho,
    kIdName = 140, kIdSsh, kIdTelnet, kIdHost, kIdPort, kIdUserLabel, kIdUser, kIdKeyLabel, kIdKey, kIdBrowse, kIdNote,
    kIdTunnels = 160, kIdTunnelAdd, kIdTunnelEdit, kIdTunnelRemove,
    kIdTunnelHost = 170, kIdLocal, kIdRemote, kIdDynamic, kIdListenLabel, kIdBind, kIdListenPort, kIdTargetLabel,
    kIdTarget, kIdTargetPort,
    kIdAutoStart = 190, kIdTargetPortLabel,
};

constexpr UINT kMsgPressed = WM_APP + 1;  // a shortcut was pressed in the capture box
constexpr UINT kMsgTogglePlugin = WM_APP + 2;  // wParam: the row; lParam: whether to load it

// Rows of the Shortcuts page that aren't actions in the terminal window.
constexpr const char* kRowPanel = "@panel";
constexpr const char* kRowSettings = "@settings";
constexpr const char* kRowTabs = "@tabs";
bool IsTabKey(const KeyChord& c) { return c.vk >= VK_F1 && c.vk <= VK_F12; }


// The modal dialog for one host.
struct HostEditor {
    Host host;
    const std::vector<Host>* all = nullptr;
    int index = -1;  // the host's position in `all`, or -1 when adding
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Host" : L"Edit Host",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 232, 164);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 48, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 62, 10, 160, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Type:", kNoId, SS_LEFT, 10, 30, 48, 9);
        t.Add(kButton, L"&SSH", kIdSsh, WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 62, 29, 50, 11);
        t.Add(kButton, L"&Telnet", kIdTelnet, BS_AUTORADIOBUTTON, 116, 29, 60, 11);
        t.Add(kStatic, L"&Host:", kNoId, SS_LEFT | WS_GROUP, 10, 48, 48, 9);
        t.Add(kEditBox, L"", kIdHost, WS_TABSTOP | ES_AUTOHSCROLL, 62, 46, 100, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 170, 48, 20, 9);
        t.Add(kEditBox, L"", kIdPort, WS_TABSTOP | ES_NUMBER, 192, 46, 30, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&User:", kIdUserLabel, SS_LEFT, 10, 66, 48, 9);
        t.Add(kEditBox, L"", kIdUser, WS_TABSTOP | ES_AUTOHSCROLL, 62, 64, 160, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Key file:", kIdKeyLabel, SS_LEFT, 10, 84, 48, 9);
        t.Add(kEditBox, L"", kIdKey, WS_TABSTOP | ES_AUTOHSCROLL, 62, 82, 116, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Browse...", kIdBrowse, WS_TABSTOP | BS_PUSHBUTTON, 182, 81, 40, 15);
        t.Add(kStatic, L"", kIdNote, SS_LEFT, 10, 104, 212, 30);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 141, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 141, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, Proc,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            reinterpret_cast<HostEditor*>(lParam)->hwnd = hwnd;
            reinterpret_cast<HostEditor*>(lParam)->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<HostEditor*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdSsh:
            case kIdTelnet: self->OnProtocol(); return TRUE;
            case kIdBrowse: self->OnBrowse(); return TRUE;
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SendDlgItemMessageW(hwnd, kIdPort, EM_LIMITTEXT, 5, 0);
        SetText(hwnd, kIdName, host.name);
        SetText(hwnd, kIdHost, host.host);
        SetText(hwnd, kIdPort, std::to_string(host.port));
        SetText(hwnd, kIdUser, host.user);
        SetText(hwnd, kIdKey, host.identityFile);
        CheckRadioButton(hwnd, kIdSsh, kIdTelnet, host.protocol == HostProtocol::Ssh ? kIdSsh : kIdTelnet);
        OnProtocol();
    }

    HostProtocol Protocol() const {
        return IsDlgButtonChecked(hwnd, kIdTelnet) == BST_CHECKED ? HostProtocol::Telnet : HostProtocol::Ssh;
    }

    void OnProtocol() {
        const bool ssh = Protocol() == HostProtocol::Ssh;
        for (int id : {kIdUserLabel, kIdUser, kIdKeyLabel, kIdKey, kIdBrowse}) EnableWindow(GetDlgItem(hwnd, id), ssh);
        SetDlgItemTextW(hwnd, kIdNote,
                        ssh ? L"User and key file are optional. SSH asks for a password when it needs one; "
                              L"passwords are not stored."
                            : L"Telnet is not encrypted: anyone on the network path can read what you send, "
                              L"including passwords.");
        // Move between the usual ports, but leave one the user has chosen.
        const std::string port = GetText(hwnd, kIdPort);
        if (port.empty() || port == std::to_string(DefaultPort(ssh ? HostProtocol::Telnet : HostProtocol::Ssh)))
            SetText(hwnd, kIdPort, std::to_string(DefaultPort(Protocol())));
    }

    void OnBrowse() {
        std::wstring path(32768, L'\0');
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = L"All files\0*.*\0";
        ofn.lpstrFile = path.data();
        ofn.nMaxFile = static_cast<DWORD>(path.size());
        ofn.lpstrTitle = L"Choose a private key";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) SetDlgItemTextW(hwnd, kIdKey, path.c_str());
    }

    void OnOk() {
        Host h;
        h.protocol = Protocol();
        h.name = GetText(hwnd, kIdName);
        h.host = GetText(hwnd, kIdHost);
        h.port = std::atoi(GetText(hwnd, kIdPort).c_str());
        if (h.protocol == HostProtocol::Ssh) {
            h.user = GetText(hwnd, kIdUser);
            h.identityFile = GetText(hwnd, kIdKey);
        }
        if (h.name.empty()) h.name = h.host;
        std::string error = h.host.empty() ? "Enter the host's name or IP address." : ValidateHost(h);
        for (size_t i = 0; error.empty() && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].protocol == h.protocol && (*all)[i].name == h.name)
                error = "There is already a host called \"" + h.name + "\" of this type.";
        }
        if (!error.empty()) {
            MessageBoxW(hwnd, Utf8ToWide(error).c_str(), L"Termi-nous", MB_ICONWARNING);
            return;
        }
        host = h;
        EndDialog(hwnd, IDOK);
    }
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
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 244, 178);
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
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 122, 155, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 180, 155, 54, 15);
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

// The modal dialog for one tunnel.
struct TunnelEditor {
    Tunnel tunnel;
    const std::vector<Tunnel>* all = nullptr;
    const std::vector<Host>* hosts = nullptr;
    int index = -1;  // the tunnel's position in `all`, or -1 when adding
    HWND hwnd = nullptr;

    bool Run(HWND owner) {
        TemplateBuilder t(index < 0 ? L"Add Tunnel" : L"Edit Tunnel",
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 252, 190);
        t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, 10, 12, 58, 9);
        t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 72, 10, 170, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Through host:", kNoId, SS_LEFT, 10, 30, 58, 9);
        t.Add(kComboBox, L"", kIdTunnelHost, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 72, 28, 170, 120);
        t.Add(kStatic, L"Type:", kNoId, SS_LEFT, 10, 48, 58, 9);
        t.Add(kButton, L"&Local", kIdLocal, WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 72, 47, 44, 11);
        t.Add(kButton, L"&Remote", kIdRemote, BS_AUTORADIOBUTTON, 118, 47, 48, 11);
        t.Add(kButton, L"&Dynamic (SOCKS)", kIdDynamic, BS_AUTORADIOBUTTON, 168, 47, 74, 11);
        t.Add(kStatic, L"", kIdListenLabel, SS_LEFT | WS_GROUP, 10, 66, 60, 9);
        t.Add(kEditBox, L"", kIdBind, WS_TABSTOP | ES_AUTOHSCROLL, 72, 64, 100, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 178, 66, 20, 9);
        t.Add(kEditBox, L"", kIdListenPort, WS_TABSTOP | ES_NUMBER, 200, 64, 42, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Connect to:", kIdTargetLabel, SS_LEFT, 10, 84, 60, 9);
        t.Add(kEditBox, L"", kIdTarget, WS_TABSTOP | ES_AUTOHSCROLL, 72, 82, 100, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"P&ort:", kIdTargetPortLabel, SS_LEFT, 178, 84, 20, 9);
        t.Add(kEditBox, L"", kIdTargetPort, WS_TABSTOP | ES_NUMBER, 200, 82, 42, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Start when Termi-nous starts", kIdAutoStart, WS_TABSTOP | BS_AUTOCHECKBOX, 10, 102, 230, 11);
        t.Add(kStatic, L"", kIdNote, SS_LEFT, 10, 120, 232, 44);
        t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 134, 168, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 192, 168, 54, 15);
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, Proc,
                                       reinterpret_cast<LPARAM>(this)) == IDOK;
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            reinterpret_cast<TunnelEditor*>(lParam)->hwnd = hwnd;
            reinterpret_cast<TunnelEditor*>(lParam)->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<TunnelEditor*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case kIdLocal:
            case kIdRemote:
            case kIdDynamic: self->OnType(); return TRUE;
            case IDOK: self->OnOk(); return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
        }
        return FALSE;
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        SetText(hwnd, kIdName, tunnel.name);
        for (const Host& h : *hosts) {
            if (h.protocol != HostProtocol::Ssh) continue;
            const std::wstring name = Utf8ToWide(h.name);
            const LRESULT row =
                SendDlgItemMessageW(hwnd, kIdTunnelHost, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
            if (h.name == tunnel.host || (tunnel.host.empty() && row == 0))
                SendDlgItemMessageW(hwnd, kIdTunnelHost, CB_SETCURSEL, static_cast<WPARAM>(row), 0);
        }
        for (int id : {kIdListenPort, kIdTargetPort}) SendDlgItemMessageW(hwnd, id, EM_LIMITTEXT, 5, 0);
        SetText(hwnd, kIdBind, tunnel.bindAddress);
        if (tunnel.listenPort) SetText(hwnd, kIdListenPort, std::to_string(tunnel.listenPort));
        SetText(hwnd, kIdTarget, tunnel.targetHost);
        if (tunnel.targetPort) SetText(hwnd, kIdTargetPort, std::to_string(tunnel.targetPort));
        CheckDlgButton(hwnd, kIdAutoStart, tunnel.autoStart ? BST_CHECKED : BST_UNCHECKED);
        CheckRadioButton(hwnd, kIdLocal, kIdDynamic,
                         tunnel.type == TunnelType::Remote    ? kIdRemote
                         : tunnel.type == TunnelType::Dynamic ? kIdDynamic
                                                              : kIdLocal);
        OnType();
    }

    TunnelType Type() const {
        if (IsDlgButtonChecked(hwnd, kIdRemote) == BST_CHECKED) return TunnelType::Remote;
        if (IsDlgButtonChecked(hwnd, kIdDynamic) == BST_CHECKED) return TunnelType::Dynamic;
        return TunnelType::Local;
    }

    void OnType() {
        const TunnelType type = Type();
        for (int id : {kIdTargetLabel, kIdTarget, kIdTargetPortLabel, kIdTargetPort})
            EnableWindow(GetDlgItem(hwnd, id), type != TunnelType::Dynamic);
        SetDlgItemTextW(hwnd, kIdListenLabel, type == TunnelType::Remote ? L"L&isten on server:" : L"L&isten here on:");
        SetDlgItemTextW(
            hwnd, kIdNote,
            type == TunnelType::Local
                ? L"Connections to the port here are carried to the destination, which is reached from the server. "
                  L"Leave the address empty to accept connections from this computer only."
            : type == TunnelType::Remote
                ? L"Connections to the port on the server are carried back to the destination, which is reached "
                  L"from this computer. Leave the address empty for the server's own connections only; others need "
                  L"GatewayPorts in the server's settings."
                : L"A SOCKS proxy here: programs set to use it make their connections from the server. Leave the "
                  L"address empty to accept connections from this computer only.");
    }

    void OnOk() {
        Tunnel t;
        t.name = GetText(hwnd, kIdName);
        t.host = GetText(hwnd, kIdTunnelHost);
        t.type = Type();
        t.bindAddress = GetText(hwnd, kIdBind);
        if (t.bindAddress == "localhost") t.bindAddress.clear();
        t.listenPort = std::atoi(GetText(hwnd, kIdListenPort).c_str());
        if (t.type != TunnelType::Dynamic) {
            t.targetHost = GetText(hwnd, kIdTarget);
            t.targetPort = std::atoi(GetText(hwnd, kIdTargetPort).c_str());
        } else {
            t.targetPort = 0;
        }
        t.autoStart = IsDlgButtonChecked(hwnd, kIdAutoStart) == BST_CHECKED;
        std::string error = ValidateTunnel(t, *hosts);
        for (size_t i = 0; error.empty() && i < all->size(); ++i) {
            if (static_cast<int>(i) != index && (*all)[i].name == t.name)
                error = "There is already a tunnel called \"" + t.name + "\".";
        }
        if (!error.empty()) {
            MessageBoxW(hwnd, Utf8ToWide(error).c_str(), L"Termi-nous", MB_ICONWARNING);
            return;
        }
        tunnel = t;
        EndDialog(hwnd, IDOK);
    }
};

// A small modal box that asks for one line of text.
struct TextPrompt {
    std::wstring title, prompt;
    std::string value;
    HWND hwnd = nullptr;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<TextPrompt*>(lParam);
            self->hwnd = hwnd;
            CenterOnOwner(hwnd);
            SetDlgItemTextW(hwnd, kIdNote, self->prompt.c_str());
            SetText(hwnd, kIdName, self->value);
            SendDlgItemMessageW(hwnd, kIdName, EM_SETSEL, 0, -1);
            SetFocus(GetDlgItem(hwnd, kIdName));
            return FALSE;  // the focus has been set
        }
        auto* self = reinterpret_cast<TextPrompt*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK) {
            self->value = GetText(hwnd, kIdName);
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
};

}  // namespace

namespace {

// What ssh asked: a secret to type, a question to answer yes or no, or something just to show.
struct AskPassBox {
    enum Kind { Secret, YesNoAnswer, Confirm, Notice } kind = Secret;
    std::wstring prompt;
    std::wstring answer;

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<AskPassBox*>(lParam);
            SetDlgItemTextW(hwnd, kIdNote, self->prompt.c_str());
            if (self->kind != Secret) ShowWindow(GetDlgItem(hwnd, kIdName), SW_HIDE);
            if (self->kind == YesNoAnswer || self->kind == Confirm) {
                SetDlgItemTextW(hwnd, IDOK, L"&Yes");
                SetDlgItemTextW(hwnd, IDCANCEL, L"&No");
            } else if (self->kind == Notice) {
                ShowWindow(GetDlgItem(hwnd, IDCANCEL), SW_HIDE);
            }
            // In the middle of the monitor the mouse is on, above the terminal, which is always on top.
            POINT cursor{};
            GetCursorPos(&cursor);
            MONITORINFO mi{sizeof(mi)};
            RECT r{};
            if (GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi) && GetWindowRect(hwnd, &r))
                SetWindowPos(hwnd, HWND_TOPMOST, (mi.rcWork.left + mi.rcWork.right - (r.right - r.left)) / 2,
                             (mi.rcWork.top + mi.rcWork.bottom - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE);
            SetForegroundWindow(hwnd);
            SetFocus(GetDlgItem(hwnd, self->kind == Secret ? kIdName : IDOK));
            return FALSE;
        }
        auto* self = reinterpret_cast<AskPassBox*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self || msg != WM_COMMAND) return FALSE;
        if (LOWORD(wParam) == IDOK) {
            if (self->kind == Secret) {
                HWND edit = GetDlgItem(hwnd, kIdName);
                self->answer.assign(static_cast<size_t>(GetWindowTextLengthW(edit)) + 1, L'\0');
                self->answer.resize(static_cast<size_t>(GetWindowTextW(edit, self->answer.data(),
                                                                       static_cast<int>(self->answer.size()))));
                SetWindowTextW(edit, L"");
            } else if (self->kind == YesNoAnswer) {
                self->answer = L"yes";
            }
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
};

std::wstring EnvironmentValue(const wchar_t* name) {
    std::wstring value(32767, L'\0');
    value.resize(GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size())));
    return value;
}

}  // namespace

int RunAskPass(const std::wstring& prompt) {
    AskPassBox box;
    box.prompt = prompt;
    // ssh's prompts end in a space, and its questions about host keys run over several lines.
    while (!box.prompt.empty() && (box.prompt.back() == L' ' || box.prompt.back() == L'\n')) box.prompt.pop_back();
    const std::wstring kind = EnvironmentValue(L"SSH_ASKPASS_PROMPT");
    if (kind == L"confirm") box.kind = AskPassBox::Confirm;
    else if (kind == L"none") box.kind = AskPassBox::Notice;
    else if (box.prompt.find(L"(yes/no") != std::wstring::npos) box.kind = AskPassBox::YesNoAnswer;
    const std::wstring purpose = EnvironmentValue(L"TERMINOUS_ASKPASS_TITLE");
    const std::wstring title = purpose.empty() ? L"Termi-nous: SSH" : L"Termi-nous: " + purpose;

    TemplateBuilder t(title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFOREGROUND, 0, 0, 280,
                      112);
    t.Add(kStatic, L"", kIdNote, SS_LEFT | SS_NOPREFIX | SS_EDITCONTROL, 10, 8, 260, 56);
    t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 10, 68, 260, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 158, 90, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 216, 90, 54, 15);
    const INT_PTR result =
        DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), nullptr, AskPassBox::Proc, reinterpret_cast<LPARAM>(&box));
    if (result != IDOK) {
        // ssh takes no answer as a refusal; for a yes or no question, say so.
        if (box.kind == AskPassBox::YesNoAnswer) box.answer = L"no";
        else return 1;
    }
    if (box.kind == AskPassBox::Confirm || box.kind == AskPassBox::Notice) return 0;

    std::string out = WideToUtf8(box.answer) + "\n";
    HANDLE stdOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD written = 0;
    const bool ok = stdOut && stdOut != INVALID_HANDLE_VALUE &&
                    WriteFile(stdOut, out.data(), static_cast<DWORD>(out.size()), &written, nullptr);
    SecureZeroMemory(out.data(), out.size());
    SecureZeroMemory(box.answer.data(), box.answer.size() * sizeof(wchar_t));
    return ok ? 0 : 1;
}

bool AskForText(HWND owner, const std::wstring& title, const std::wstring& prompt, std::string& value) {
    TextPrompt p{title, prompt, value};
    TemplateBuilder t(title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 232, 74);
    t.Add(kStatic, L"", kIdNote, SS_LEFT, 10, 8, 212, 9);
    t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, 10, 22, 212, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 51, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 51, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, TextPrompt::Proc,
                                reinterpret_cast<LPARAM>(&p)) != IDOK)
        return false;
    value = p.value;
    return true;
}


void SettingsDialog::Show(HMONITOR monitor, Page page, const DialogSettings& initial,
                          std::function<void(bool)> onCapture,
                          std::function<bool(HWND, const DialogSettings&)> onSave) {
    if (!hwnd_) {
        values_ = initial;
        monitor_ = monitor;
        firstPage_ = page;
        onCapture_ = std::move(onCapture);
        onSave_ = std::move(onSave);

        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES};
        InitCommonControlsEx(&icc);

        TemplateBuilder t(L"Termi-nous Settings", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 290, 250);
        t.Add(WC_TABCONTROLW, L"", kIdTabs, WS_TABSTOP | WS_CLIPSIBLINGS, 7, 7, 276, 214);
        t.Add(kButton, L"Save", IDOK, WS_TABSTOP | WS_GROUP | BS_DEFPUSHBUTTON, 171, 228, 54, 15);
        t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 229, 228, 54, 15);
        CreateDialogIndirectParamW(GetModuleHandleW(nullptr), t.get(), nullptr, DialogProc,
                                   reinterpret_cast<LPARAM>(this));
        if (!hwnd_) return;
    } else {
        ShowPage(page);
    }
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
}

void SettingsDialog::Close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

// Serves the dialog and its pages, which pass their notifications to it.
INT_PTR CALLBACK SettingsDialog::DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_INITDIALOG) SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
    auto* self = reinterpret_cast<SettingsDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    return self ? self->OnMessage(hwnd, msg, wParam, lParam) : FALSE;
}

INT_PTR SettingsDialog::OnMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const bool main = (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD) == 0;
    switch (msg) {
        case WM_INITDIALOG:
            if (main) {
                hwnd_ = hwnd;
                OnInit();
            } else {
                EnableThemeDialogTexture(hwnd, ETDT_ENABLETAB);
            }
            return main;
        case WM_COMMAND:
            OnCommand(LOWORD(wParam), HIWORD(wParam));
            return TRUE;
        case kMsgTogglePlugin:
            TogglePlugin(static_cast<int>(wParam), lParam != 0);
            return TRUE;
        case kMsgPressed:
            AssignShortcut(SelectedRow(kIdShortcuts), pressed_);
            return TRUE;
        case WM_DESTROY:
            if (main) SetCapturing(false);
            return FALSE;
        case WM_NOTIFY: {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom == kIdTabs && n->code == TCN_SELCHANGE) {
                ShowPage(static_cast<int>(SendMessageW(n->hwndFrom, TCM_GETCURSEL, 0, 0)));
            } else if (n->idFrom == kIdList && n->code == LVN_ITEMCHANGED && !filling_) {
                const auto* v = reinterpret_cast<const NMLISTVIEW*>(lParam);
                const UINT before = v->uOldState & LVIS_STATEIMAGEMASK, now = v->uNewState & LVIS_STATEIMAGEMASK;
                if (now && before && now != before) SetHidden(v->iItem, now == INDEXTOSTATEIMAGEMASK(1));
                UpdateButtons();
            } else if (n->idFrom == kIdShortcuts) {
                if (n->code == LVN_ITEMCHANGED && !filling_) UpdateButtons();
                else if (n->code == NM_DBLCLK && SelectedRow(kIdShortcuts) >= 0) SetFocus(Item(kIdCapture));
            } else if (n->idFrom == kIdHosts) {
                if (n->code == LVN_ITEMCHANGED) UpdateButtons();
                else if (n->code == NM_DBLCLK && SelectedRow(kIdHosts) >= 0) EditHost(SelectedRow(kIdHosts));
                else if (n->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE)
                    RemoveHost();
            } else if (n->idFrom == kIdPlugins && n->code == LVN_ITEMCHANGED && !filling_) {
                // A tick loads it; taking it away unloads it.
                const auto* v = reinterpret_cast<const NMLISTVIEW*>(lParam);
                const UINT before = v->uOldState & LVIS_STATEIMAGEMASK, now = v->uNewState & LVIS_STATEIMAGEMASK;
                if (now && before && now != before)
                    PostMessageW(hwnd_, kMsgTogglePlugin, static_cast<WPARAM>(v->iItem), now == INDEXTOSTATEIMAGEMASK(2));
                UpdateButtons();
            } else if (n->idFrom == kIdTunnels) {
                if (n->code == LVN_ITEMCHANGED) UpdateButtons();
                else if (n->code == NM_DBLCLK && SelectedRow(kIdTunnels) >= 0) EditTunnel(SelectedRow(kIdTunnels));
                else if (n->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE)
                    RemoveTunnel();
            } else if (n->idFrom == kIdSerials) {
                if (n->code == LVN_ITEMCHANGED) UpdateButtons();
                else if (n->code == NM_DBLCLK && SelectedRow(kIdSerials) >= 0) EditSerial(SelectedRow(kIdSerials));
                else if (n->code == LVN_KEYDOWN && reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey == VK_DELETE)
                    RemoveSerial();
            }
            return FALSE;
        }
        case WM_CLOSE:
            if (main) Close();
            return TRUE;
        case WM_NCDESTROY:
            if (main) {
                hwnd_ = nullptr;
                for (HWND& page : pages_) page = nullptr;
            }
            return FALSE;
    }
    return FALSE;
}

void SettingsDialog::OnInit() {
    HWND tabs = GetDlgItem(hwnd_, kIdTabs);
    const wchar_t* titles[] = {L"General", L"Hosts", L"Tunnels", L"Serial", L"Shortcuts", L"Plugins"};
    for (int i = 0; i < kPageCount; ++i) {
        TCITEMW item{};
        item.mask = TCIF_TEXT;
        item.pszText = const_cast<wchar_t*>(titles[i]);
        SendMessageW(tabs, TCM_INSERTITEMW, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(&item));
    }

    const DWORD pageStyle = WS_CHILD | DS_CONTROL;
    TemplateBuilder general(L"", pageStyle, 10, 24, 270, 194, WS_EX_CONTROLPARENT);
    general.Add(kStatic, L"Ta&bs to show, in order:", kNoId, SS_LEFT, 8, 6, 180, 9);
    general.Add(WC_LISTVIEWW, L"", kIdList,
                WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOCOLUMNHEADER, 8, 17, 190, 92);
    general.Add(kButton, L"Move &Up", kIdUp, WS_TABSTOP | BS_PUSHBUTTON, 206, 17, 56, 15);
    general.Add(kButton, L"Move &Down", kIdDown, WS_TABSTOP | BS_PUSHBUTTON, 206, 36, 56, 15);
    general.Add(kButton, L"&Auto-hide (slide the tabs and terminal up when not in use)", kIdAutoHide,
                WS_TABSTOP | BS_AUTOCHECKBOX, 8, 116, 250, 11);
    general.Add(kButton, L"Show on", kNoId, BS_GROUPBOX, 8, 133, 254, 56);
    general.Add(kButton, L"The monitor with the &focused window", kIdFocused,
                WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 16, 145, 230, 11);
    general.Add(kButton, L"The monitor with the mouse &pointer", kIdPointer, BS_AUTORADIOBUTTON, 16, 159, 230, 11);
    general.Add(kButton, L"&The monitor Termi-nous is on now", kIdTerminal, BS_AUTORADIOBUTTON, 16, 173, 230, 11);

    TemplateBuilder hosts(L"", pageStyle, 10, 24, 270, 194, WS_EX_CONTROLPARENT);
    hosts.Add(kStatic, L"SSH and telnet &hosts:", kNoId, SS_LEFT, 8, 6, 180, 9);
    hosts.Add(WC_LISTVIEWW, L"", kIdHosts,
              WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 17, 190, 150);
    hosts.Add(kButton, L"&Add...", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 206, 17, 56, 15);
    hosts.Add(kButton, L"&Edit...", kIdEdit, WS_TABSTOP | BS_PUSHBUTTON, 206, 36, 56, 15);
    hosts.Add(kButton, L"&Remove", kIdRemove, WS_TABSTOP | BS_PUSHBUTTON, 206, 55, 56, 15);
    hosts.Add(kStatic, L"Hosts in ~/.ssh/config are listed under SSH automatically.", kNoId, SS_LEFT, 8, 174, 250, 9);

    TemplateBuilder tunnels(L"", pageStyle, 10, 24, 270, 194, WS_EX_CONTROLPARENT);
    tunnels.Add(kStatic, L"SSH &tunnels (port forwards):", kNoId, SS_LEFT, 8, 6, 180, 9);
    tunnels.Add(WC_LISTVIEWW, L"", kIdTunnels,
                WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 17, 190,
                142);
    tunnels.Add(kButton, L"&Add...", kIdTunnelAdd, WS_TABSTOP | BS_PUSHBUTTON, 206, 17, 56, 15);
    tunnels.Add(kButton, L"&Edit...", kIdTunnelEdit, WS_TABSTOP | BS_PUSHBUTTON, 206, 36, 56, 15);
    tunnels.Add(kButton, L"&Remove", kIdTunnelRemove, WS_TABSTOP | BS_PUSHBUTTON, 206, 55, 56, 15);
    tunnels.Add(kStatic,
                L"Tunnels go through a saved SSH host and log in with its key or the SSH agent. Start and stop "
                L"them from the SSH menu.",
                kNoId, SS_LEFT, 8, 164, 254, 20);

    TemplateBuilder serial(L"", pageStyle, 10, 24, 270, 194, WS_EX_CONTROLPARENT);
    serial.Add(kStatic, L"Serial &ports:", kNoId, SS_LEFT, 8, 6, 180, 9);
    serial.Add(WC_LISTVIEWW, L"", kIdSerials,
               WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 17, 190, 150);
    serial.Add(kButton, L"&Add...", kIdSerialAdd, WS_TABSTOP | BS_PUSHBUTTON, 206, 17, 56, 15);
    serial.Add(kButton, L"&Edit...", kIdSerialEdit, WS_TABSTOP | BS_PUSHBUTTON, 206, 36, 56, 15);
    serial.Add(kButton, L"&Remove", kIdSerialRemove, WS_TABSTOP | BS_PUSHBUTTON, 206, 55, 56, 15);
    serial.Add(kStatic, L"Without a fixed port, you choose one each time you open a session.", kNoId, SS_LEFT, 8, 174, 250, 9);

    TemplateBuilder plugins(L"", pageStyle, 10, 24, 270, 194, WS_EX_CONTROLPARENT);
    plugins.Add(kStatic, L"P&lugins (ticked ones are loaded; a change takes effect at once):", kNoId, SS_LEFT, 8, 6, 254, 9);
    plugins.Add(WC_LISTVIEWW, L"", kIdPlugins,
                WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 17, 190, 118);
    plugins.Add(kButton, L"&Settings...", kIdPluginSettings, WS_TABSTOP | BS_PUSHBUTTON, 206, 17, 56, 15);
    plugins.Add(kButton, L"Open &folder", kIdPluginFolder, WS_TABSTOP | BS_PUSHBUTTON, 206, 36, 56, 15);
    plugins.Add(kStatic, L"", kIdPluginAbout, SS_LEFT | SS_NOPREFIX, 8, 141, 254, 48);

    TemplateBuilder keys(L"", pageStyle, 10, 24, 270, 194, WS_EX_CONTROLPARENT);
    keys.Add(kStatic, L"&Shortcuts:", kNoId, SS_LEFT, 8, 6, 180, 9);
    keys.Add(WC_LISTVIEWW, L"", kIdShortcuts,
             WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 17, 254, 126);
    keys.Add(kStatic, L"&Press new keys here:", kNoId, SS_LEFT, 8, 152, 74, 9);
    keys.Add(kEditBox, L"", kIdCapture, WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL, 84, 150, 82, 13, WS_EX_CLIENTEDGE);
    keys.Add(kButton, L"&Clear", kIdClear, WS_TABSTOP | BS_PUSHBUTTON, 172, 149, 42, 15);
    keys.Add(kButton, L"&Default", kIdDefault, WS_TABSTOP | BS_PUSHBUTTON, 220, 149, 42, 15);
    keys.Add(kButton, L"&Reset all to defaults", kIdResetAll, WS_TABSTOP | BS_PUSHBUTTON, 172, 170, 90, 15);

    const DLGTEMPLATE* templates[] = {general.get(), hosts.get(), tunnels.get(), serial.get(), keys.get(), plugins.get()};
    for (int i = 0; i < kPageCount; ++i) {
        pages_[i] = CreateDialogIndirectParamW(GetModuleHandleW(nullptr), templates[i], hwnd_, DialogProc,
                                               reinterpret_cast<LPARAM>(this));
        SetWindowPos(pages_[i], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);  // above the tab control
    }

    CheckDlgButton(pages_[kGeneral], kIdAutoHide, values_.autoHide ? BST_CHECKED : BST_UNCHECKED);
    WORD radio = values_.monitor == BarMonitor::Pointer    ? kIdPointer
                 : values_.monitor == BarMonitor::Terminal ? kIdTerminal
                                                           : kIdFocused;
    CheckRadioButton(pages_[kGeneral], kIdFocused, kIdTerminal, radio);
    SetColumns(Item(kIdList), {{L"", 100}});
    SendMessageW(Item(kIdList), LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_CHECKBOXES, LVS_EX_CHECKBOXES);
    FillOrder(0);
    SetColumns(Item(kIdPlugins), {{L"Plugin", 46}, {L"Version", 18}, {L"State", 36}});
    SendMessageW(Item(kIdPlugins), LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_CHECKBOXES, LVS_EX_CHECKBOXES);
    FillPlugins(0);

    SetColumns(Item(kIdHosts), {{L"Name", 36}, {L"Type", 18}, {L"Address", 46}});
    FillHosts(0);
    SetColumns(Item(kIdTunnels), {{L"Name", 24}, {L"Through", 18}, {L"Forward", 58}});
    FillTunnels(0);
    SetColumns(Item(kIdSerials), {{L"Name", 42}, {L"Port", 28}, {L"Settings", 30}});
    FillSerial(0);
    SetColumns(Item(kIdShortcuts), {{L"Action", 60}, {L"Shortcut", 40}});
    shortcuts_ = {{kRowPanel, "Show or hide the terminal (in any program)"},
                  {kRowSettings, "Settings (in any program)"},
                  {kRowTabs, "Tabs (in any program)"}};
    for (const auto& info : ShortcutList()) shortcuts_.push_back({info.action, info.label});
    SetWindowSubclass(Item(kIdCapture), CaptureProc, 1, reinterpret_cast<DWORD_PTR>(this));
    FillShortcuts();
    ShowPage(firstPage_);

    MONITORINFO mi{sizeof(mi)};
    RECT w{};
    if (GetMonitorInfoW(monitor_, &mi) && GetWindowRect(hwnd_, &w)) {
        // The terminal panel is topmost, so the dialog has to be as well.
        SetWindowPos(hwnd_, HWND_TOPMOST, (mi.rcWork.left + mi.rcWork.right - (w.right - w.left)) / 2,
                     (mi.rcWork.top + mi.rcWork.bottom - (w.bottom - w.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void SettingsDialog::OnCommand(WORD id, WORD code) {
    switch (id) {
        case kIdCapture:
            if (code == EN_SETFOCUS) SetCapturing(true);
            else if (code == EN_KILLFOCUS) SetCapturing(false);
            break;
        case kIdClear:
            if (SelectedRow(kIdShortcuts) >= 0) AssignShortcut(SelectedRow(kIdShortcuts), KeyChord());
            break;
        case kIdDefault:
            if (SelectedRow(kIdShortcuts) >= 0)
                AssignShortcut(SelectedRow(kIdShortcuts),
                               DefaultOf(shortcuts_[static_cast<size_t>(SelectedRow(kIdShortcuts))].first));
            break;
        case kIdResetAll: ResetShortcuts(); break;
        case kIdUp: MoveSection(-1); break;
        case kIdDown: MoveSection(1); break;
        case kIdAdd: EditHost(-1); break;
        case kIdEdit:
            if (SelectedRow(kIdHosts) >= 0) EditHost(SelectedRow(kIdHosts));
            break;
        case kIdRemove: RemoveHost(); break;
        case kIdPluginSettings: {
            const int row = SelectedRow(kIdPlugins);
            if (row >= 0 && row < static_cast<int>(pluginRows_.size()) && values_.showPluginSettings)
                values_.showPluginSettings(pluginRows_[static_cast<size_t>(row)].id, hwnd_);
            break;
        }
        case kIdPluginFolder:
            if (values_.openPluginsFolder) values_.openPluginsFolder();
            break;
        case kIdTunnelAdd: EditTunnel(-1); break;
        case kIdTunnelEdit:
            if (SelectedRow(kIdTunnels) >= 0) EditTunnel(SelectedRow(kIdTunnels));
            break;
        case kIdTunnelRemove: RemoveTunnel(); break;
        case kIdSerialAdd: EditSerial(-1); break;
        case kIdSerialEdit:
            if (SelectedRow(kIdSerials) >= 0) EditSerial(SelectedRow(kIdSerials));
            break;
        case kIdSerialRemove: RemoveSerial(); break;
        case IDOK:
            values_.autoHide = IsDlgButtonChecked(pages_[kGeneral], kIdAutoHide) == BST_CHECKED;
            values_.monitor = IsDlgButtonChecked(pages_[kGeneral], kIdPointer)    ? BarMonitor::Pointer
                              : IsDlgButtonChecked(pages_[kGeneral], kIdTerminal) ? BarMonitor::Terminal
                                                                                  : BarMonitor::Focused;
            if (!onSave_ || onSave_(hwnd_, values_)) Close();
            break;
        case IDCANCEL: Close(); break;
    }
}

HWND SettingsDialog::Item(int id) const {
    for (HWND page : pages_)
        if (HWND control = GetDlgItem(page, id)) return control;
    return nullptr;
}

void SettingsDialog::ShowPage(int page) {
    SendDlgItemMessageW(hwnd_, kIdTabs, TCM_SETCURSEL, static_cast<WPARAM>(page), 0);
    for (int i = 0; i < kPageCount; ++i) ShowWindow(pages_[i], i == page ? SW_SHOW : SW_HIDE);
}

void SettingsDialog::FillOrder(int selected) {
    HWND list = Item(kIdList);
    filling_ = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < values_.order.size(); ++i) SetRow(list, static_cast<int>(i), {L""});
    LabelSections();
    SelectRow(list, selected, static_cast<int>(values_.order.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    filling_ = false;
    UpdateButtons();
}

bool SettingsDialog::IsHidden(const std::string& section) const {
    return std::find(values_.hidden.begin(), values_.hidden.end(), section) != values_.hidden.end();
}

// Shows each section's key, which depends on the ones before it, and whether it is checked.
void SettingsDialog::LabelSections() {
    HWND list = Item(kIdList);
    const bool was = std::exchange(filling_, true);
    unsigned key = 0;
    for (size_t i = 0; i < values_.order.size(); ++i) {
        const bool hidden = IsHidden(values_.order[i]);
        std::string text = values_.order[i];
        if (!hidden && values_.tabKeys && key < 12)
            text += "  (" + KeyChordToString(KeyChord{values_.tabMods, VK_F1 + key}) + ")";
        if (!hidden) ++key;
        const std::wstring wide = Utf8ToWide(text);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.pszText = const_cast<wchar_t*>(wide.c_str());
        SendMessageW(list, LVM_SETITEMW, 0, reinterpret_cast<LPARAM>(&item));
        item.stateMask = LVIS_STATEIMAGEMASK;
        item.state = INDEXTOSTATEIMAGEMASK(hidden ? 1 : 2);
        SendMessageW(list, LVM_SETITEMSTATE, i, reinterpret_cast<LPARAM>(&item));
    }
    filling_ = was;
}

void SettingsDialog::SetHidden(int row, bool hidden) {
    if (row < 0 || row >= static_cast<int>(values_.order.size())) return;
    const std::string& section = values_.order[static_cast<size_t>(row)];
    values_.hidden.erase(std::remove(values_.hidden.begin(), values_.hidden.end(), section), values_.hidden.end());
    if (hidden) values_.hidden.push_back(section);
    if (std::all_of(values_.order.begin(), values_.order.end(), [&](const std::string& s) { return IsHidden(s); })) {
        values_.hidden.pop_back();  // One has to stay.
        MessageBeep(MB_ICONWARNING);
    }
    LabelSections();
}

void SettingsDialog::SetCapturing(bool on) {
    if (on == capturing_) return;
    capturing_ = on;
    SetWindowTextW(Item(kIdCapture), on ? L"Press the keys..." : L"");
    if (onCapture_) onCapture_(on);
}

// The box that shortcuts are pressed in. Tab, Enter and Esc keep their meaning in the dialog, unless combined.
LRESULT CALLBACK SettingsDialog::CaptureProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                             DWORD_PTR self) {
    auto held = [](int vk) { return (GetKeyState(vk) & 0x8000) != 0; };
    const bool combined = held(VK_CONTROL) || held(VK_MENU) || held(VK_LWIN) || held(VK_RWIN);
    switch (msg) {
        case WM_GETDLGCODE: {
            const auto* m = reinterpret_cast<const MSG*>(lParam);
            if (m && !combined && (m->wParam == VK_TAB || m->wParam == VK_RETURN || m->wParam == VK_ESCAPE)) break;
            return DLGC_WANTALLKEYS;
        }
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (wParam == VK_CONTROL || wParam == VK_MENU || wParam == VK_SHIFT || wParam == VK_LWIN || wParam == VK_RWIN)
                return 0;
            auto* dialog = reinterpret_cast<SettingsDialog*>(self);
            dialog->pressed_ = KeyChord{};
            dialog->pressed_.vk = static_cast<unsigned>(wParam);
            if (held(VK_CONTROL)) dialog->pressed_.mods |= kModCtrl;
            if (held(VK_MENU)) dialog->pressed_.mods |= kModAlt;
            if (held(VK_SHIFT)) dialog->pressed_.mods |= kModShift;
            if (held(VK_LWIN) || held(VK_RWIN)) dialog->pressed_.mods |= kModWin;
            PostMessageW(GetParent(hwnd), kMsgPressed, 0, 0);  // It may ask something, so not from in here.
            return 0;
        }
        case WM_KEYUP:
        case WM_SYSKEYUP:
        case WM_CHAR:
        case WM_SYSCHAR:
            return 0;
        case WM_NCDESTROY:
            RemoveWindowSubclass(hwnd, CaptureProc, id);
            break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void SettingsDialog::FillShortcuts() {
    HWND list = Item(kIdShortcuts);
    filling_ = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    for (size_t i = 0; i < shortcuts_.size(); ++i)
        SetRow(list, static_cast<int>(i), {Utf8ToWide(shortcuts_[i].second), L""});
    LabelShortcuts();
    SelectRow(list, 0, static_cast<int>(shortcuts_.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    filling_ = false;
    UpdateButtons();
}

void SettingsDialog::LabelShortcuts() {
    HWND list = Item(kIdShortcuts);
    for (size_t i = 0; i < shortcuts_.size(); ++i) {
        const KeyChord chord = ShortcutOf(shortcuts_[i].first);
        std::string text = chord.valid() ? KeyChordToString(chord) : "None";
        if (chord.valid() && shortcuts_[i].first == kRowTabs) text += " to F12";
        const std::wstring wide = Utf8ToWide(text);
        LVITEMW item{};
        item.iSubItem = 1;
        item.pszText = const_cast<wchar_t*>(wide.c_str());
        SendMessageW(list, LVM_SETITEMTEXTW, i, reinterpret_cast<LPARAM>(&item));
    }
}

KeyChord SettingsDialog::ShortcutOf(const std::string& action) const {
    if (action == kRowPanel) return values_.globalHotkey;
    if (action == kRowSettings) return values_.settingsHotkey;
    if (action == kRowTabs) return values_.tabKeys ? KeyChord{values_.tabMods, VK_F1} : KeyChord();
    auto it = values_.keybindings.find(action);
    return it == values_.keybindings.end() ? KeyChord() : it->second;
}

KeyChord SettingsDialog::DefaultOf(const std::string& action) const {
    const DialogSettings unset;
    const Settings defaults;
    KeyChord chord;
    if (action == kRowPanel) ParseKeyChord("ctrl+alt+`", chord);
    else if (action == kRowSettings) ParseKeyChord("ctrl+alt+space", chord);
    else if (action == kRowTabs) chord = KeyChord{defaults.tabSwitchMods, VK_F1};
    for (const auto& info : ShortcutList())
        if (action == info.action) ParseKeyChord(info.chord, chord);
    return chord;
}

void SettingsDialog::PutShortcut(const std::string& action, const KeyChord& chord) {
    if (action == kRowPanel) values_.globalHotkey = chord;
    else if (action == kRowSettings) values_.settingsHotkey = chord;
    else if (action == kRowTabs) {
        values_.tabKeys = chord.valid();
        if (chord.valid()) values_.tabMods = chord.mods;
    } else if (chord.valid()) values_.keybindings[action] = chord;
    else values_.keybindings.erase(action);
}

// Gives a row a shortcut, or none, taking it from any other row that has it if the user agrees.
void SettingsDialog::AssignShortcut(int row, KeyChord chord) {
    if (row < 0 || row >= static_cast<int>(shortcuts_.size())) return;
    const std::string action = shortcuts_[static_cast<size_t>(row)].first;
    const bool tabs = action == kRowTabs;
    if (chord.valid()) {
        std::string error;
        if (tabs && !IsTabKey(chord)) error = "Press one of F1 to F12 together with the keys to hold, such as Ctrl+Alt+F1.";
        if (tabs) chord.vk = VK_F1;
        if (error.empty()) error = ValidateShortcut(chord, action == kRowPanel || action == kRowSettings);
        if (!error.empty()) {
            MessageBoxW(hwnd_, Utf8ToWide(error).c_str(), L"Termi-nous", MB_ICONWARNING);
            return;
        }
        std::string users;
        std::vector<std::string> others;
        for (const auto& [other, label] : shortcuts_) {
            const KeyChord theirs = ShortcutOf(other);
            if (other == action || !theirs.valid()) continue;
            const bool clash = tabs                ? theirs.mods == chord.mods && IsTabKey(theirs)
                               : other == kRowTabs ? theirs.mods == chord.mods && IsTabKey(chord)
                                                   : theirs == chord;
            if (!clash) continue;
            others.push_back(other);
            users += "\n    " + label;
        }
        if (!others.empty()) {
            const std::string question = KeyChordToString(chord) + (tabs ? " to F12" : "") + " is already used for:\n" +
                                         users + "\n\nUse it for this instead?";
            if (MessageBoxW(hwnd_, Utf8ToWide(question).c_str(), L"Termi-nous", MB_ICONQUESTION | MB_YESNO) != IDYES) return;
            for (const auto& other : others) PutShortcut(other, KeyChord());
        }
    }
    PutShortcut(action, chord);
    if (capturing_) SetWindowTextW(Item(kIdCapture), chord.valid() ? Utf8ToWide(KeyChordToString(chord)).c_str() : L"");
    LabelShortcuts();
    LabelSections();
    UpdateButtons();
}

void SettingsDialog::ResetShortcuts() {
    if (MessageBoxW(hwnd_, L"Reset all shortcuts to their defaults?", L"Termi-nous", MB_ICONQUESTION | MB_YESNO) != IDYES)
        return;
    for (const auto& row : shortcuts_) PutShortcut(row.first, DefaultOf(row.first));
    LabelShortcuts();
    LabelSections();
}

void SettingsDialog::MoveSection(int delta) {
    int from = SelectedRow(kIdList);
    int to = from + delta;
    if (from < 0 || to < 0 || to >= static_cast<int>(values_.order.size())) return;
    std::swap(values_.order[static_cast<size_t>(from)], values_.order[static_cast<size_t>(to)]);
    FillOrder(to);
}

void SettingsDialog::FillHosts(int selected) {
    HWND list = Item(kIdHosts);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < values_.hosts.size(); ++i) {
        const Host& h = values_.hosts[i];
        std::string address = (h.user.empty() ? "" : h.user + "@") + h.host;
        if (h.port != DefaultPort(h.protocol)) address += " port " + std::to_string(h.port);
        SetRow(list, static_cast<int>(i),
               {Utf8ToWide(h.name), h.protocol == HostProtocol::Ssh ? L"SSH" : L"Telnet", Utf8ToWide(address)});
    }
    SelectRow(list, selected, static_cast<int>(values_.hosts.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    UpdateButtons();
}

void SettingsDialog::FillSerial(int selected) {
    HWND list = Item(kIdSerials);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < values_.serialPorts.size(); ++i) {
        const SerialPreset& p = values_.serialPorts[i];
        SetRow(list, static_cast<int>(i),
               {Utf8ToWide(p.name), p.serial.port.empty() ? std::wstring(kAskPort) : Utf8ToWide(p.serial.port),
                Utf8ToWide(DescribeSerial(p.serial))});
    }
    SelectRow(list, selected, static_cast<int>(values_.serialPorts.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    UpdateButtons();
}

int SettingsDialog::SelectedRow(int listId) const {
    return static_cast<int>(SendMessageW(Item(listId), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
}

void SettingsDialog::EditSerial(int index) {
    if (index >= static_cast<int>(values_.serialPorts.size())) return;
    SerialEditor editor;
    editor.all = &values_.serialPorts;
    editor.index = index;
    if (index >= 0) editor.preset = values_.serialPorts[static_cast<size_t>(index)];
    if (!editor.Run(hwnd_) || !hwnd_) return;
    if (index >= 0) {
        values_.serialPorts[static_cast<size_t>(index)] = editor.preset;
    } else {
        values_.serialPorts.push_back(editor.preset);
        index = static_cast<int>(values_.serialPorts.size()) - 1;
    }
    FillSerial(index);
}

void SettingsDialog::RemoveSerial() {
    const int index = SelectedRow(kIdSerials);
    if (index < 0 || index >= static_cast<int>(values_.serialPorts.size())) return;
    values_.serialPorts.erase(values_.serialPorts.begin() + index);
    FillSerial(index);
}

void SettingsDialog::EditHost(int index) {
    if (index >= static_cast<int>(values_.hosts.size())) return;
    HostEditor editor;
    editor.all = &values_.hosts;
    editor.index = index;
    if (index >= 0) editor.host = values_.hosts[static_cast<size_t>(index)];
    if (!editor.Run(hwnd_) || !hwnd_) return;
    if (index >= 0) {
        // Tunnels follow their host to its new name, and can't go through it once it isn't an SSH host.
        const Host& before = values_.hosts[static_cast<size_t>(index)];
        if (before.protocol == HostProtocol::Ssh)
            for (Tunnel& t : values_.tunnels)
                if (t.host == before.name) t.host = editor.host.protocol == HostProtocol::Ssh ? editor.host.name : "";
        values_.hosts[static_cast<size_t>(index)] = editor.host;
    } else {
        values_.hosts.push_back(editor.host);
        index = static_cast<int>(values_.hosts.size()) - 1;
    }
    FillHosts(index);
    FillTunnels(SelectedRow(kIdTunnels));
}

void SettingsDialog::RemoveHost() {
    const int index = SelectedRow(kIdHosts);
    if (index < 0 || index >= static_cast<int>(values_.hosts.size())) return;
    const Host& host = values_.hosts[static_cast<size_t>(index)];
    std::string users;
    for (const Tunnel& t : values_.tunnels)
        if (host.protocol == HostProtocol::Ssh && t.host == host.name) users += "\n    " + t.name;
    if (!users.empty()) {
        const std::string question =
            "These tunnels go through " + host.name + ":\n" + users + "\n\nRemove the host and these tunnels?";
        if (MessageBoxW(hwnd_, Utf8ToWide(question).c_str(), L"Termi-nous", MB_ICONQUESTION | MB_YESNO) != IDYES)
            return;
        const std::string name = host.name;
        values_.tunnels.erase(std::remove_if(values_.tunnels.begin(), values_.tunnels.end(),
                                             [&](const Tunnel& t) { return t.host == name; }),
                              values_.tunnels.end());
        FillTunnels(0);
    }
    values_.hosts.erase(values_.hosts.begin() + index);
    FillHosts(index);
}

void SettingsDialog::FillTunnels(int selected) {
    HWND list = Item(kIdTunnels);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < values_.tunnels.size(); ++i) {
        const Tunnel& t = values_.tunnels[i];
        SetRow(list, static_cast<int>(i),
               {Utf8ToWide(t.name), t.host.empty() ? std::wstring(L"(choose a host)") : Utf8ToWide(t.host),
                Utf8ToWide(DescribeTunnel(t))});
    }
    SelectRow(list, selected, static_cast<int>(values_.tunnels.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    UpdateButtons();
}

void SettingsDialog::EditTunnel(int index) {
    if (index >= static_cast<int>(values_.tunnels.size())) return;
    if (std::none_of(values_.hosts.begin(), values_.hosts.end(),
                     [](const Host& h) { return h.protocol == HostProtocol::Ssh; })) {
        MessageBoxW(hwnd_, L"Tunnels go through a saved SSH host. Add one on the Hosts page first.", L"Termi-nous",
                    MB_ICONINFORMATION);
        return;
    }
    TunnelEditor editor;
    editor.all = &values_.tunnels;
    editor.hosts = &values_.hosts;
    editor.index = index;
    if (index >= 0) editor.tunnel = values_.tunnels[static_cast<size_t>(index)];
    if (!editor.Run(hwnd_) || !hwnd_) return;
    if (index >= 0) {
        values_.tunnels[static_cast<size_t>(index)] = editor.tunnel;
    } else {
        values_.tunnels.push_back(editor.tunnel);
        index = static_cast<int>(values_.tunnels.size()) - 1;
    }
    FillTunnels(index);
}

void SettingsDialog::RemoveTunnel() {
    const int index = SelectedRow(kIdTunnels);
    if (index < 0 || index >= static_cast<int>(values_.tunnels.size())) return;
    values_.tunnels.erase(values_.tunnels.begin() + index);
    FillTunnels(index);
}

void SettingsDialog::FillPlugins(int selected) {
    HWND list = Item(kIdPlugins);
    pluginRows_ = values_.listPlugins ? values_.listPlugins() : std::vector<DialogSettings::PluginRow>{};
    filling_ = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < pluginRows_.size(); ++i) {
        const auto& p = pluginRows_[i];
        const std::wstring state = p.loaded ? L"Loaded" : p.problem.empty() ? L"Not loaded" : L"Couldn't load";
        SetRow(list, static_cast<int>(i), {Utf8ToWide(p.name), Utf8ToWide(p.version), state});
        LVITEMW item{};
        item.stateMask = LVIS_STATEIMAGEMASK;
        item.state = INDEXTOSTATEIMAGEMASK(p.loaded ? 2 : 1);
        SendMessageW(list, LVM_SETITEMSTATE, i, reinterpret_cast<LPARAM>(&item));
    }
    SelectRow(list, selected, static_cast<int>(pluginRows_.size()));
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    filling_ = false;
    UpdateButtons();
}

void SettingsDialog::TogglePlugin(int row, bool load) {
    if (row < 0 || row >= static_cast<int>(pluginRows_.size()) || !values_.setPluginLoaded) return;
    std::string error;
    const auto& p = pluginRows_[static_cast<size_t>(row)];
    if (!values_.setPluginLoaded(p.id, load, error) && !error.empty() && error != "Kept loaded.") {
        const std::wstring message = Utf8ToWide((load ? "Couldn't load " : "Couldn't unload ") + p.name + ". " + error);
        MessageBoxW(hwnd_, message.c_str(), L"Termi-nous", MB_ICONWARNING);
    }
    FillPlugins(row);  // shows how it really is now
}

void SettingsDialog::UpdateButtons() {
    const int section = SelectedRow(kIdList);
    const bool host = SelectedRow(kIdHosts) >= 0, serial = SelectedRow(kIdSerials) >= 0;
    // A disabled button must not keep the keyboard focus.
    auto enable = [&](int id, int fallback, bool on) {
        HWND button = Item(id);
        if (!on && GetFocus() == button) SetFocus(Item(fallback));
        EnableWindow(button, on);
    };
    enable(kIdUp, kIdList, section > 0);
    enable(kIdDown, kIdList, section >= 0 && section + 1 < static_cast<int>(values_.order.size()));
    enable(kIdEdit, kIdHosts, host);
    enable(kIdRemove, kIdHosts, host);
    // The plugin chosen: what it is, and whether it has settings to open.
    const int pluginRow = SelectedRow(kIdPlugins);
    const DialogSettings::PluginRow* plugin =
        pluginRow >= 0 && pluginRow < static_cast<int>(pluginRows_.size()) ? &pluginRows_[static_cast<size_t>(pluginRow)] : nullptr;
    enable(kIdPluginSettings, kIdPlugins, plugin && plugin->loaded && plugin->hasSettings);
    std::string about;
    if (plugin) about = plugin->description + (plugin->problem.empty() ? "" : "\n\n" + plugin->problem);
    else if (pluginRows_.empty()) about = "No plugins were found. They go in the \"plugins\" folder next to Termi-nous.exe.";
    SetText(pages_[kPlugins], kIdPluginAbout, about);
    const bool tunnel = SelectedRow(kIdTunnels) >= 0;
    enable(kIdTunnelEdit, kIdTunnels, tunnel);
    enable(kIdTunnelRemove, kIdTunnels, tunnel);
    enable(kIdSerialEdit, kIdSerials, serial);
    enable(kIdSerialRemove, kIdSerials, serial);
    const bool shortcut = SelectedRow(kIdShortcuts) >= 0;
    enable(kIdClear, kIdShortcuts, shortcut);
    enable(kIdDefault, kIdShortcuts, shortcut);
}

}  // namespace tn
