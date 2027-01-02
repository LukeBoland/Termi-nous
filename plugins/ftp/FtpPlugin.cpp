// The FTP plugin: a window for the files on an FTP server, over TLS (FTPS) unless a site is set to plain FTP. Sites are
// saved under "ftpSites" in settings.json; passwords are asked for, or read from the saved entry a site names (passwordFrom),
// and kept in memory only while connected.
#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "DialogKit.h"
#include "FileNames.h"
#include "FtpClient.h"
#include "FtpCore.h"
#include "SecretVault.h"
#include "Timezone.h"
#include "Utf.h"
#include "GuardedProc.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")

namespace {

using namespace tn;
using namespace tn::ftp;

enum : WORD {
    kIdSite = 100, kIdConnect, kIdDisconnect, kIdNewSite, kIdEditSite, kIdRemoveSite,
    kIdPath = 110, kIdGo, kIdUp, kIdRefresh,
    kIdList = 120,
    kIdDownload = 130, kIdUpload, kIdNewFolder, kIdRename, kIdDelete, kIdCancel,
    kIdStatus = 140, kIdProdBanner = 145,
    // The site box.
    kIdName = 200, kIdHost, kIdPort, kIdUser, kIdSecurity, kIdFolder, kIdPasswordFrom, kIdChoosePassword,
    kIdProduction, kIdTimezone,
    // Asking for a password or a name.
    kIdAnswer = 300,
};

HWND g_window = nullptr;
plugin::Mailbox g_mailbox;
std::vector<Site> g_sites;
std::vector<Json> g_unreadSites;  // entries of ftpSites that couldn't be read: written back as they were, not dropped
Site g_at;                    // the site connected to: a copy, as the settings can change while it is
std::string g_password;       // its password, while connected, to connect again after the server drops an idle one
bool g_connected = false;
std::string g_folder;         // the folder shown
std::vector<Entry> g_entries;
std::wstring g_downloadFolder;
HBRUSH g_prodBrush = nullptr;
bool g_prodBannerShown = false;

// The worker: one job at a time on the connection, the results handed back to the window's thread.
std::unique_ptr<Client> g_client;
std::thread g_thread;
std::mutex g_lock;
std::condition_variable g_wake;
std::deque<std::function<void()>> g_jobs;   // for the worker
std::deque<std::function<void()>> g_done;   // for the window
bool g_stop = false;
int g_busy = 0;                             // jobs queued or running, counted on the window's thread
bool g_reread = false;                      // the settings changed while busy: read them once it isn't
std::atomic<bool> g_cancel{false};

void Worker() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(g_lock);
            g_wake.wait(lock, [] { return g_stop || !g_jobs.empty(); });
            if (g_stop) return;
            job = std::move(g_jobs.front());
            g_jobs.pop_front();
        }
        job();
    }
}

// Hands `done` to the window's thread.
void Hand(std::function<void()> done) {
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_done.push_back(std::move(done));
    }
    g_mailbox.Post();
}

void UpdateButtons();
void SettingsChanged();
void Layout();
void SetStatus(const std::string& text);

const Site* ActiveSite() {
    if (g_connected) return &g_at;
    if (!g_window) return nullptr;
    const int sel = static_cast<int>(SendMessageW(GetDlgItem(g_window, kIdSite), CB_GETCURSEL, 0, 0));
    return sel >= 0 && sel < static_cast<int>(g_sites.size()) ? &g_sites[static_cast<size_t>(sel)] : nullptr;
}

std::string ActiveEffectiveTimezone() {
    const Site* s = ActiveSite();
    return EffectiveTimezone(s ? s->timezone : std::string(), std::string());
}

void UpdateProductionBanner() {
    if (!g_window) return;
    const Site* s = ActiveSite();
    const bool prod = s && s->production;
    const std::string effTz = ActiveEffectiveTimezone();
    const std::string clock = effTz.empty() ? std::string() : FormatCurrentTimezoneBadge(effTz);
    HWND banner = GetDlgItem(g_window, kIdProdBanner);
    if (banner) {
        if (prod) {
            std::string msg = "  \xE2\x9A\xA0 PRODUCTION SYSTEM \xE2\x80\x94 " + s->name + " (" + s->host + ")";
            if (!clock.empty()) msg += "   [" + clock + "]";
            SetWindowTextW(banner, Utf8ToWide(msg).c_str());
        }
        ShowWindow(banner, prod ? SW_SHOW : SW_HIDE);
    }
    std::string title = prod ? "[PRODUCTION] FTP" : "FTP";
    if (!clock.empty()) title += "  (" + clock + ")";
    SetWindowTextW(g_window, Utf8ToWide(title).c_str());
    if (prod != g_prodBannerShown) {
        g_prodBannerShown = prod;
        Layout();
    }
}

// Runs `job` on the worker; what it hands back runs on the window's thread, and the job counts as done after it.
void Run(std::function<void()> job) {
    if (!g_thread.joinable()) {
        g_stop = false;
        g_client = std::make_unique<Client>();
        g_thread = std::thread(Worker);
    }
    ++g_busy;
    g_cancel = false;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_jobs.push_back([job = std::move(job)] {
            std::string why;
            if (!Guarded("An unexpected error", job, &why))
                Hand([why] { SetStatus("That stopped because of an unexpected error: " + why); });
            Hand([] {
                --g_busy;
                if (g_reread) SettingsChanged();
                UpdateButtons();
            });
        });
    }
    g_wake.notify_one();
    UpdateButtons();
}

void Drain(WPARAM, LPARAM) {
    for (;;) {
        std::function<void()> done;
        {
            std::lock_guard<std::mutex> lock(g_lock);
            if (g_done.empty()) return;
            done = std::move(g_done.front());
            g_done.pop_front();
        }
        done();
    }
}

void StopWorker() {
    if (!g_thread.joinable()) return;
    if (g_client) g_client->Abort();
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_stop = true;
        g_jobs.clear();
    }
    g_wake.notify_one();
    g_thread.join();
    g_client.reset();
    std::lock_guard<std::mutex> lock(g_lock);
    g_done.clear();
    g_busy = 0;
}

void WipePassword() {
    SecureZeroMemory(g_password.data(), g_password.size());
    g_password.clear();
}

HWND Item(int id) { return GetDlgItem(g_window, id); }

void SetStatus(const std::string& text) {
    if (g_window) SetDlgItemTextW(g_window, kIdStatus, Utf8ToWide(text).c_str());
}

// Why something failed, in the error log too, unless the user stopped it.
// Some reasons end in a full stop, and some don't.
std::string Sentence(const std::string& s) { return s.empty() || s.back() == '.' ? s : s + "."; }

void LogFailure(const std::string& doing, const std::string& why) {
    if (!g_cancel) LogError(doing, why);
}

std::string FormatSize(uint64_t bytes) {
    const char* units[] = {"bytes", "KB", "MB", "GB", "TB"};
    double v = static_cast<double>(bytes);
    int u = 0;
    while (v >= 1024 && u < 4) {
        v /= 1024;
        ++u;
    }
    char buf[32];
    if (u == 0) snprintf(buf, sizeof(buf), "%llu %s", static_cast<unsigned long long>(bytes), bytes == 1 ? "byte" : "bytes");
    else snprintf(buf, sizeof(buf), v < 10 ? "%.1f %s" : "%.0f %s", v, units[u]);
    return buf;
}

std::wstring FormatTime(const Entry& e) {
    if (e.modified < 0) return {};
    if (e.modifiedUtc) {
        const std::string effTz = ActiveEffectiveTimezone();
        if (!effTz.empty()) {
            std::string formatted;
            if (FormatUnixTimeInTimezone(e.modified, effTz, formatted, true)) return Utf8ToWide(formatted);
        }
    }
    // Seconds since 1970 as a FILETIME (100 ns since 1601).
    ULARGE_INTEGER u;
    u.QuadPart = (static_cast<uint64_t>(e.modified) + 11644473600ull) * 10000000ull;
    FILETIME ft{u.LowPart, u.HighPart}, local = ft;
    if (e.modifiedUtc) FileTimeToLocalFileTime(&ft, &local);
    SYSTEMTIME st;
    if (!FileTimeToSystemTime(&local, &st)) return {};
    wchar_t date[64] = {}, time[64] = {};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, nullptr, date, 64, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, time, 64);
    return std::wstring(date) + L" " + time;
}

// The selected rows of the list, as indexes into g_entries.
std::vector<int> SelectedRows() {
    std::vector<int> rows;
    HWND list = Item(kIdList);
    int row = -1;
    while ((row = static_cast<int>(SendMessageW(list, LVM_GETNEXTITEM, static_cast<WPARAM>(row), LVNI_SELECTED))) >= 0)
        if (row < static_cast<int>(g_entries.size())) rows.push_back(row);
    return rows;
}

void UpdateButtons() {
    if (!g_window) return;
    const bool idle = g_busy == 0;
    const bool site = SendMessageW(Item(kIdSite), CB_GETCURSEL, 0, 0) >= 0;
    const bool any = !SelectedRows().empty();
    EnableWindow(Item(kIdConnect), idle && site);
    EnableWindow(Item(kIdDisconnect), g_connected);
    EnableWindow(Item(kIdEditSite), idle && site);
    EnableWindow(Item(kIdRemoveSite), idle && site);
    EnableWindow(Item(kIdSite), idle);
    for (int id : {kIdPath, kIdGo, kIdUp, kIdRefresh, kIdUpload, kIdNewFolder}) EnableWindow(Item(id), idle && g_connected);
    for (int id : {kIdDownload, kIdDelete}) EnableWindow(Item(id), idle && g_connected && any);
    EnableWindow(Item(kIdRename), idle && g_connected && SelectedRows().size() == 1);
    ShowWindow(Item(kIdCancel), idle ? SW_HIDE : SW_SHOW);
    UpdateProductionBanner();
}

void FillSites() {
    if (!g_window) return;
    HWND combo = Item(kIdSite);
    const int keep = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (const Site& s : g_sites) {
        const std::string label = (s.production ? "[PROD] " : "") + s.name + "  (" +
                                  (s.user.empty() ? "" : s.user + "@") + s.host +
                                  (s.security == Security::kNone ? ", plain FTP)" : ")");
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(label).c_str()));
    }
    const int count = static_cast<int>(g_sites.size());
    SendMessageW(combo, CB_SETCURSEL, keep >= 0 && keep < count ? keep : (count ? 0 : -1), 0);
    UpdateButtons();
}

void LoadSites() {
    g_sites.clear();
    g_unreadSites.clear();
    const Json list = plugin::Hosts();
    for (size_t i = 0; list.isArray() && i < list.size(); ++i) {
        Site s;
        if (SiteFromJson(list.at(i), s)) g_sites.push_back(std::move(s));
        else g_unreadSites.push_back(list.at(i));
    }
}

bool SaveSites() {
    std::string error;
    Json list = SitesToJson(g_sites);
    for (const Json& unread : g_unreadSites) list.push(unread);
    if (plugin::SaveHosts(list, &error)) return true;
    SetStatus("The sites couldn't be saved: " + error);
    return false;
}

void FillList() {
    if (!g_window) return;
    HWND list = Item(kIdList);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
    for (size_t i = 0; i < g_entries.size(); ++i) {
        const Entry& e = g_entries[i];
        const std::wstring size = e.folder ? L"Folder" : e.link ? L"Link" : e.hasSize ? Utf8ToWide(FormatSize(e.size)) : L"";
        SetRow(list, static_cast<int>(i), {Utf8ToWide(e.name), size, FormatTime(e)});
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    SetDlgItemTextW(g_window, kIdPath, Utf8ToWide(g_folder).c_str());
    UpdateButtons();
}

// Connects again if the server dropped the connection (as servers do with idle ones), on the worker thread.
bool Ready(const Site& site, const std::string& password, std::string& error) {
    if (g_client->connected()) return true;
    return g_client->Connect(site, password, error);
}

// Lists `folder` and shows it, or says why not. `after`, if given, is shown once it is listed, in place of how many
// items there are: the result of what changed it.
void Open(const std::string& folder, const std::string& after = std::string()) {
    if (!g_connected) return;
    SetStatus("Reading " + folder + "...");
    Run([site = g_at, password = g_password, folder, after]() mutable {
        std::string error;
        std::vector<Entry> entries;
        const bool ok = Ready(site, password, error) && g_client->List(folder, entries, error);
        SecureZeroMemory(password.data(), password.size());
        Hand([ok, folder, entries = std::move(entries), error, after] {
            if (!ok) {
                LogFailure("Reading the folder " + folder, error);
                SetStatus(after.empty() ? error : after + " " + error);
                return;
            }
            g_folder = folder;
            g_entries = entries;
            FillList();
            const size_t n = entries.size();
            SetStatus(after.empty() ? std::to_string(n) + (n == 1 ? " item" : " items") + " in " + folder : after);
        });
    });
}

// A box with one line to fill in: a password (shown as dots) or a name. False if cancelled.
bool Ask(const std::wstring& title, const std::wstring& label, bool secret, std::string& value) {
    struct Box {
        std::string value;
        bool secret;
        static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            if (msg == WM_INITDIALOG) {
                SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
                auto* self = reinterpret_cast<Box*>(lParam);
                SetText(hwnd, kIdAnswer, self->value);
                CenterOnOwner(hwnd);
                SetFocus(GetDlgItem(hwnd, kIdAnswer));
                SendDlgItemMessageW(hwnd, kIdAnswer, EM_SETSEL, 0, -1);
                return FALSE;
            }
            auto* self = reinterpret_cast<Box*>(GetWindowLongPtrW(hwnd, DWLP_USER));
            if (!self || msg != WM_COMMAND) return FALSE;
            const int id = LOWORD(wParam);
            if (id == IDOK) self->value = GetText(hwnd, kIdAnswer);
            if (id == IDOK || id == IDCANCEL) {
                if (self->secret) SetDlgItemTextW(hwnd, kIdAnswer, L"");
                EndDialog(hwnd, id);
                return TRUE;
            }
            return FALSE;
        }
    } box{value, secret};
    TemplateBuilder t(title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 232, 66);
    t.Add(kStatic, label.c_str(), kNoId, SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 10, 8, 212, 9);
    t.Add(kEditBox, L"", kIdAnswer, WS_TABSTOP | ES_AUTOHSCROLL | (secret ? ES_PASSWORD : 0), 10, 22, 212, 13,
          WS_EX_CLIENTEDGE);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 44, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 44, 54, 15);
    const INT_PTR r = DialogBoxIndirectParamW(plugin::Module(), t.get(), g_window, GuardedDialogProc<Box::Proc>, reinterpret_cast<LPARAM>(&box));
    if (r != IDOK) {
        SecureZeroMemory(box.value.data(), box.value.size());
        return false;
    }
    value = std::move(box.value);
    return true;
}

void Disconnect() {
    if (g_thread.joinable()) {
        g_client->Abort();
        Run([] { g_client->Quit(); });
    }
    g_connected = false;
    WipePassword();
    g_entries.clear();
    g_folder.clear();
    FillList();
    SetStatus("Not connected.");
}

// Connects to the chosen site: with the password given, or its saved one (passwordFrom) unless `skipSaved`, or one asked
// for. A saved password that is refused leads to asking.
void Connect(const std::string& passwordGiven = std::string(), bool asked = false, bool skipSaved = false) {
    const int index = static_cast<int>(SendMessageW(Item(kIdSite), CB_GETCURSEL, 0, 0));
    if (index < 0 || index >= static_cast<int>(g_sites.size())) return;
    if (g_connected) Disconnect();
    const Site site = g_sites[static_cast<size_t>(index)];
    std::string password = passwordGiven;
    bool fromRef = false;
    if (!site.user.empty() && !asked && !skipSaved && !site.passwordFrom.empty()) {
        std::string why;
        fromRef = plugin::ReadSavedPassword(site.passwordFrom, "to connect to " + site.name, g_window, password, why);
        if (!fromRef) SetStatus(why);
    }
    if (!site.user.empty() && !asked && !fromRef) {
        if (!Ask(L"Connect to " + Utf8ToWide(site.name), L"The password of " + Utf8ToWide(site.user) + L" on " +
                     Utf8ToWide(site.host) + L":", true, password))
            return;
    }
    SetStatus("Connecting to " + site.host + "...");
    Run([site, password, fromRef]() mutable {
        std::string error;
        const bool ok = g_client->Connect(site, password, error);
        const Failure failure = g_client->failure();
        const std::string fingerprint = g_client->fingerprint(), home = g_client->home();
        const bool tls = site.security != Security::kNone, windowsTrusted = g_client->windowsTrusted();
        Hand([ok, error, failure, fingerprint, home, site, password, tls, windowsTrusted, fromRef]() mutable {
            if (ok) {
                g_at = site;
                g_password = password;
                g_connected = true;
                SetStatus("Connected" + std::string(tls ? (windowsTrusted ? ", over TLS." : ", over TLS (a certificate you trusted).")
                                                        : ", over plain FTP: not protected."));
                Open(site.folder.empty() ? home : site.folder);
            } else if (failure == Failure::kUntrustedCertificate && !fingerprint.empty()) {
                const std::wstring text = Utf8ToWide(error) + L"\n\nIts SHA-256 fingerprint is\n" + Utf8ToWide(fingerprint) +
                                          L"\n\nTrust this certificate for " + Utf8ToWide(site.name) +
                                          L" from now on? Only if the server's owner can tell you it is theirs: "
                                          L"otherwise someone could be in the middle, reading the password.";
                if (ErrorBox(g_window, text, kHelpTrouble, L"FTP: Certificate Not Trusted", MB_YESNO | MB_ICONWARNING |
                             MB_DEFBUTTON2) == IDYES) {
                    for (Site& s : g_sites)
                        if (s == site) s.certificate = fingerprint;
                    if (SaveSites()) {
                        FillSites();
                        Connect(password, true);
                    }
                } else {
                    SetStatus("Not connected: the certificate isn't trusted.");
                }
            } else if (failure == Failure::kLogin && fromRef) {
                SetStatus("The password from " + site.passwordFrom + " was refused.");
                Connect(std::string(), false, true);  // ask instead
            } else {
                LogFailure("Connecting to " + site.name + " (" + site.host + ":" + std::to_string(site.port) + ")", error);
                SetStatus(error);
            }
            SecureZeroMemory(password.data(), password.size());
        });
    });
    SecureZeroMemory(password.data(), password.size());
}

// The progress of a transfer, shown in the status line no more than a few times a second; false once cancelled.
Progress ShowProgress(const std::string& doing) {
    auto last = std::make_shared<ULONGLONG>(0);
    return [doing, last](uint64_t done, uint64_t total) {
        const ULONGLONG now = GetTickCount64();
        if (now - *last >= 200) {
            *last = now;
            std::string text = doing + ": " + FormatSize(done);
            if (total) text += " of " + FormatSize(total) + " (" + std::to_string(done * 100 / total) + "%)";
            Hand([text] { SetStatus(text); });
        }
        return !g_cancel.load();
    };
}

std::wstring DownloadsFolder() {
    PWSTR path = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &path))) out = path;
    CoTaskMemFree(path);
    return out;
}

void Download() {
    const std::vector<int> rows = SelectedRows();
    if (rows.empty() || !g_connected) return;
    std::wstring folder = g_downloadFolder.empty() ? DownloadsFolder() : g_downloadFolder;
    if (!plugin::PickFolder(g_window, L"Download to", folder)) return;
    g_downloadFolder = folder;
    std::vector<Entry> items;
    int existing = 0;
    for (int r : rows) {
        const Entry& e = g_entries[static_cast<size_t>(r)];
        if (e.link) continue;
        items.push_back(e);
        std::error_code ec;
        if (std::filesystem::exists(std::filesystem::path(folder) / Utf8ToWide(WindowsFileName(e.name)), ec)) ++existing;
    }
    if (items.empty()) {
        SetStatus("Links aren't downloaded; open the folder or file they lead to instead.");
        return;
    }
    if (existing) {
        const std::wstring text = std::to_wstring(existing) + (existing == 1 ? L" of them is" : L" of them are") +
                                  L" already in " + folder + L". Replace " + (existing == 1 ? L"it?" : L"them?");
        if (MessageBoxW(g_window, text.c_str(), L"FTP: Download", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    }
    Run([site = g_at, password = g_password, items, folder, from = g_folder]() mutable {
        std::string error;
        int files = 0, folders = 0, skipped = 0;
        bool ok = Ready(site, password, error);
        SecureZeroMemory(password.data(), password.size());
        for (const Entry& e : items) {
            if (!ok) break;
            const std::filesystem::path to = std::filesystem::path(folder) / Utf8ToWide(WindowsFileName(e.name));
            if (e.folder) {
                Client::TreeCount count;
                ok = g_client->DownloadFolder(Join(from, e.name), to, ShowProgress("Downloading " + e.name), count, error);
                files += count.files;
                folders += count.folders;
                skipped += count.skipped;
            } else {
                ok = g_client->Download(Join(from, e.name), to, e.size, ShowProgress("Downloading " + e.name), error);
                files += ok;
            }
        }
        Hand([ok, error, files, folders, skipped, folder] {
            std::string text = std::to_string(files) + (files == 1 ? " file" : " files") +
                               (folders ? " and " + std::to_string(folders) + (folders == 1 ? " folder" : " folders") : "") +
                               " downloaded to " + WideToUtf8(folder) +
                               (skipped ? " (" + std::to_string(skipped) + " links left out)" : "");
            if (!ok) LogFailure("Downloading to " + WideToUtf8(folder), error);
            SetStatus(ok ? text : Sentence(error) + " " + text);
        });
    });
}

// Uploads local files and folders into the folder shown.
void Upload(const std::vector<std::wstring>& paths) {
    if (paths.empty() || !g_connected) return;
    int existing = 0;
    for (const std::wstring& p : paths) {
        const std::string name = WideToUtf8(std::filesystem::path(p).filename().wstring());
        for (const Entry& e : g_entries)
            if (e.name == name) ++existing;
    }
    if (existing) {
        const std::wstring text = std::to_wstring(existing) + (existing == 1 ? L" of them is" : L" of them are") +
                                  L" already in " + Utf8ToWide(g_folder) + L" on the server. Replace " +
                                  (existing == 1 ? L"it?" : L"them?");
        if (MessageBoxW(g_window, text.c_str(), L"FTP: Upload", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    }
    Run([site = g_at, password = g_password, paths, to = g_folder]() mutable {
        std::string error;
        int files = 0, folders = 0, skipped = 0;
        bool ok = Ready(site, password, error);
        SecureZeroMemory(password.data(), password.size());
        for (const std::wstring& p : paths) {
            if (!ok) break;
            const std::filesystem::path local(p);
            const std::string name = WideToUtf8(local.filename().wstring());
            std::error_code ec;
            if (std::filesystem::is_directory(local, ec)) {
                Client::TreeCount count;
                ok = g_client->UploadFolder(local, Join(to, name), ShowProgress("Uploading " + name), count, error);
                files += count.files;
                folders += count.folders;
                skipped += count.skipped;
            } else {
                ok = g_client->Upload(local, Join(to, name), ShowProgress("Uploading " + name), error);
                files += ok;
            }
        }
        Hand([ok, error, files, folders, skipped, to] {
            std::string text = std::to_string(files) + (files == 1 ? " file" : " files") +
                               (folders ? " and " + std::to_string(folders) + (folders == 1 ? " folder" : " folders") : "") +
                               " uploaded" + (skipped ? " (" + std::to_string(skipped) + " links and others left out)" : "");
            if (!ok) LogFailure("Uploading to " + to, error);
            Open(to, ok ? text : Sentence(error) + " " + text);
        });
    });
}

void ChooseUploads() {
    std::wstring buffer(65536, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_window;
    ofn.lpstrFilter = L"All files\0*.*\0";
    ofn.lpstrFile = buffer.data();
    ofn.nMaxFile = static_cast<DWORD>(buffer.size());
    ofn.lpstrTitle = L"Upload";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return;
    // One file: its path. Several: the folder, then each name, each ending with a NUL.
    std::vector<std::wstring> parts;
    for (const wchar_t* p = buffer.c_str(); *p; p += wcslen(p) + 1) parts.push_back(p);
    std::vector<std::wstring> paths;
    if (parts.size() == 1) paths = parts;
    for (size_t i = 1; i < parts.size(); ++i) paths.push_back((std::filesystem::path(parts[0]) / parts[i]).wstring());
    Upload(paths);
}

// One operation on the server, then the folder read again.
void Change(const std::string& doing, std::function<bool(std::string& error)> what) {
    if (!g_connected) return;
    SetStatus(doing + "...");
    Run([site = g_at, password = g_password, what, folder = g_folder, doing]() mutable {
        std::string error;
        const bool ok = Ready(site, password, error) && what(error);
        SecureZeroMemory(password.data(), password.size());
        Hand([ok, error, folder, doing] {
            if (!ok) LogFailure(doing, error);
            Open(folder, ok ? std::string() : error);
        });
    });
}

void NewFolder() {
    std::string name;
    if (!Ask(L"New Folder", L"The new folder's name:", false, name) || name.empty()) return;
    if (!SafeArgument(name) || name.find('/') != std::string::npos) {
        SetStatus("A folder's name can't hold a / or a line break.");
        return;
    }
    const std::string path = Join(g_folder, name);
    Change("Making " + name, [path](std::string& error) { return g_client->MakeFolder(path, error); });
}

void Rename(int row, const std::string& name) {
    if (row < 0 || row >= static_cast<int>(g_entries.size()) || name.empty() || name == g_entries[static_cast<size_t>(row)].name)
        return;
    if (!SafeArgument(name) || name.find('/') != std::string::npos) {
        SetStatus("A name can't hold a / or a line break.");
        return;
    }
    const std::string from = Join(g_folder, g_entries[static_cast<size_t>(row)].name), to = Join(g_folder, name);
    Change("Renaming", [from, to](std::string& error) { return g_client->Rename(from, to, error); });
}

void Delete() {
    const std::vector<int> rows = SelectedRows();
    if (rows.empty()) return;
    bool folders = false;
    for (int r : rows) folders = folders || (g_entries[static_cast<size_t>(r)].folder && !g_entries[static_cast<size_t>(r)].link);
    const std::wstring what = rows.size() == 1 ? L"\"" + Utf8ToWide(g_entries[static_cast<size_t>(rows[0])].name) + L"\""
                                               : std::to_wstring(rows.size()) + L" items";
    const std::wstring text = L"Delete " + what + L" from the server?" +
                              (folders ? L" Folders are deleted with everything in them." : L"") +
                              L" This can't be undone.";
    if (MessageBoxW(g_window, text.c_str(), L"FTP: Delete", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) return;
    std::vector<std::pair<std::string, bool>> items;
    for (int r : rows) {
        const Entry& e = g_entries[static_cast<size_t>(r)];
        items.push_back({Join(g_folder, e.name), e.folder && !e.link});
    }
    Change("Deleting", [items](std::string& error) {
        for (const auto& [path, folder] : items)
            if (folder ? !g_client->RemoveTree(path, error) : !g_client->RemoveFile(path, error)) return false;
        return true;
    });
}

// The site box: a new site (index -1) or one to change. True if saved.
bool EditSite(int index) {
    struct Box {
        Site site;
        static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            if (msg == WM_INITDIALOG) {
                SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
                auto* self = reinterpret_cast<Box*>(lParam);
                const Site& s = self->site;
                SetText(hwnd, kIdName, s.name);
                SetText(hwnd, kIdHost, s.host);
                SetText(hwnd, kIdPort, std::to_string(s.port));
                SetText(hwnd, kIdUser, s.user);
                SetText(hwnd, kIdFolder, s.folder);
                for (const std::string& ref : ListCredentialRefs())
                    SendDlgItemMessageW(hwnd, kIdPasswordFrom, CB_ADDSTRING, 0,
                                        reinterpret_cast<LPARAM>(Utf8ToWide(ref).c_str()));
                SetText(hwnd, kIdPasswordFrom, s.passwordFrom);
                EnableComboFilter(GetDlgItem(hwnd, kIdPasswordFrom));
                HWND sec = GetDlgItem(hwnd, kIdSecurity);
                for (const wchar_t* label : {L"FTP over TLS, required (explicit)", L"FTP over TLS from the start (implicit)",
                                             L"Plain FTP: password and files unprotected"})
                    SendMessageW(sec, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
                SendMessageW(sec, CB_SETCURSEL, static_cast<WPARAM>(s.security), 0);
                CheckDlgButton(hwnd, kIdProduction, s.production ? BST_CHECKED : BST_UNCHECKED);
                for (const std::string& tz : CommonTimezones())
                    SendDlgItemMessageW(hwnd, kIdTimezone, CB_ADDSTRING, 0,
                                        reinterpret_cast<LPARAM>(Utf8ToWide(tz).c_str()));
                SetText(hwnd, kIdTimezone, s.timezone);
                EnableComboFilter(GetDlgItem(hwnd, kIdTimezone));
                CenterOnOwner(hwnd);
                SetFocus(GetDlgItem(hwnd, s.host.empty() ? kIdHost : kIdName));
                return FALSE;
            }
            auto* self = reinterpret_cast<Box*>(GetWindowLongPtrW(hwnd, DWLP_USER));
            if (!self || msg != WM_COMMAND) return FALSE;
            const int id = LOWORD(wParam);
            if (id == kIdSecurity && HIWORD(wParam) == CBN_SELCHANGE) {
                // The usual port follows the choice, unless another was typed.
                const int sel = static_cast<int>(SendDlgItemMessageW(hwnd, kIdSecurity, CB_GETCURSEL, 0, 0));
                const std::string port = GetText(hwnd, kIdPort);
                if (port == "21" || port == "990") SetText(hwnd, kIdPort, sel == 1 ? "990" : "21");
                return TRUE;
            }
            if (id == IDOK) {
                Site s = self->site;
                s.name = GetText(hwnd, kIdName);
                s.host = GetText(hwnd, kIdHost);
                s.user = GetText(hwnd, kIdUser);
                s.folder = GetText(hwnd, kIdFolder);
                s.passwordFrom = GetText(hwnd, kIdPasswordFrom);
                s.production = IsDlgButtonChecked(hwnd, kIdProduction) == BST_CHECKED;
                s.timezone = GetText(hwnd, kIdTimezone);
                const int sel = static_cast<int>(SendDlgItemMessageW(hwnd, kIdSecurity, CB_GETCURSEL, 0, 0));
                s.security = sel == 1 ? Security::kImplicitTls : sel == 2 ? Security::kNone : Security::kExplicitTls;
                const std::string port = GetText(hwnd, kIdPort);
                s.port = port.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != std::string::npos
                             ? 0 : std::stoi(port);
                const wchar_t* problem = nullptr;
                if (s.host.empty() || s.host.find_first_of(" \t") != std::string::npos) problem = L"Fill in the host's name or address.";
                else if (s.port < 1 || s.port > 65535) problem = L"The port is a number from 1 to 65535.";
                else if (!s.user.empty() && !SafeArgument(s.user)) problem = L"The user name can't hold a line break.";
                if (problem) {
                    ErrorBox(hwnd, problem, HelpAt{"Each site"}, L"FTP Site", MB_ICONINFORMATION);
                    return TRUE;
                }
                if (const std::string bad = ValidateCredentialRef(s.passwordFrom); !bad.empty()) {
                    ErrorBox(hwnd, Utf8ToWide(bad), HelpAt{"Each site"}, L"FTP Site", MB_ICONINFORMATION);
                    return TRUE;
                }
                if (!TypedTimezoneError(s.timezone).empty()) {
                    ErrorBox(hwnd, L"Enter an IANA timezone (such as America/New_York or UTC), a UTC offset (such as UTC+09:30), "
                                L"or leave empty for default.", HelpAt{"Each site"}, L"FTP Site", MB_ICONINFORMATION);
                    return TRUE;
                }
                if (s.name.empty()) s.name = s.host;
                if (s.host != self->site.host || s.port != self->site.port) s.certificate.clear();  // another server
                self->site = s;
                EndDialog(hwnd, IDOK);
                return TRUE;
            }
            if (id == kIdChoosePassword) {
                std::string ref = GetText(hwnd, kIdPasswordFrom);
                if (plugin::ChooseSavedPassword(hwnd, ref)) SetText(hwnd, kIdPasswordFrom, ref);
                return TRUE;
            }
            if (id == IDCANCEL) {
                EndDialog(hwnd, IDCANCEL);
                return TRUE;
            }
            return FALSE;
        }
    } box;
    if (index >= 0) box.site = g_sites[static_cast<size_t>(index)];
    const Site was = box.site;
    TemplateBuilder t(index >= 0 ? L"Edit FTP Site" : L"New FTP Site", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME,
                      0, 0, 252, 218);
    const short lx = 8, fx = 72, fw = 172;
    t.Add(kStatic, L"&Name:", kNoId, SS_LEFT, lx, 10, 60, 9);
    t.Add(kEditBox, L"", kIdName, WS_TABSTOP | ES_AUTOHSCROLL, fx, 8, fw, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"&Host:", kNoId, SS_LEFT, lx, 28, 60, 9);
    t.Add(kEditBox, L"", kIdHost, WS_TABSTOP | ES_AUTOHSCROLL, fx, 26, 120, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"&Port:", kNoId, SS_LEFT, 198, 28, 18, 9);
    t.Add(kEditBox, L"", kIdPort, WS_TABSTOP | ES_AUTOHSCROLL | ES_NUMBER, 216, 26, 28, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"&User name:", kNoId, SS_LEFT, lx, 46, 60, 9);
    t.Add(kEditBox, L"", kIdUser, WS_TABSTOP | ES_AUTOHSCROLL, fx, 44, fw, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"Empty to log in as anonymous.", kNoId, SS_LEFT, fx, 59, fw, 9);
    t.Add(kStatic, L"&Security:", kNoId, SS_LEFT, lx, 76, 60, 9);
    t.Add(kComboBox, L"", kIdSecurity, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, fx, 74, fw, 80);
    t.Add(kStatic, L"Start &folder:", kNoId, SS_LEFT, lx, 94, 60, 9);
    t.Add(kEditBox, L"", kIdFolder, WS_TABSTOP | ES_AUTOHSCROLL, fx, 92, fw, 13, WS_EX_CLIENTEDGE);
    t.Add(kStatic, L"Empty for the login's own folder.", kNoId, SS_LEFT, fx, 107, fw, 9);
    t.Add(kStatic, L"Pass&word from:", kNoId, SS_LEFT, lx, 124, 60, 9);
    t.Add(kComboBox, L"", kIdPasswordFrom, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, fx, 122, fw - 20, 120);
    t.Add(kButton, L"...", kIdChoosePassword, WS_TABSTOP | BS_PUSHBUTTON, fx + fw - 18, 122, 18, 13);
    t.Add(kStatic, L"The Secret Vault's, Credential Manager's or a password manager's (... chooses one). Empty: "
          L"asked for each time.", kNoId,
          SS_LEFT, fx, 137, fw, 18);
    t.Add(kStatic, L"Time&zone:", kNoId, SS_LEFT, lx, 160, 60, 9);
    t.Add(kComboBox, L"", kIdTimezone, WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL, fx, 158, fw, 120);
    t.Add(kButton, L"P&roduction system (show warning banner)", kIdProduction, WS_TABSTOP | BS_AUTOCHECKBOX,
          fx, 178, fw, 11);
    t.Add(kButton, L"Save", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 132, 196, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 190, 196, 54, 15);
    if (DialogBoxIndirectParamW(plugin::Module(), t.get(), g_window, GuardedDialogProc<Box::Proc>, reinterpret_cast<LPARAM>(&box)) != IDOK)
        return false;
    // Found again: the settings can have been read while the box was open.
    auto at = index >= 0 ? std::find(g_sites.begin(), g_sites.end(), was) : g_sites.end();
    if (at == g_sites.end()) at = g_sites.insert(at, box.site);
    else *at = box.site;
    if (index >= 0 && g_connected && g_at == was) g_at = box.site;
    const auto chosen = static_cast<WPARAM>(at - g_sites.begin());
    if (!SaveSites()) return false;
    FillSites();
    SendMessageW(Item(kIdSite), CB_SETCURSEL, chosen, 0);
    UpdateButtons();
    return true;
}

void RemoveSite() {
    const int index = static_cast<int>(SendMessageW(Item(kIdSite), CB_GETCURSEL, 0, 0));
    if (index < 0 || index >= static_cast<int>(g_sites.size())) return;
    const Site site = g_sites[static_cast<size_t>(index)];
    const std::wstring text = L"Remove the site \"" + Utf8ToWide(site.name) + L"\"?";
    if (MessageBoxW(g_window, text.c_str(), L"FTP", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    const auto at = std::find(g_sites.begin(), g_sites.end(), site);  // as in EditSite
    if (at == g_sites.end()) return;
    if (g_connected && g_at == site) Disconnect();
    g_sites.erase(at);
    SaveSites();
    FillSites();
}

// Puts the controls where the window's size leaves room for them.
void Layout() {
    RECT c;
    GetClientRect(g_window, &c);
    RECT unit{4, 8, 0, 0};  // 4 x 8 dialog units: a character
    MapDialogRect(g_window, &unit);
    const int cw = unit.left, ch = unit.top;  // pixels of 4 and 8 dialog units
    const int pad = cw * 2, row = ch * 14 / 8, button = cw * 13;
    const int w = c.right - 2 * pad;
    auto put = [](HWND h, int x, int y, int width, int height) { SetWindowPos(h, nullptr, x, y, width, height, SWP_NOZORDER); };
    int y = pad;
    if (g_prodBannerShown) {
        put(Item(kIdProdBanner), pad, y, w, row);
        y += row + cw;
    }
    // The site's row.
    put(Item(kIdSite), pad, y, w - 5 * (button + cw), row * 8);
    int x = pad + w - 5 * (button + cw) + cw;
    for (int id : {kIdConnect, kIdDisconnect, kIdNewSite, kIdEditSite, kIdRemoveSite}) {
        put(Item(id), x, y, button, row);
        x += button + cw;
    }
    y += row + cw;
    // The folder's row.
    put(Item(kIdPath), pad, y, w - 3 * (button + cw), row);
    x = pad + w - 3 * (button + cw) + cw;
    for (int id : {kIdGo, kIdUp, kIdRefresh}) {
        put(Item(id), x, y, button, row);
        x += button + cw;
    }
    y += row + cw;
    const int bottom = c.bottom - pad - row - cw - ch * 2;
    put(Item(kIdList), pad, y, w, bottom - y);
    // The columns share the list's width: name, size, modified.
    HWND list = Item(kIdList);
    RECT lc{};
    GetClientRect(list, &lc);
    const int width = lc.right - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(list));
    const int shares[] = {55, 18, 27};
    for (int i = 0; i < 3; ++i) SendMessageW(list, LVM_SETCOLUMNWIDTH, static_cast<WPARAM>(i), width * shares[i] / 100);
    y = bottom + cw;
    x = pad;
    for (int id : {kIdDownload, kIdUpload, kIdNewFolder, kIdRename, kIdDelete}) {
        put(Item(id), x, y, button, row);
        x += button + cw;
    }
    put(Item(kIdCancel), pad + w - button, y, button, row);
    put(Item(kIdStatus), pad, y + row + cw, w - button - cw, ch * 2);
    put(Item(IDHELP), pad + w - button, y + row + cw, button, row);
}

void CloseWindow() {
    if (!g_window) return;
    if (g_connected || g_busy) Disconnect();  // or still connecting
    if (plugin::Host()) plugin::Host()->RemoveDialog(plugin::Host()->host, g_window);
    DestroyWindow(g_window);
    g_window = nullptr;
    g_prodBannerShown = false;
    if (g_prodBrush) {
        DeleteObject(g_prodBrush);
        g_prodBrush = nullptr;
    }
}

INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_INITDIALOG: return TRUE;
        case WM_CTLCOLORSTATIC:
            if (reinterpret_cast<HWND>(lParam) == Item(kIdProdBanner)) {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetTextColor(hdc, RGB(255, 255, 255));
                SetBkColor(hdc, RGB(185, 28, 28));
                if (!g_prodBrush) g_prodBrush = CreateSolidBrush(RGB(185, 28, 28));
                return reinterpret_cast<INT_PTR>(g_prodBrush);
            }
            return FALSE;
        case WM_SIZE:
            if (g_window) Layout();
            return TRUE;
        case WM_GETMINMAXINFO: {
            auto* mm = reinterpret_cast<MINMAXINFO*>(lParam);
            mm->ptMinTrackSize = {560, 320};
            return TRUE;
        }
        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(wParam);
            std::vector<std::wstring> paths;
            const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < n; ++i) {
                std::wstring p(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
                DragQueryFileW(drop, i, p.data(), static_cast<UINT>(p.size()));
                p.resize(wcslen(p.c_str()));
                paths.push_back(p);
            }
            DragFinish(drop);
            if (!g_connected) SetStatus("Connect to a site first, then drop files here to upload them.");
            else if (g_busy) SetStatus("Wait for what is under way to finish, then drop them again.");
            else Upload(paths);
            return TRUE;
        }
        case WM_NOTIFY: {
            const auto* n = reinterpret_cast<const NMHDR*>(lParam);
            if (n->idFrom != kIdList) return FALSE;
            if (n->code == LVN_ITEMCHANGED) {
                UpdateButtons();
            } else if (n->code == NM_DBLCLK) {
                const auto rows = SelectedRows();
                if (rows.size() == 1 && !g_busy) {
                    const Entry& e = g_entries[static_cast<size_t>(rows[0])];
                    if (e.folder || e.link) Open(Join(g_folder, e.name));
                    else Download();
                }
            } else if (n->code == LVN_BEGINLABELEDITW) {
                SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, g_busy || !g_connected);
            } else if (n->code == LVN_ENDLABELEDITW) {
                const auto* d = reinterpret_cast<const NMLVDISPINFOW*>(lParam);
                if (d->item.pszText) Rename(d->item.iItem, WideToUtf8(d->item.pszText));
                SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, FALSE);  // the list is filled again once renamed
            } else if (n->code == LVN_KEYDOWN) {
                const auto* k = reinterpret_cast<const NMLVKEYDOWN*>(lParam);
                if (k->wVKey == VK_DELETE && !g_busy && g_connected) Delete();
                else if (k->wVKey == VK_F2 && SelectedRows().size() == 1)
                    SendMessageW(Item(kIdList), LVM_EDITLABELW, static_cast<WPARAM>(SelectedRows()[0]), 0);
                else if (k->wVKey == VK_BACK && !g_busy && g_connected) Open(Parent(g_folder));
                else if (k->wVKey == VK_F5 && !g_busy && g_connected) Open(g_folder);
            }
            return TRUE;
        }
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case kIdSite:
                    if (HIWORD(wParam) == CBN_SELCHANGE) UpdateButtons();
                    return TRUE;
                case kIdConnect: Connect(); return TRUE;
                case kIdDisconnect: Disconnect(); return TRUE;
                case kIdNewSite: EditSite(-1); return TRUE;
                case kIdEditSite: EditSite(static_cast<int>(SendMessageW(Item(kIdSite), CB_GETCURSEL, 0, 0))); return TRUE;
                case kIdRemoveSite: RemoveSite(); return TRUE;
                case IDOK:  // Enter: in the folder box it goes there; in the list it opens the selection
                    if (GetFocus() == Item(kIdPath) && g_connected && !g_busy) {
                        const std::string path = GetText(hwnd, kIdPath);
                        if (SafeArgument(path)) Open(path);
                    } else if (GetFocus() == Item(kIdList) && g_connected && !g_busy) {
                        const auto rows = SelectedRows();
                        if (rows.size() == 1 && (g_entries[static_cast<size_t>(rows[0])].folder || g_entries[static_cast<size_t>(rows[0])].link))
                            Open(Join(g_folder, g_entries[static_cast<size_t>(rows[0])].name));
                        else if (!rows.empty())
                            Download();
                    } else if (GetFocus() == Item(kIdSite) && !g_busy) {
                        Connect();
                    }
                    return TRUE;
                case kIdGo: {
                    const std::string path = GetText(hwnd, kIdPath);
                    if (SafeArgument(path)) Open(path);
                    return TRUE;
                }
                case kIdUp: Open(Parent(g_folder)); return TRUE;
                case kIdRefresh: Open(g_folder); return TRUE;
                case kIdDownload: Download(); return TRUE;
                case kIdUpload: ChooseUploads(); return TRUE;
                case kIdNewFolder: NewFolder(); return TRUE;
                case kIdRename: {
                    const auto rows = SelectedRows();
                    if (rows.size() == 1) {
                        SetFocus(Item(kIdList));
                        SendMessageW(Item(kIdList), LVM_EDITLABELW, static_cast<WPARAM>(rows[0]), 0);
                    }
                    return TRUE;
                }
                case kIdDelete: Delete(); return TRUE;
                case kIdCancel:
                    g_cancel = true;
                    SetStatus("Stopping...");
                    return TRUE;
                case IDHELP: OpenHelp(kHelpTrouble); return TRUE;
                case IDCANCEL: CloseWindow(); return TRUE;
            }
            return FALSE;
        case WM_CLOSE: CloseWindow(); return TRUE;
    }
    return FALSE;
}

void Show() {
    if (g_window) {
        ShowWindow(g_window, SW_RESTORE);
        SetForegroundWindow(g_window);
        return;
    }
    LoadSites();
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    TemplateBuilder t(L"FTP", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX, 0, 0,
                      420, 270, WS_EX_ACCEPTFILES | WS_EX_APPWINDOW);
    t.Add(kStatic, L"", kIdProdBanner, SS_LEFT | SS_CENTERIMAGE | SS_NOPREFIX, 0, 0, 10, 10);
    t.Add(kComboBox, L"", kIdSite, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 0, 0, 10, 80);
    t.Add(kButton, L"&Connect", kIdConnect, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kButton, L"&Disconnect", kIdDisconnect, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kButton, L"New &Site...", kIdNewSite, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kButton, L"&Edit Site...", kIdEditSite, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kButton, L"Remove Site", kIdRemoveSite, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kEditBox, L"", kIdPath, WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 10, 10, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"&Go", kIdGo, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kButton, L"Up", kIdUp, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kButton, L"&Refresh", kIdRefresh, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(WC_LISTVIEWW, L"", kIdList, WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_EDITLABELS, 0, 0, 10, 10);
    t.Add(kButton, L"Do&wnload...", kIdDownload, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kButton, L"&Upload...", kIdUpload, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kButton, L"New &Folder...", kIdNewFolder, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kButton, L"Re&name", kIdRename, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kButton, L"De&lete", kIdDelete, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kButton, L"Cancel", kIdCancel, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_NOPREFIX, 0, 0, 10, 10);
    t.Add(kButton, L"Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10);
    g_window = CreateDialogIndirectParamW(plugin::Module(), t.get(), nullptr, GuardedDialogProc<DialogProc>, 0);
    if (!g_window) return;
    plugin::Host()->AddDialog(plugin::Host()->host, g_window);
    SetColumns(Item(kIdList), {{L"Name", 55}, {L"Size", 18}, {L"Modified", 27}});  // widths set by Layout
    SendMessageW(Item(kIdList), LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
    FillSites();
    Layout();
    MONITORINFO mi{sizeof(mi)};
    RECT r{};
    GetWindowRect(g_window, &r);
    if (GetMonitorInfoW(plugin::ActiveMonitor(), &mi)) {
        const RECT& w = mi.rcWork;
        SetWindowPos(g_window, HWND_TOP, w.left + (w.right - w.left - (r.right - r.left)) / 2,
                     w.top + (w.bottom - w.top - (r.bottom - r.top)) / 3, 0, 0, SWP_NOSIZE);
    }
    SetStatus(g_sites.empty() ? "Add a site with New Site... to start." : "Not connected.");
    UpdateButtons();
    ShowWindow(g_window, SW_SHOW);
    SetForegroundWindow(g_window);
    SetFocus(Item(g_sites.empty() ? kIdNewSite : kIdSite));
}

int Load(const TnHostApi* host, char* error, size_t errorSize) {
    plugin::Host() = host;
    if (!g_mailbox.Open(L"TermiNousFtpPlugin", Drain)) {
        plugin::CopyOut("Its window couldn't be made.", error, errorSize);
        plugin::Host() = nullptr;
        return 0;
    }
    return 1;
}

int CanUnload(char* why, size_t whySize) {
    if (g_busy == 0) return 1;
    plugin::CopyOut("A transfer is under way. Cancel it or wait for it, then try again.", why, whySize);
    return 0;
}

void Unload() {
    CloseWindow();
    StopWorker();
    WipePassword();
    g_mailbox.Close();
    g_connected = false;
    plugin::Host() = nullptr;
}

void SectionMenu(const char* section, void* context, void (*add)(void*, const TnMenuItem*)) {
    if (!section || !add) return;  // null: nothing to do
    if (std::string(section) != "SSH") return;
    const TnMenuItem item{"open", "FTP sites...", nullptr};
    add(context, &item);
}

void MenuItemChosen(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "open") Show();
}

void Commands(void* context, void (*add)(void*, const TnCommand*)) {
    const TnCommand open{"open", "FTP Sites...", nullptr};
    add(context, &open);
}

void RunCommand(const char* id) {
    if (!id) return;  // null: nothing to do
    if (std::string(id) == "open") Show();
}

void ShowSettings(void*) { Show(); }

// "connect" with a site's name, from the Network Map: shows the window and connects.
int HandleAction(const char* action, const char* payload, char* error, size_t errorSize) {
    if (!action || !payload) return 0;  // null: nothing to do
    if (std::string(action) != "connect") {
        plugin::CopyOut("FTP doesn't have that action.", error, errorSize);
        return 0;
    }
    if (g_busy != 0) {
        Show();
        plugin::CopyOut("The FTP window is busy. Wait for it, or cancel what it is doing, then try again.", error, errorSize);
        return 0;
    }
    Show();
    const auto site = std::find_if(g_sites.begin(), g_sites.end(), [&](const Site& s) { return s.name == payload; });
    if (!g_window || site == g_sites.end()) {
        plugin::CopyOut("The FTP window doesn't have that site.", error, errorSize);
        return 0;
    }
    SendMessageW(Item(kIdSite), CB_SETCURSEL, static_cast<WPARAM>(site - g_sites.begin()), 0);
    Connect();
    return 1;
}

void SettingsChanged() {
    g_reread = g_window && g_busy;
    if (!g_window || g_busy) return;
    LoadSites();
    FillSites();
}

void GetSettingsTab(void* context, void (*provide)(void*, const TnSettingsTab*)) {
    if (!provide) return;
    std::vector<Site> sites = g_sites;
    if (!g_window) {
        sites.clear();
        const Json arr = plugin::Hosts();
        if (arr.isArray()) {
            for (size_t i = 0; i < arr.size(); ++i) {
                Site s;
                if (SiteFromJson(arr.at(i), s)) sites.push_back(std::move(s));
            }
        }
    }
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Saved FTP sites", std::to_string(sites.size())});
    items.push_back({"Connection", g_connected
                                       ? ("Connected to " + g_at.name)
                                       : "Not connected"});
    for (const Site& s : sites) {
        std::string v = std::string(s.security == Security::kNone ? "ftp://" : "ftps://") + s.host + ":" +
                        std::to_string(s.port);
        if (s.production) v += "  [PROD]";
        if (!s.timezone.empty()) v += "  (" + s.timezone + ")";
        items.push_back({"Site: " + s.name, std::move(v)});
    }
    const std::vector<std::pair<std::string, std::string>> actions = {
        {"open", "Open FTP Sites Window..."},
    };
    plugin::ProvideSettingsTab(
        context, provide, "FTP",
        "Saved FTP and FTPS sites with per-site TLS policy, Production warnings, and remote timezone timestamp conversion.",
        "Sites are stored under \"ftpSites\" in settings.json; passwords stay in Secret Vault or Credential Manager.",
        items, actions);
}

int RunSettingsAction(const char* actionId, void*) {
    if (!actionId) return 0;
    if (std::string(actionId) == "open") {
        Show();
        return 1;
    }
    return 0;
}

const TnPlugin kPlugin = {
    TN_PLUGIN_API_VERSION,
    "ftp",
    "FTP",
    "Browses, downloads and uploads files on FTP servers, over TLS (FTPS) unless a site is set to plain FTP.",
    "1.0",
    Load,
    CanUnload,
    Unload,
    nullptr,
    nullptr,
    SectionMenu,
    MenuItemChosen,
    nullptr,
    nullptr,
    Commands,
    RunCommand,
    ShowSettings,
    nullptr,
    SettingsChanged,
    nullptr,
    HandleAction,
    nullptr,  // SearchFiles
    nullptr,  // ListSecrets
    nullptr,  // ReadSecret
    GetSettingsTab,
    RunSettingsAction,
};

}  // namespace

extern "C" TN_PLUGIN_EXPORT const TnPlugin* TnGetPlugin(void) { return &kPlugin; }
