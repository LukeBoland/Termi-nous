// The Network Scanner plugin: a window that looks for computers on the network and for open ports on them, and adds
// what it finds to the host lookup list for the other plugins.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include <algorithm>

#include "../PluginKit.h"
#include "DialogKit.h"
#include "GuardedProc.h"
#include "HostLookup.h"
#include "Scan.h"
#include "ServicesDialog.h"

#pragma comment(lib, "iphlpapi.lib")

namespace {

using namespace tn;
using namespace tn::scan;

enum : WORD { kIdRange = 400, kIdPorts, kIdScan, kIdProgress, kIdStatus, kIdHosts, kIdAddAs, kIdAdd, kIdServices, kIdHand, kIdHandAdd, kIdScanOne };
constexpr UINT_PTR kTimer = 1, kAskTimer = 2;
constexpr char kServicesKey[] = "portServices";
constexpr char kAskedKey[] = "scannedPorts";  // the ports the user has been asked about

Scanner* g_scanner = nullptr;
HWND g_window = nullptr;
std::vector<Found> g_found;     // behind the list's rows
std::vector<Service> g_services;  // what is usually on each port
std::vector<Choice> g_choices;  // behind the ways to add the host selected
HelpAt g_help = kHelpTrouble;   // what the Help button opens
bool g_scanning = false;        // as last shown
std::string g_problem;          // of the scan, kept for its last line
int g_boxes = 0;                // windows open over this one: the plugin can't be unloaded from under them

struct BoxOpen {
    BoxOpen() { ++g_boxes; }
    ~BoxOpen() { --g_boxes; }
};
void Refuse(const std::string& error, const char* section) {
    BoxOpen open;
    ErrorBox(g_window, Utf8ToWide(error), HelpAt{section}, L"Network Scanner");
}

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
    if (row >= 0 && row < static_cast<int>(g_found.size())) choices = Choices(g_found[static_cast<size_t>(row)].ports, g_services);
    HWND combo = Item(kIdAddAs);
    if (choices != g_choices) {
        // One the user has chosen stays so when the scan finds another port; the first makes way for a likelier one.
        size_t chosen = 0;
        if (const LRESULT was = SendMessageW(combo, CB_GETCURSEL, 0, 0); was > 0 && was < static_cast<LRESULT>(g_choices.size()))
            chosen = static_cast<size_t>(std::find(choices.begin(), choices.end(), g_choices[static_cast<size_t>(was)]) - choices.begin());
        if (chosen >= choices.size()) chosen = 0;
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        for (const Choice& c : choices) SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(c.label).c_str()));
        SendMessageW(combo, CB_SETCURSEL, chosen, 0);
        g_choices = std::move(choices);
    }
    EnableWindow(combo, !g_choices.empty());
    EnableWindow(Item(kIdAdd), !g_choices.empty());
    EnableWindow(Item(kIdScanOne), row >= 0 && !g_scanning);
}

std::wstring PortsText(const std::vector<OpenPort>& ports) {
    std::string out;
    size_t shown = 0;
    for (const OpenPort& p : ports) {
        if (++shown > 30) {
            out += ", and " + std::to_string(ports.size() - 30) + " more";
            break;
        }
        out += (out.empty() ? "" : ", ") + PortText(p, g_services);
    }
    return Utf8ToWide(out);
}

std::wstring AddressShown(const Found& f) { return f.address ? Utf8ToWide(AddressText(f.address)) : std::wstring(); }

// The open ports in the list that no plugin has a host for, and that the user hasn't been asked about.
std::vector<NewPort> FindNewPorts() {
    std::set<std::pair<std::string, int>> saved;
    const TnHostApi* api = plugin::Host();
    for (const std::string& id : HostPlugins()) {
        std::string text(api->GetHosts(api->host, id.c_str(), nullptr, 0), '\0');
        Json hosts;
        if (text.empty()) continue;
        api->GetHosts(api->host, id.c_str(), text.data(), text.size());
        if (Json::Parse(text.c_str(), hosts)) saved.merge(HostPlaces(id, hosts));
    }
    return NewPorts(g_found, g_services, saved, plugin::Setting(kAskedKey));
}

// What the scan has found and how far it is. Rows are only added, so the selection stays.
void Refresh() {
    const bool scanning = g_scanner->running();
    const std::vector<Found> now = g_scanner->Results();
    HWND list = Item(kIdHosts);
    bool changed = false;
    for (size_t i = 0; i < now.size(); ++i) {
        if (i < g_found.size() && now[i] == g_found[i]) continue;
        changed = true;
        const std::wstring address = AddressShown(now[i]), name = Utf8ToWide(now[i].name), ports = PortsText(now[i].ports);
        if (i >= g_found.size()) {
            SetRow(list, static_cast<int>(i), {address, name, ports});
        } else {
            ListView_SetItemText(list, static_cast<int>(i), 0, const_cast<wchar_t*>(address.c_str()));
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
        SetStatus("Scanning: " + std::to_string(done * 100 / total) + "%, " + hosts + " in the list." + g_problem);
    } else {
        g_scanning = false;
        KillTimer(g_window, kTimer);
        SetDlgItemTextW(g_window, kIdScan, L"&Scan");
        FillChoices();
        SetStatus((done < total ? "Stopped: " : "Finished: ") + hosts + " in the list." + g_problem);
        if (!FindNewPorts().empty()) SetTimer(g_window, kAskTimer, 200, nullptr);
    }
}

void Start(std::vector<Target> targets, std::vector<int> ports, std::vector<Found> kept) {
    g_problem.clear();
    g_help = kHelpTrouble;
    std::set<int> known;
    for (const Service& s : g_services) known.insert(s.port);
    g_scanner->Start(std::move(targets), std::move(ports), std::move(known), std::move(kept));
    g_scanning = true;
    SetDlgItemTextW(g_window, kIdScan, L"&Stop");
    SetTimer(g_window, kTimer, 150, nullptr);
    Refresh();
    FillChoices();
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
    if (!error.empty()) return Refuse(error, section);
    std::vector<Found> kept = g_scanner->Results();
    std::erase_if(kept, [](const Found& f) { return !f.byHand; });
    SendMessageW(Item(kIdHosts), LVM_DELETEALLITEMS, 0, 0);
    g_found.clear();
    Start(std::move(targets), std::move(ports), std::move(kept));
}

// The ports of the computer selected, whether it answers a ping or not. The others stay as they are.
void ScanSelected() {
    const int row = Selected();
    if (g_scanner->running() || row < 0 || row >= static_cast<int>(g_found.size())) return;
    std::vector<int> ports;
    std::string error;
    if (!ParsePorts(GetText(g_window, kIdPorts), ports, error)) return Refuse(error, "Ports to look for");
    const Found& f = g_found[static_cast<size_t>(row)];
    Start({{f.typed, f.typed.empty() ? f.address : 0}}, std::move(ports), g_scanner->Results());
}

void AddByHand() {
    Target target;
    std::string error;
    if (!ParseHost(GetText(g_window, kIdHand), target, error)) return Refuse(error, "Adding a computer by hand");
    bool already = false;
    const size_t row = g_scanner->Add(target, already);
    Refresh();
    SelectRow(Item(kIdHosts), static_cast<int>(row), static_cast<int>(g_found.size()));
    const std::string name = target.name.empty() ? AddressText(target.address) : target.name;
    g_help = HelpAt{"Adding a computer by hand"};
    SetText(g_window, kIdHand, "");
    SetStatus(already ? name + " is in the list already: it is selected."
                      : name + " is in the list. Choose Scan Selected to look at its ports, or Add to save it for a plugin.");
}

// The settings may have been changed by hand too.
void ReadServices(bool tell) {
    std::vector<std::string> warnings;
    g_services = LoadServices(plugin::Setting(kServicesKey), &warnings);
    if (tell) plugin::Warn(warnings);
}

void ShowServicesChanged() {
    if (!g_window) return;
    for (size_t i = 0; i < g_found.size(); ++i) {
        const std::wstring ports = PortsText(g_found[i].ports);  // the macro is several statements: a temporary would be gone
        ListView_SetItemText(Item(kIdHosts), static_cast<int>(i), 2, const_cast<wchar_t*>(ports.c_str()));
    }
    FillChoices();
}

void EditServiceList() {
    std::vector<Service> edited = g_services;
    BoxOpen open;
    const std::string usual = UsualPorts(g_services);
    if (!EditServices(g_window, edited) || edited == g_services) return;
    std::string error;
    if (!plugin::SaveSetting(kServicesKey, ServicesToJson(edited), &error)) {
        LogError("Saving the port services", error);
        ErrorBox(g_window, Utf8ToWide("The list couldn't be saved: " + error), kHelpTrouble, L"Network Scanner");
        return;
    }
    g_services = std::move(edited);
    // The ports to look for follow the list, unless others were typed.
    if (GetText(g_window, kIdPorts) == usual) SetText(g_window, kIdPorts, UsualPorts(g_services));
    ShowServicesChanged();
}

// Whether to add the new ports as hosts, and for which plugins. "No" and "(don't add)" are remembered; closing the
// second window isn't an answer, so the next scan asks again.
void AskAboutNewPorts() {
    // Wait for a box open over this window, and don't come up under the hands of someone typing in a terminal.
    // There is no window in front while Windows changes from one to another.
    DWORD process = 0;
    const HWND front = GetForegroundWindow();
    GetWindowThreadProcessId(front, &process);
    if (g_boxes || g_scanning || IsIconic(g_window) || !front || (process == GetCurrentProcessId() && front != g_window)) return;
    KillTimer(g_window, kAskTimer);
    std::vector<NewPort> ports = FindNewPorts();
    if (ports.empty()) return;

    BoxOpen open;
    const bool one = ports.size() == 1;
    std::string text = one ? "A new open port was found:\n" : std::to_string(ports.size()) + " new open ports were found:\n";
    constexpr size_t kMostShown = 12;
    for (size_t i = 0; i < ports.size() && i < kMostShown; ++i)
        text += "\n" + (ports[i].name.empty() ? ports[i].host : ports[i].name) + ": " + PortText(ports[i].port, g_services);
    if (ports.size() > kMostShown) text += "\nand " + std::to_string(ports.size() - kMostShown) + " more";
    text += one ? "\n\nMake it available for direct connection?" : "\n\nMake them available for direct connection?";
    const HelpAt help{"New open ports"};
    g_help = help;
    const bool yes = ErrorBox(g_window, Utf8ToWide(text), help, L"Network Scanner", MB_ICONQUESTION | MB_YESNO) == IDYES;
    if (!g_window) return;
    if (yes && !ChoosePlugins(g_window, ports, g_services)) {
        if (g_window) SetStatus("Nothing was added. The next scan asks about the new ports again.");
        return;
    }
    if (!g_window) return;

    const TnHostApi* api = plugin::Host();
    size_t added = 0;
    std::string off, failed;
    std::vector<NewPort> answered;
    for (const NewPort& p : ports) {
        if (yes && !p.plugin.empty()) {
            char name[256] = {}, error[512] = {};
            const std::string entry = HostEntry({p.plugin, p.port.port, "", p.https}, p.host, p.name).Dump(0);
            const int result = api->AddHost(api->host, p.plugin.c_str(), entry.c_str(), name, sizeof(name), error, sizeof(error));
            if (result != TN_HOST_ADDED && result != TN_HOST_ALREADY && result != TN_HOST_PLUGIN_OFF) {
                LogError("Adding " + p.host + " to " + PluginName(p.plugin), error);
                if (failed.empty()) failed = " " + p.host + " couldn't be added to " + PluginName(p.plugin) + ". " + error;
                continue;  // and is asked about again
            }
            ++added;
            if (result == TN_HOST_PLUGIN_OFF && off.empty()) off = " " + PluginName(p.plugin) + " is turned off: turn it on in Settings, under Plugins, to use it.";
        }
        answered.push_back(p);
    }
    std::string error;
    if (!answered.empty() && !plugin::SaveSetting(kAskedKey, WithAsked(plugin::Setting(kAskedKey), answered), &error)) {
        LogError("Saving which ports were asked about", error);
        failed += " The answer couldn't be saved: " + error;
    }
    if (!failed.empty()) g_help = kHelpTrouble;
    if (!g_window) return;
    SetStatus((added == 0 ? "No new ports were added." : !off.empty() ? added == 1 ? "1 port is saved." : std::to_string(added) + " ports are saved." : added == 1 ? "1 port is in its plugin's tab, to connect to." :
                                                                      std::to_string(added) + " ports are in their plugins' tabs, to connect to.") +
              off + failed);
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
            SetColumns(Item(kIdHosts), {{L"Address", 20}, {L"Name", 30}, {L"Open ports, and what is probably on them", 50}});
            SendMessageW(Item(kIdProgress), PBM_SETRANGE32, 0, 1000);
            SetText(hwnd, kIdRange, SuggestRange());
            SetText(hwnd, kIdPorts, UsualPorts(g_services));
            SetStatus("Nothing is scanned until you choose Scan. Scan only networks that are yours, or that you may scan. "
                      "Ports can be single ones and ranges, such as 22, 80, 8000-8100.");
            FillChoices();
            MONITORINFO mi{sizeof(mi)};
            RECT w{};
            if (GetMonitorInfoW(plugin::ActiveMonitor(), &mi) && GetWindowRect(hwnd, &w))
                // The terminal panel is always on top, so this window has to be as well.
                SetWindowPos(hwnd, HWND_TOPMOST, (mi.rcWork.left + mi.rcWork.right - (w.right - w.left)) / 2,
                             (mi.rcWork.top + mi.rcWork.bottom - (w.bottom - w.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
            return TRUE;
        }
        case WM_TIMER:
            if (wParam == kAskTimer) AskAboutNewPorts();
            else Refresh();
            return TRUE;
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
                case kIdServices: EditServiceList(); return TRUE;
                case kIdHandAdd: AddByHand(); return TRUE;
                case kIdScanOne: ScanSelected(); return TRUE;
                case kIdHand:  // Enter there adds what is typed, rather than scan
                    if (HIWORD(wParam) == EN_SETFOCUS) SendMessageW(hwnd, DM_SETDEFID, kIdHandAdd, 0);
                    else if (HIWORD(wParam) == EN_KILLFOCUS) SendMessageW(hwnd, DM_SETDEFID, kIdScan, 0);
                    return TRUE;
                case IDHELP: OpenHelp(g_help); return TRUE;
                case IDCANCEL: DestroyWindow(hwnd); return TRUE;
            }
            return FALSE;
        case WM_CLOSE: DestroyWindow(hwnd); return TRUE;
        case WM_DESTROY:
            KillTimer(hwnd, kTimer);
            KillTimer(hwnd, kAskTimer);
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
        TemplateBuilder t(L"Network Scanner", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | DS_MODALFRAME, 0, 0, 400, 284);
        t.Add(kStatic, L"&Addresses:", kNoId, SS_LEFT, 8, 10, 62, 9);
        t.Add(kEditBox, L"", kIdRange, WS_TABSTOP | ES_AUTOHSCROLL, 72, 8, 254, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"&Ports and ranges:", kNoId, SS_LEFT, 8, 28, 62, 9);
        t.Add(kEditBox, L"", kIdPorts, WS_TABSTOP | ES_AUTOHSCROLL, 72, 26, 254, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"&Scan", kIdScan, WS_TABSTOP | BS_DEFPUSHBUTTON, 332, 7, 60, 15);
        t.Add(kButton, L"Port Ser&vices...", kIdServices, WS_TABSTOP | BS_PUSHBUTTON, 332, 25, 60, 15);
        t.Add(PROGRESS_CLASSW, L"", kIdProgress, 0, 8, 45, 384, 7);
        t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_NOPREFIX, 8, 56, 384, 19);
        t.Add(kStatic, L"&Computers found:", kNoId, SS_LEFT, 8, 78, 100, 9);
        t.Add(WC_LISTVIEWW, L"", kIdHosts,
              WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 89, 384, 145);
        t.Add(kStatic, L"&Not found? Name or address:", kNoId, SS_LEFT, 8, 241, 98, 9);
        t.Add(kEditBox, L"", kIdHand, WS_TABSTOP | ES_AUTOHSCROLL, 108, 239, 146, 13, WS_EX_CLIENTEDGE);
        t.Add(kButton, L"Add &by Hand", kIdHandAdd, WS_TABSTOP | BS_PUSHBUTTON, 260, 238, 62, 15);
        t.Add(kButton, L"Scan Se&lected", kIdScanOne, WS_TABSTOP | BS_PUSHBUTTON, 328, 238, 64, 15);
        t.Add(kStatic, L"Add &to:", kNoId, SS_LEFT, 8, 265, 28, 9);
        t.Add(kComboBox, L"", kIdAddAs, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 38, 263, 140, 160);
        t.Add(kButton, L"A&dd", kIdAdd, WS_TABSTOP | BS_PUSHBUTTON, 182, 262, 50, 15);
        t.Add(kButton, L"&Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 280, 262, 54, 15);
        t.Add(kButton, L"Close", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 338, 262, 54, 15);
        CreateDialogIndirectParamW(GetModuleHandleW(nullptr), t.get(), nullptr, GuardedDialogProc<Proc>, 0);
    }
    if (!g_window) return plugin::ErrorBanner("The Network Scanner window couldn't be opened: " + WideToUtf8(LastErrorMessage()));
    ShowWindow(g_window, SW_SHOWNORMAL);
    SetForegroundWindow(g_window);
}

int Load(const TnHostApi* host, char*, size_t) {
    plugin::Host() = host;
    g_scanner = new Scanner;
    ReadServices(true);
    return 1;
}

int CanUnload(char* why, size_t whySize) {
    if (g_boxes == 0) return 1;
    plugin::CopyOut("Close the window that is open over the Network Scanner, then try again.", why, whySize);
    return 0;
}

void SettingsChanged() {
    ReadServices(true);
    ShowServicesChanged();
}

void Unload() {
    if (g_window) DestroyWindow(g_window);
    delete g_scanner;  // stops it, and waits for its threads
    Sleep(50);         // one of WinHTTP's may still be on its way out of the callback here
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

// For other plugins, such as the Network Map: "available" says that the scanner is there, and "scan" scans one computer.
int HandleAction(const char* actionId, const char* payload, char* error, size_t errorSize) {
    const std::string action = actionId ? actionId : "", host = payload ? payload : "";
    if (action == "available") return 1;
    const auto fail = [&](const std::string& why) {
        plugin::CopyOut(why, error, errorSize);
        return 0;
    };
    if (action != "scan" || !g_scanner) return fail("The Network Scanner can't do that.");
    std::vector<Target> targets;
    std::string why;
    if (!ParseTargets(host, targets, why)) return fail(why);
    if (targets.size() != 1) return fail("Only one computer can be scanned this way.");
    if (g_boxes) return fail("Close the box that is open over the Network Scanner first.");
    if (g_scanner->running()) return fail("The Network Scanner is busy with another scan. Stop it, or wait until it is done.");
    Show();
    if (!g_window) return fail("The Network Scanner window couldn't be opened.");
    SetText(g_window, kIdRange, host);
    StartOrStop();
    return 1;
}

void ShowSettings(void*) { Show(); }

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    plugin::ProvideSettingsTab(
        context, provide, "Network Scanner",
        "Finds computers on the network and their open ports, and adds them as hosts for the other plugins.",
        "What it adds is kept in the host lookup list, \"hostLookup\" in settings.json, where those plugins look their hosts up. "
        "What each port is for is kept in \"portServices\", if you have changed it.",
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
    CanUnload,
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
    SettingsChanged,
    nullptr,  // VariantChosen
    HandleAction,
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
