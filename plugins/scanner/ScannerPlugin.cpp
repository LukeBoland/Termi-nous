// The Network Scanner plugin: a window that looks for computers on the network and for open ports on them, and adds
// what it finds to the hosts directory for the other plugins.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include "../PluginKit.h"
#include "DialogKit.h"
#include "GuardedProc.h"
#include "Scan.h"

#pragma comment(lib, "iphlpapi.lib")

namespace {

using namespace tn;
using namespace tn::scan;

enum : WORD { kIdRange = 400, kIdPorts, kIdScan, kIdProgress, kIdStatus, kIdHosts, kIdAddAs, kIdAdd };
constexpr UINT_PTR kTimer = 1;

Scanner* g_scanner = nullptr;
HWND g_window = nullptr;
std::vector<Found> g_found;     // behind the list's rows
std::vector<Choice> g_choices;  // behind the ways to add the host selected
HelpAt g_help = kHelpTrouble;   // what the Help button opens
bool g_scanning = false;        // as last shown
std::string g_problem;          // of the scan, kept for its last line

HWND Item(int id) { return GetDlgItem(g_window, id); }

void SetStatus(const std::string& text) { SetText(g_window, kIdStatus, text); }

// This computer's network, by the first adapter that leads somewhere; empty if it isn't on one.
std::string SuggestRange() {
    ULONG size = 32768;
    std::vector<unsigned char> buffer;
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; tries < 3 && result == ERROR_BUFFER_OVERFLOW; ++tries) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_INET, flags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (result != NO_ERROR) return {};
    for (auto* a = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buffer.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || !a->FirstGatewayAddress || !a->FirstUnicastAddress) continue;
        const auto* u = a->FirstUnicastAddress;
        return LocalRange(ntohl(reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr), u->OnLinkPrefixLength);
    }
    return {};
}

int Selected() { return static_cast<int>(SendMessageW(Item(kIdHosts), LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED)); }

// The ways to add the host selected, the likeliest chosen. Left alone while they are the same.
void FillChoices() {
    const int row = Selected();
    std::vector<Choice> choices;
    if (row >= 0 && row < static_cast<int>(g_found.size())) choices = Choices(g_found[static_cast<size_t>(row)].ports);
    HWND combo = Item(kIdAddAs);
    const bool same = choices.size() == g_choices.size() &&
                      std::equal(choices.begin(), choices.end(), g_choices.begin(), [](const Choice& a, const Choice& b) { return a.label == b.label; });
    if (!same) {
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        for (const Choice& c : choices) SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(c.label).c_str()));
        SendMessageW(combo, CB_SETCURSEL, 0, 0);
        g_choices = std::move(choices);
    }
    EnableWindow(combo, !g_choices.empty());
    EnableWindow(Item(kIdAdd), !g_choices.empty());
}

std::wstring PortsText(const std::vector<int>& ports) {
    std::string out;
    size_t shown = 0;
    for (int p : ports) {
        if (++shown > 30) {
            out += ", and " + std::to_string(ports.size() - 30) + " more";
            break;
        }
        const char* service = ServiceName(p);
        out += (out.empty() ? "" : ", ") + std::to_string(p) + (service ? std::string(" ") + service : "");
    }
    return Utf8ToWide(out);
}

// What the scan has found and how far it is. Rows are only added, so the selection stays.
void Refresh() {
    const bool scanning = g_scanner->running();
    const std::vector<Found> now = g_scanner->Results();
    HWND list = Item(kIdHosts);
    bool changed = false;
    for (size_t i = 0; i < now.size(); ++i) {
        if (i < g_found.size() && now[i].name == g_found[i].name && now[i].ports == g_found[i].ports) continue;
        changed = true;
        const std::wstring address = Utf8ToWide(AddressText(now[i].address)), name = Utf8ToWide(now[i].name), ports = PortsText(now[i].ports);
        if (i >= g_found.size()) {
            SetRow(list, static_cast<int>(i), {address, name, ports});
        } else {
            ListView_SetItemText(list, static_cast<int>(i), 1, const_cast<wchar_t*>(name.c_str()));
            ListView_SetItemText(list, static_cast<int>(i), 2, const_cast<wchar_t*>(ports.c_str()));
        }
    }
    g_found = now;
    if (changed) FillChoices();
    for (const std::string& p : g_scanner->TakeProblems()) {
        LogError("Scanning", p);
        if (g_problem.empty()) g_problem = " " + p;
        g_help = HelpAt{"If something goes wrong"};
    }
    if (!scanning && !g_scanning) return;
    const size_t done = g_scanner->done(), total = std::max<size_t>(g_scanner->total(), 1);
    SendMessageW(Item(kIdProgress), PBM_SETPOS, done * 1000 / total, 0);
    const std::string hosts = std::to_string(now.size()) + (now.size() == 1 ? " computer" : " computers");
    if (scanning) {
        SetStatus("Scanning: " + std::to_string(done * 100 / total) + "%, " + hosts + " so far." + g_problem);
    } else {
        g_scanning = false;
        KillTimer(g_window, kTimer);
        SetDlgItemTextW(g_window, kIdScan, L"&Scan");
        SetStatus((done < total ? "Stopped. Found " : "Finished. Found ") + hosts + "." + g_problem);
    }
}

void StartOrStop() {
    if (g_scanner->running()) {
        g_scanner->Stop();
        Refresh();
        return;
    }
    std::vector<Target> targets;
    std::vector<int> ports;
    std::string error;
    const char* section = "Addresses to scan";
    if (ParseTargets(GetText(g_window, kIdRange), targets, error)) {
        section = "Ports to look for";
        if (ParsePorts(GetText(g_window, kIdPorts), ports, error) && targets.size() * (ports.size() + 1) > kMostChecks)
            error = std::to_string(targets.size()) + " addresses with " + std::to_string(ports.size()) +
                    " ports each is too much for one scan. Scan fewer addresses, or fewer ports.";
    }
    if (!error.empty()) {
        ErrorBox(g_window, Utf8ToWide(error), HelpAt{section}, L"Network Scanner");
        return;
    }
    SendMessageW(Item(kIdHosts), LVM_DELETEALLITEMS, 0, 0);
    g_found.clear();
    g_problem.clear();
    g_help = kHelpTrouble;
    FillChoices();
    g_scanner->Start(std::move(targets), std::move(ports));
    g_scanning = true;
    SetDlgItemTextW(g_window, kIdScan, L"&Stop");
    SetTimer(g_window, kTimer, 150, nullptr);
    Refresh();
}

void AddSelected() {
    const int row = Selected();
    const LRESULT chosen = SendMessageW(Item(kIdAddAs), CB_GETCURSEL, 0, 0);
    if (row < 0 || row >= static_cast<int>(g_found.size()) || chosen < 0 || chosen >= static_cast<LRESULT>(g_choices.size())) return;
    // A plugin's list of hosts open there would be saved over this without it.
    if (!IsWindowEnabled(plugin::MainWindow())) return SetStatus("Close the window that is open in Termi-nous first.");
    const Found& found = g_found[static_cast<size_t>(row)];
    const Choice& choice = g_choices[static_cast<size_t>(chosen)];
    const std::string host = found.typed.empty() ? AddressText(found.address) : found.typed;
    const TnHostApi* api = plugin::Host();
    char name[256] = {}, error[512] = {};
    const int result = api->AddHost(api->host, choice.plugin.c_str(), HostEntry(choice, host, found.name).Dump(0).c_str(), name,
                                    sizeof(name), error, sizeof(error));
    const std::string where = PluginName(choice.plugin);
    g_help = HelpAt{"Adding a host"};
    if (result == TN_HOST_ADDED) SetStatus(std::string(name) + " is added to " + where + ".");
    else if (result == TN_HOST_ALREADY) SetStatus(where + " has it already, as " + name + ".");
    else if (result == TN_HOST_PLUGIN_OFF)
        SetStatus(std::string(name) + " is saved for " + where + ", which is turned off. Turn it on in Settings, under Plugins, to use it.");
    else {
        LogError("Adding " + host + " to " + where, error);
        SetStatus(host + " couldn't be added to " + where + ". " + error);
        g_help = kHelpTrouble;
    }
}

INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_INITDIALOG: {
            g_window = hwnd;
            plugin::Host()->AddDialog(plugin::Host()->host, hwnd);
            SetColumns(Item(kIdHosts), {{L"Address", 20}, {L"Name", 30}, {L"Open ports", 50}});
            SendMessageW(Item(kIdProgress), PBM_SETRANGE32, 0, 1000);
            SetText(hwnd, kIdRange, SuggestRange());
            SetText(hwnd, kIdPorts, kUsualPorts);
            SetStatus("Nothing is scanned until you choose Scan. Scan only networks that are yours, or that you may scan.");
            FillChoices();
            MONITORINFO mi{sizeof(mi)};
            RECT w{};
            if (GetMonitorInfoW(plugin::ActiveMonitor(), &mi) && GetWindowRect(hwnd, &w))
                // The terminal panel is always on top, so this window has to be as well.
                SetWindowPos(hwnd, HWND_TOPMOST, (mi.rcWork.left + mi.rcWork.right - (w.right - w.left)) / 2,
                             (mi.rcWork.top + mi.rcWork.bottom - (w.bottom - w.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
            return TRUE;
        }
        case WM_TIMER: Refresh(); return TRUE;
        case WM_NOTIFY: {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom != kIdHosts) return FALSE;
            if (n->code == LVN_ITEMCHANGED) FillChoices();
            else if (n->code == NM_DBLCLK) AddSelected();
            return TRUE;
        }
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case kIdScan: StartOrStop(); return TRUE;
                case kIdAdd: AddSelected(); return TRUE;
                case IDHELP: OpenHelp(g_help); return TRUE;
                case IDCANCEL: DestroyWindow(hwnd); return TRUE;
            }
            return FALSE;
        case WM_CLOSE: DestroyWindow(hwnd); return TRUE;
        case WM_DESTROY:
            KillTimer(hwnd, kTimer);
            g_scanner->Stop();
            return TRUE;
        case WM_NCDESTROY:
            g_window = nullptr;
            g_scanning = false;
            g_found.clear();
            g_choices.clear();
            g_help = kHelpTrouble;
            if (plugin::Host()) plugin::Host()->RemoveDialog(plugin::Host()->host, hwnd);
            return FALSE;
    }
    return FALSE;
}

void Show() {
    if (!g_scanner) return;
    if (!g_window) {
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS};
        InitCommonControlsEx(&icc);
        TemplateBuilder t(L"Network Scanner", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | DS_MODALFRAME, 0, 0, 400, 262);
        t.Add(kStatic, L"&Addresses:", kNoId, SS_LEFT, 8, 10, 44, 9);
        t.Add(kEditBox, L"", kIdRange, WS_TABSTOP | ES_AUTOHSCROLL, 56, 8, 270, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Ports:", kNoId, SS_LEFT, 8, 28, 44, 9);
        t.Add(kEditBox, L"", kIdPorts, WS_TABSTOP | ES_AUTOHSCROLL, 56, 26, 270, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Scan", kIdScan, WS_TABSTOP | BS_DEFPUSHBUTTON, 332, 7, 60, 15);
        t.Add(PROGRESS_CLASSW, L"", kIdProgress, 0, 8, 45, 384, 7);
        t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_NOPREFIX, 8, 56, 384, 19);
        t.Add(kStatic, L"&Computers found:", kNoId, SS_LEFT, 8, 78, 100, 9);
        t.Add(WC_LISTVIEWW, L"", kIdHosts,
              WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 89, 384, 145);
        t.Add(kStatic, L"Add &to:", kNoId, SS_LEFT, 8, 243, 28, 9);
        t.Add(kComboBox, L"", kIdAddAs, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 38, 241, 140, 160);
        t.Add(kButton, L"A&dd", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 182, 240, 50, 15);
        t.Add(kButton, L"&Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 280, 240, 54, 15);
        t.Add(kButton, L"Close", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 338, 240, 54, 15);
        CreateDialogIndirectParamW(GetModuleHandleW(nullptr), t.get(), nullptr, GuardedDialogProc<Proc>, 0);
    }
    if (!g_window) return plugin::ErrorBanner("The Network Scanner window couldn't be opened: " + WideToUtf8(LastErrorMessage()));
    ShowWindow(g_window, SW_SHOWNORMAL);
    SetForegroundWindow(g_window);
}

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    g_scanner = new Scanner;
    return 1;
}

void Unload() {
    if (g_window) DestroyWindow(g_window);
    delete g_scanner;  // stops it, and waits for its threads
    g_scanner = nullptr;
    plugin::Host() = nullptr;
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand open{"open", "Network Scanner...", nullptr};
    add(context, &open);
}

void RunCommand(const char* id) {
    if (id && std::string(id) == "open") Show();
}

void ShowSettings(void*) { Show(); }

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    plugin::ProvideSettingsTab(
        context, provide, "Network Scanner",
        "Finds computers on the network and their open ports, and adds them as hosts for the other plugins.",
        "What it adds is kept in the hosts directory, \"hostDirectory\" in settings.json, which those plugins read.",
        {{"This computer's network", SuggestRange()}, {"Scanning", g_scanner && g_scanner->running() ? "Yes" : "No"}},
        {{"open", "Open Network Scanner..."}});
}

int RunSettingsAction(const char* id, void*) {
    if (!id || std::string(id) != "open") return 0;
    Show();
    return 1;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "scanner",
    "Network Scanner",
    "Finds computers on the network and the ports open on them, and adds them as hosts for the other plugins.",
    "1.0",
    Load,
    nullptr,  // CanUnload: a scan is stopped
    Unload,
    nullptr,  // sections
    nullptr,  // profiles
    nullptr,  // section menus
    nullptr,
    nullptr,  // variants
    nullptr,  // sessions
    Commands,
    RunCommand,
    ShowSettings,
    nullptr,  // BarMarkClicked
    nullptr,  // SettingsChanged
    nullptr,  // VariantChosen
    nullptr,  // HandleAction
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
