#include "TftpWindow.h"

#include "DialogKit.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <cstdlib>
#include <ctime>

#include "Utf.h"
#include "GuardedProc.h"

#pragma comment(lib, "iphlpapi.lib")

namespace tn {

namespace {

enum : WORD {
    kIdFolder = 300, kIdBrowse, kIdOpenFolder, kIdAddress, kIdPort, kIdUploads, kIdOverwrite, kIdStartStop, kIdFirewall,
    kIdStatus, kIdTransfers, kIdClear,
};

// This computer's IPv4 addresses, with the name of the network each is on.
std::vector<std::pair<std::string, std::wstring>> LocalAddresses() {
    std::vector<std::pair<std::string, std::wstring>> out;
    ULONG size = 16384;
    std::vector<unsigned char> buf(size);
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    auto* list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    if (GetAdaptersAddresses(AF_INET, flags, nullptr, list, &size) == ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    }
    if (GetAdaptersAddresses(AF_INET, flags, nullptr, list, &size) != NO_ERROR) return out;
    for (auto* a = list; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            char ip[64] = {};
            const auto* in = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
            if (!InetNtopA(AF_INET, &in->sin_addr, ip, sizeof(ip))) continue;
            out.push_back({ip, a->FriendlyName ? a->FriendlyName : L""});
        }
    }
    return out;
}

std::wstring DefaultFolder() {
    PWSTR home = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &home))) out = std::wstring(home) + L"\\TFTP";
    CoTaskMemFree(home);
    return out;
}

// Runs a program without a window and returns its exit code, or -1.
int RunHidden(const std::wstring& commandLine) {
    std::wstring cmd = commandLine;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return -1;
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD code = static_cast<DWORD>(-1);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}

std::wstring SizeText(uint64_t bytes) {
    const wchar_t* units[] = {L"bytes", L"KB", L"MB", L"GB"};
    double v = static_cast<double>(bytes);
    int u = 0;
    while (v >= 1024.0 && u < 3) v /= 1024.0, ++u;
    wchar_t buf[32];
    swprintf_s(buf, u == 0 ? L"%.0f %s" : L"%.1f %s", v, units[u]);
    return buf;
}

}  // namespace

void TftpWindow::Show(HMONITOR monitor, TftpServer& server, const TftpSettings& initial,
                      std::function<void(const TftpSettings&)> save) {
    server_ = &server;
    save_ = std::move(save);
    if (hwnd_) {
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        SetForegroundWindow(hwnd_);
        Refresh();
        return;
    }
    monitor_ = monitor;
    initial_ = initial;
    if (initial_.folder.empty()) initial_.folder = DefaultFolder();
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);

    TemplateBuilder t(L"TFTP Server", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | DS_MODALFRAME, 0, 0, 380, 262);
    t.Add(kStatic, L"&Folder:", kNoId, SS_LEFT, 8, 10, 44, 9);
    t.Add(kEditBox, L"", kIdFolder, WS_TABSTOP | ES_AUTOHSCROLL, 56, 8, 222, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"&Browse...", kIdBrowse, WS_TABSTOP | BS_PUSHBUTTON, 282, 7, 44, 15);
    t.Add(kButton, L"&Open", kIdOpenFolder, WS_TABSTOP | BS_PUSHBUTTON, 330, 7, 42, 15);
    t.Add(kStatic, L"&Listen on:", kNoId, SS_LEFT, 8, 28, 44, 9);
    t.Add(kComboBox, L"", kIdAddress, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 56, 26, 222, 120);
    t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 286, 28, 20, 9);
    t.Add(kEditBox, L"", kIdPort, WS_TABSTOP | ES_NUMBER, 310, 26, 34, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"Let devices &upload files to the folder", kIdUploads, WS_TABSTOP | BS_AUTOCHECKBOX, 56, 44, 300, 11);
    t.Add(kButton, L"Let uploads &replace files that are already there", kIdOverwrite, WS_TABSTOP | BS_AUTOCHECKBOX, 56,
          57, 300, 11);
    t.Add(kButton, L"&Start", kIdStartStop, WS_TABSTOP | BS_DEFPUSHBUTTON, 56, 74, 60, 15);
    t.Add(kButton, L"Allow through Windows &Firewall...", kIdFirewall, WS_TABSTOP | BS_PUSHBUTTON, 120, 74, 140, 15);
    t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_NOPREFIX | SS_EDITCONTROL, 8, 94, 364, 27);
    t.Add(WC_LISTVIEWW, L"", kIdTransfers,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 124, 364, 110);
    t.Add(kButton, L"&Clear finished", kIdClear, WS_TABSTOP | BS_PUSHBUTTON, 8, 240, 60, 15);
    t.Add(kButton, L"&Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 260, 240, 54, 15);
    t.Add(kButton, L"Close", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 318, 240, 54, 15);
    CreateDialogIndirectParamW(GetModuleHandleW(nullptr), t.get(), nullptr, GuardedDialogProc<Proc>, reinterpret_cast<LPARAM>(this));
    if (!hwnd_) return;
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
}

void TftpWindow::Close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

void TftpWindow::CloseByUser() {
    // What was set without starting the server is kept as well (it was only saved on Start).
    if (hwnd_ && save_ && !server_->running()) {
        const TftpSettings s = FromControls();
        const bool changed = s.folder != initial_.folder || s.address != initial_.address || s.port != initial_.port ||
                             s.allowUploads != initial_.allowUploads || s.allowOverwrite != initial_.allowOverwrite;
        if (changed && s.port >= 1 && s.port <= 65535 && !s.folder.empty()) save_(s);
    }
    Close();
}

INT_PTR CALLBACK TftpWindow::Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        auto* self = reinterpret_cast<TftpWindow*>(lParam);
        self->hwnd_ = hwnd;
        if (self->onOpenClose) self->onOpenClose(hwnd, true);
        self->OnInit();
        return TRUE;
    }
    auto* self = reinterpret_cast<TftpWindow*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (!self) return FALSE;
    switch (msg) {
        case WM_COMMAND: self->OnCommand(LOWORD(wParam), HIWORD(wParam)); return TRUE;
        case WM_CLOSE: self->CloseByUser(); return TRUE;  // the server carries on
        case WM_NCDESTROY: {
            const HWND gone = self->hwnd_;
            self->hwnd_ = nullptr;
            if (self->onOpenClose) self->onOpenClose(gone, false);
            return FALSE;
        }
    }
    return FALSE;
}

void TftpWindow::OnInit() {
    SetDlgItemTextW(hwnd_, kIdFolder, initial_.folder.c_str());
    SetText(hwnd_, kIdPort, std::to_string(initial_.port));
    SendDlgItemMessageW(hwnd_, kIdPort, EM_LIMITTEXT, 5, 0);
    CheckDlgButton(hwnd_, kIdUploads, initial_.allowUploads ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(hwnd_, kIdOverwrite, initial_.allowOverwrite ? BST_CHECKED : BST_UNCHECKED);
    // Where to listen: everywhere, this computer only, or one network.
    std::vector<std::pair<std::string, std::wstring>> choices = {{"0.0.0.0", L"All networks"},
                                                                 {"127.0.0.1", L"This computer only"}};
    for (const auto& a : LocalAddresses()) choices.push_back(a);
    int selected = 0;
    for (size_t i = 0; i < choices.size(); ++i) {
        const std::wstring text = Utf8ToWide(choices[i].first) + (choices[i].second.empty() ? L"" : L"  (" + choices[i].second + L")");
        SendDlgItemMessageW(hwnd_, kIdAddress, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        addresses_.push_back(choices[i].first);
        if (choices[i].first == initial_.address) selected = static_cast<int>(i);
    }
    if (selected == 0 && initial_.address != "0.0.0.0") {
        // An address this computer doesn't have now: keep it, so that it isn't lost.
        const std::wstring text = Utf8ToWide(initial_.address) + L"  (not on this computer now)";
        SendDlgItemMessageW(hwnd_, kIdAddress, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        addresses_.push_back(initial_.address);
        selected = static_cast<int>(addresses_.size()) - 1;
    }
    SendDlgItemMessageW(hwnd_, kIdAddress, CB_SETCURSEL, static_cast<WPARAM>(selected), 0);
    SetColumns(GetDlgItem(hwnd_, kIdTransfers),
               {{L"Time", 13}, {L"Device", 20}, {L"File", 25}, {L"Direction", 13}, {L"Progress", 13}, {L"Result", 16}});
    firewall_ = FirewallAllows();

    MONITORINFO mi{sizeof(mi)};
    RECT w{};
    if (GetMonitorInfoW(monitor_, &mi) && GetWindowRect(hwnd_, &w)) {
        // The terminal panel is always on top, so this window has to be as well.
        SetWindowPos(hwnd_, HWND_TOPMOST, (mi.rcWork.left + mi.rcWork.right - (w.right - w.left)) / 2,
                     (mi.rcWork.top + mi.rcWork.bottom - (w.bottom - w.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    }
    UpdateControls();
    Refresh();
}

void TftpWindow::OnCommand(WORD id, WORD code) {
    if (id == kIdPort && code == EN_KILLFOCUS) {  // the rule is the port's: looked for again for another port
        firewall_ = FirewallAllows();
        UpdateControls();
        return;
    }
    switch (id) {
        case kIdStartStop: StartOrStop(); break;
        case kIdBrowse: Browse(); break;
        case kIdOpenFolder: {
            const std::wstring folder = FromControls().folder;
            if (!folder.empty()) ShellExecuteW(hwnd_, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        case kIdFirewall: AllowThroughFirewall(); break;
        case kIdClear:
            server_->ClearFinished();
            Refresh();
            break;
        case IDHELP: OpenHelp(problemHelp_); break;
        case IDCANCEL: CloseByUser(); break;
    }
}

TftpSettings TftpWindow::FromControls() const {
    TftpSettings s;
    std::wstring folder(32768, L'\0');
    folder.resize(static_cast<size_t>(GetDlgItemTextW(hwnd_, kIdFolder, folder.data(), static_cast<int>(folder.size()))));
    while (!folder.empty() && folder.back() == L' ') folder.pop_back();
    // A trailing "\" goes, but not a drive's own ("D:\"): "D:" alone is the folder in use on drive D.
    while (folder.size() > 1 && folder.back() == L'\\' && !(folder.size() == 3 && folder[1] == L':')) folder.pop_back();
    s.folder = folder;
    const LRESULT row = SendDlgItemMessageW(hwnd_, kIdAddress, CB_GETCURSEL, 0, 0);
    s.address = row >= 0 && row < static_cast<LRESULT>(addresses_.size()) ? addresses_[static_cast<size_t>(row)] : "0.0.0.0";
    s.port = std::atoi(GetText(hwnd_, kIdPort).c_str());
    s.allowUploads = IsDlgButtonChecked(hwnd_, kIdUploads) == BST_CHECKED;
    s.allowOverwrite = IsDlgButtonChecked(hwnd_, kIdOverwrite) == BST_CHECKED;
    return s;
}

void TftpWindow::StartOrStop() {
    problemHelp_ = kHelpTrouble;
    if (server_->running()) {
        server_->Stop();
        problem_.clear();
    } else {
        const TftpSettings s = FromControls();
        std::error_code ec;
        if (s.port < 1 || s.port > 65535) {
            problem_ = "The port must be between 1 and 65535. TFTP's own is 69.";
            problemHelp_ = HelpAt{"Settings"};
        } else if (s.folder.empty()) {
            problem_ = "Choose the folder to serve.";
            problemHelp_ = HelpAt{"Settings"};
        } else {
            if (!std::filesystem::is_directory(s.folder, ec)) {
                const std::wstring question = L"The folder " + s.folder + L" doesn't exist. Make it?";
                if (MessageBoxW(hwnd_, question.c_str(), L"TFTP Server", MB_ICONQUESTION | MB_YESNO) != IDYES) return;
                std::filesystem::create_directories(s.folder, ec);
            }
            std::string error;
            if (server_->Start(s, error)) {
                problem_.clear();
                if (save_) save_(s);
            } else {
                problem_ = error;
            }
        }
    }
    UpdateControls();
    Refresh();
}

void TftpWindow::Browse() {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return;
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dialog->SetTitle(L"Folder to serve over TFTP");
    IShellItem* item = nullptr;
    PWSTR path = nullptr;
    if (SUCCEEDED(dialog->Show(hwnd_)) && SUCCEEDED(dialog->GetResult(&item)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        SetDlgItemTextW(hwnd_, kIdFolder, path);
    CoTaskMemFree(path);
    if (item) item->Release();
    dialog->Release();
}

// By its full path: this one also runs as administrator.
std::wstring Netsh() {
    wchar_t system[MAX_PATH] = {};
    return GetSystemDirectoryW(system, MAX_PATH) ? std::wstring(system) + L"\\netsh.exe" : std::wstring();
}

bool TftpWindow::HasRule(const std::wstring& name) const {
    return RunHidden(L"\"" + Netsh() + L"\" advfirewall firewall show rule name=\"" + name + L"\"") == 0;
}

bool TftpWindow::FirewallAllows() const {
    const int port = FromControls().port;
    return port >= 1 && port <= 65535 && HasRule(tftp::FirewallRuleName(port));
}

void TftpWindow::AllowThroughFirewall() {
    const int port = FromControls().port;
    if (port < 1 || port > 65535) {
        ErrorBox(hwnd_, L"The port must be between 1 and 65535. TFTP's own is 69.", HelpAt{"Settings"}, L"TFTP Server");
        return;
    }
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    const bool removing = firewall_;
    const std::wstring portText = std::to_wstring(port);
    const std::wstring question =
        removing ? L"Remove the Windows Firewall rule that lets devices on other computers reach the TFTP server on "
                   L"UDP port " + portText + L"?\n\nWindows asks for administrator approval."
                 : L"Devices on other computers can only reach the TFTP server if Windows Firewall lets them.\n\n"
                   L"This adds a rule letting Termi-nous receive UDP on port " + portText +
                   L" only, on private and work (domain) networks, not on public ones such as cafés. Windows asks for "
                   L"administrator approval.\n\nAdd the rule?";
    if (MessageBoxW(hwnd_, question.c_str(), L"TFTP Server", MB_ICONQUESTION | MB_YESNO) != IDYES) return;
    // Run on its own, not through cmd, which would give parts of the program's path a meaning.
    const std::wstring netsh = Netsh();
    auto run = [&](const std::wstring& args) {
        SHELLEXECUTEINFOW sei{sizeof(sei)};
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.hwnd = hwnd_;
        sei.lpVerb = L"runas";
        sei.lpFile = netsh.c_str();
        sei.lpParameters = args.c_str();
        sei.nShow = SW_HIDE;
        if (!ShellExecuteExW(&sei) || !sei.hProcess) return false;
        WaitForSingleObject(sei.hProcess, 30000);
        CloseHandle(sei.hProcess);
        return true;
    };
    // The earlier versions' broader rule is removed as well, if it is there (Windows then asks twice).
    if (run(removing ? tftp::FirewallDeleteArguments(tftp::FirewallRuleName(port)) : tftp::FirewallAddArguments(port, self)) &&
        HasRule(tftp::kOldFirewallRule))
        run(tftp::FirewallDeleteArguments(tftp::kOldFirewallRule));
    firewall_ = FirewallAllows();
    if (firewall_ == removing)
        ErrorBox(hwnd_, removing ? L"The rule wasn't removed. Windows may not have given approval."
                                    : L"The rule wasn't added. Windows may not have given approval.", HelpAt{"If something goes wrong"}, L"TFTP Server");
    UpdateControls();
}

void TftpWindow::UpdateControls() {
    if (!hwnd_) return;
    const bool running = server_->running();
    for (int id : {kIdFolder, kIdBrowse, kIdAddress, kIdPort, kIdUploads, kIdOverwrite})
        EnableWindow(GetDlgItem(hwnd_, id), !running);
    SetDlgItemTextW(hwnd_, kIdStartStop, running ? L"&Stop" : L"&Start");
    SetDlgItemTextW(hwnd_, kIdFirewall, firewall_ ? L"Remove the &Firewall rule..." : L"Allow through Windows &Firewall...");
    EnableWindow(GetDlgItem(hwnd_, kIdFirewall), TRUE);
}

void TftpWindow::Refresh() {
    if (!hwnd_) return;
    UpdateControls();
    const auto transfers = server_->Transfers();
    int active = 0;
    for (const auto& t : transfers) active += t.state == TftpTransfer::Running;
    std::wstring status;
    if (server_->running()) {
        const TftpSettings& s = server_->settings();
        status = L"Serving " + s.folder + L" on " + Utf8ToWide(s.address) + L":" + std::to_wstring(server_->port());
        if (s.address == "0.0.0.0") status += L", all networks";
        status += s.allowUploads ? L". Devices can download and upload." : L". Devices can only download.";
        if (active) status += L" " + std::to_wstring(active) + (active == 1 ? L" transfer running." : L" transfers running.");
    } else {
        status = problem_.empty() ? L"Stopped." : Utf8ToWide(problem_);
    }
    SetDlgItemTextW(hwnd_, kIdStatus, status.c_str());

    HWND list = GetDlgItem(hwnd_, kIdTransfers);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    int row = 0;
    for (auto it = transfers.rbegin(); it != transfers.rend(); ++it, ++row) {  // newest first
        const TftpTransfer& t = *it;
        tm local{};
        const time_t when = static_cast<time_t>(t.started);
        localtime_s(&local, &when);
        wchar_t time[16];
        wcsftime(time, 16, L"%H:%M:%S", &local);
        std::wstring progress = SizeText(t.done);
        if (t.total) progress = std::to_wstring(t.done * 100 / t.total) + L"%";
        const std::wstring result = t.state == TftpTransfer::Running ? L"Running"
                                    : t.state == TftpTransfer::Done  ? L"Done"
                                                                     : L"Failed: " + Utf8ToWide(t.message);
        SetRow(list, row,
               {time, Utf8ToWide(t.peer), Utf8ToWide(t.file), t.upload ? L"From device" : L"To device", progress, result});
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
}

}  // namespace tn
