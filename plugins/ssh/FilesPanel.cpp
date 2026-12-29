// The remote files sidebar: a child window of the terminal's, drawn with Direct2D, showing the files of the active
// SSH session's host through SFTP. It follows the folder the shell says it is in, and transfers files both ways.
#include "FilesPanel.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <vector>

#include "../PluginKit.h"
#include "DialogKit.h"
#include "FileNames.h"
#include "Sftp.h"
#include "SftpDrag.h"
#include "Utf.h"
#include "GuardedProc.h"

#include <commdlg.h>  // after windows.h
#include <d2d1.h>
#include <dwrite.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

namespace tn::files {

namespace {

using Microsoft::WRL::ComPtr;

constexpr wchar_t kClassName[] = L"TermiNousFilesPanel";
constexpr float kMaxWidth = 300.0f;
constexpr float kHeader = 30.0f, kPath = 22.0f, kFooter = 28.0f, kIconButton = 26.0f, kRowHeight = 22.0f;

// One SSH host's files, as the sidebar shows them.
struct RemoteBrowser {
    std::string host;         // as shown
    std::string commandLine;  // the ssh command that runs SFTP
    bool production = false;
    std::string timezone;
    std::shared_ptr<SftpConnection> connection;
    std::string folder;       // shown; empty until the first listing
    std::vector<SftpEntry> entries;
    std::string message;      // what happened last, or what went wrong
    bool error = false;
    bool listing = false;
    std::string followed;     // the terminal's folder, when it was last followed
    int selected = -1;        // a row of the list, which starts with ".." unless the folder is "/"
    int firstRow = 0;
    ULONGLONG lastShown = 0;

    // A transfer in progress, updated by the worker thread.
    struct Progress {
        std::atomic<uint64_t> done{0}, total{0};
    };
    std::shared_ptr<Progress> progress;
    std::string transfer;  // what is being transferred

    int RowOffset() const { return folder.empty() || folder == "/" ? 0 : 1; }
    // The entry a row shows, or nullptr for ".." and rows past the end.
    const SftpEntry* EntryAt(int row) const {
        const int i = row - RowOffset();
        return i >= 0 && i < static_cast<int>(entries.size()) ? &entries[static_cast<size_t>(i)] : nullptr;
    }
};

// What is drawn, so that it is drawn again only when it changes.
struct Row {
    std::wstring name, detail;  // detail: the size, for files
    bool folder = false;
    bool operator==(const Row&) const = default;
};
struct View {
    std::wstring title, folder, footer;
    std::vector<Row> rows;  // the first is ".." unless the folder is "/"
    int selected = -1, firstRow = 0;
    bool error = false;
    bool production = false;
    float progress = -1.0f;  // 0 to 1 while a transfer runs
    std::string theme;
    bool operator==(const View&) const = default;
};

// A clickable part of the panel: one of its buttons, or a row of its list.
struct Hit {
    std::string action;  // "up", "refresh", "upload", "close", "row", "cancel"
    int row = -1;
    float left, top, right, bottom;
    bool contains(float x, float y) const { return x >= left && x < right && y >= top && y < bottom; }
};

// The session the user is in, as far as the panel cares.
struct Active {
    bool any = false;
    std::string kind, commandLine, name, workingDirectory, title;
    bool production = false;
    std::string timezone;
};

std::function<void()> g_wake;
std::function<std::string(const std::string&)> g_savedPassword;
std::map<std::string, std::shared_ptr<RemoteBrowser>> g_browsers;  // by SFTP command line
// While one is used across a menu, a box or a drag, which run messages, none is let go of.
int g_inUse = 0;
struct InUse {
    InUse() { ++g_inUse; }
    ~InUse() { --g_inUse; }
    InUse(const InUse&) = delete;
    InUse& operator=(const InUse&) = delete;
};
bool g_on = false;
HWND g_hwnd = nullptr;
int g_width = 0;  // as given to the host, in device-independent pixels; 0 while hidden
ULONGLONG g_pruned = 0;
View g_view;
std::vector<Hit> g_hits;
int g_visibleRows = 0;

ComPtr<ID2D1Factory> g_d2d;
ComPtr<IDWriteFactory> g_dwrite;
ComPtr<ID2D1HwndRenderTarget> g_target;
ComPtr<ID2D1SolidColorBrush> g_brush;
ComPtr<IDWriteTextFormat> g_textFormat, g_rightFormat, g_iconFormat;

void Redraw() {
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

void Banner(const std::string& text, int ms) { plugin::Banner(text, ms); }
void HelpBanner(const std::string& text, int ms, const HelpAt& help = HelpAt{"Files"}) { plugin::HelpBanner(text, ms, help); }

// What went wrong (in the error log already), but not a transfer the user stopped.
void TellOfFailure(const std::string& error, const HelpAt& help = HelpAt{"Files"}) {
    if (error.find("ancelled") == std::string::npos) HelpBanner(error, 6000, help);
}

HWND Owner() { return plugin::MainWindow(); }

Active GetActive() {
    Active a;
    if (!plugin::Host()) return a;
    plugin::Host()->GetActiveSession(plugin::Host()->host, &a, [](void* context, const TnActiveSession* s) {
        auto& out = *static_cast<Active*>(context);
        auto str = [](const char* p) { return std::string(p ? p : ""); };
        out.any = true;
        out.kind = str(s->kind);
        out.commandLine = str(s->commandLine);
        out.name = str(s->profileName);
        if (out.name.rfind("SSH: ", 0) == 0) out.name = out.name.substr(5);
        out.workingDirectory = str(s->workingDirectory);
        out.title = str(s->title);
        out.production = s->production != 0;
        out.timezone = str(s->timezone);
    });
    return a;
}

std::wstring DownloadsFolder() {
    PWSTR path = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &path))) out = path;
    CoTaskMemFree(path);
    return out;
}

// `name` in `folder`, or "name (2).ext" and so on if that is taken.
std::filesystem::path FreeName(const std::filesystem::path& folder, const std::string& name) {
    const std::filesystem::path base = folder / std::filesystem::path(Utf8ToWide(name));
    std::error_code ec;
    if (!std::filesystem::exists(base, ec)) return base;
    const std::filesystem::path stem = base.stem(), ext = base.extension();
    for (int i = 2; i < 1000; ++i) {
        std::filesystem::path p = folder / stem;
        p += L" (" + std::to_wstring(i) + L")";
        p += ext;
        if (!std::filesystem::exists(p, ec)) return p;
    }
    return base;
}

std::string PathName(const std::filesystem::path& p) {
    const auto s = p.filename().u8string();
    return std::string(s.begin(), s.end());
}

// "1 file", "3 files".
std::string Counted(int n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

// ", 2 links skipped", or nothing.
std::string Skipped(int n) { return n ? ", " + std::to_string(n) + (n == 1 ? " link skipped" : " links skipped") : ""; }

// Asks for a local folder. False if cancelled.
bool PickFolder(HWND owner, const std::wstring& title, std::filesystem::path& out) {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return false;
    bool chosen = false;
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(title.c_str());
    IShellItem* item = nullptr;
    PWSTR path = nullptr;
    if (SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResult(&item)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        out = path;
        chosen = true;
    }
    CoTaskMemFree(path);
    if (item) item->Release();
    dialog->Release();
    return chosen;
}

// A name for a new remote file or folder: one part of a path.
bool IsPlainName(const std::string& name) {
    return !name.empty() && name != "." && name != ".." && name.find('/') == std::string::npos &&
           std::none_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; });
}

void SetClipboardText(const std::wstring& text) {
    if (!OpenClipboard(Owner())) return;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* p = GlobalLock(mem)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

// A small modal box that asks for one line of text, starting with `value`. False if cancelled.
bool AskForText(HWND owner, const std::wstring& title, const std::wstring& prompt, std::string& value) {
    enum : WORD { kIdPrompt = 100, kIdText };
    struct Box {
        std::wstring prompt;
        std::string value;
        static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            if (msg == WM_INITDIALOG) {
                SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
                auto* self = reinterpret_cast<Box*>(lParam);
                CenterOnOwner(hwnd);
                SetDlgItemTextW(hwnd, kIdPrompt, self->prompt.c_str());
                SetText(hwnd, kIdText, self->value);
                SendDlgItemMessageW(hwnd, kIdText, EM_SETSEL, 0, -1);
                SetFocus(GetDlgItem(hwnd, kIdText));
                return FALSE;  // the focus has been set
            }
            auto* self = reinterpret_cast<Box*>(GetWindowLongPtrW(hwnd, DWLP_USER));
            if (!self || msg != WM_COMMAND) return FALSE;
            if (LOWORD(wParam) == IDOK) {
                self->value = GetText(hwnd, kIdText);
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
    Box box{prompt, value};
    TemplateBuilder t(title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 232, 66);
    t.Add(kStatic, L"", kIdPrompt, SS_LEFT, 10, 8, 212, 9);
    t.Add(kEditBox, L"", kIdText, WS_TABSTOP | ES_AUTOHSCROLL, 10, 22, 212, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"OK", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 110, 44, 54, 15);
    t.Add(kButton, L"Cancel", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 168, 44, 54, 15);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Box::Proc>, reinterpret_cast<LPARAM>(&box)) != IDOK)
        return false;
    value = box.value;
    return true;
}

void BrowseTo(RemoteBrowser& b, const std::string& path);

std::unique_ptr<SftpConnection> Connect(const RemoteBrowser& b) {
    return std::make_unique<SftpConnection>(b.commandLine, [] { if (g_wake) g_wake(); }, "Files on " + b.host,
                                            g_savedPassword ? g_savedPassword(b.host) : std::string());
}

RemoteBrowser* ActiveBrowser(const Active& a, bool create) {
    if (!a.any || a.kind != "ssh") return nullptr;
    const std::string command = SftpCommandLine(a.commandLine);
    if (command.empty()) return nullptr;
    auto it = g_browsers.find(command);
    if (it != g_browsers.end()) {
        it->second->production = a.production;
        it->second->timezone = a.timezone;
        return it->second.get();
    }
    if (!create) return nullptr;
    auto b = std::make_unique<RemoteBrowser>();
    b->commandLine = command;
    b->host = a.name;
    b->production = a.production;
    b->timezone = a.timezone;
    b->connection = Connect(*b);
    b->message = "Connecting to " + b->host + "...";
    RemoteBrowser* raw = b.get();
    g_browsers[command] = std::move(b);
    BrowseTo(*raw, ".");  // the login's own folder, until the terminal says where it is
    return raw;
}

RemoteBrowser* Shown() { return ActiveBrowser(GetActive(), false); }

void BrowseTo(RemoteBrowser& b, const std::string& path) {
    if (!b.connection->connected() && !b.connection->busy() && b.error) b.connection = Connect(b);  // start again
    b.listing = true;
    if (b.connection->connected()) b.message = "Loading...";
    b.error = false;
    auto result = std::make_shared<std::pair<std::string, std::vector<SftpEntry>>>();
    RemoteBrowser* target = &b;  // done runs from this browser's own connection, so it is still there
    b.connection->Queue(
        [path, result](SftpClient& client, std::string& error) {
            return client.RealPath(path, result->first, error) && client.List(result->first, result->second, error);
        },
        [target, result](bool ok, const std::string& error) {
            RemoteBrowser& r = *target;
            r.listing = false;
            if (ok) {
                const bool same = r.folder == result->first;
                r.folder = result->first;
                r.entries = std::move(result->second);
                if (!same) {
                    r.selected = -1;
                    r.firstRow = 0;
                }
                r.message = r.entries.empty() ? "Empty folder"
                                               : std::to_string(r.entries.size()) +
                                                     (r.entries.size() == 1 ? " item" : " items");
                r.error = false;
            } else {
                r.message = error;
                r.error = true;
                TellOfFailure(error, kHelpTrouble);
            }
            Redraw();
        });
}

// Runs a job that changes the folder, saying what it is doing, and lists the folder again afterwards if asked.
void RunJob(RemoteBrowser& b, const std::string& doing, SftpConnection::Job job, bool refresh) {
    b.message = doing;
    b.error = false;
    RemoteBrowser* target = &b;
    b.connection->Queue(std::move(job), [target, refresh](bool ok, const std::string& error) {
        if (!ok) {
            target->message = error;
            target->error = true;
            TellOfFailure(error);
        } else if (refresh) {
            BrowseTo(*target, target->folder);
        }
        Redraw();
    });
    Redraw();
}

void DownloadEntry(RemoteBrowser& b, const std::string& from, const SftpEntry& e, const std::filesystem::path& to) {
    const std::string remote = SftpJoin(from, e.name);
    const bool folder = e.attrs.isDirectory();
    auto progress = std::make_shared<RemoteBrowser::Progress>();
    progress->total = folder ? 0 : e.attrs.size;
    auto count = std::make_shared<SftpClient::TreeCount>();
    SftpConnection* connection = b.connection.get();
    RemoteBrowser* target = &b;
    b.connection->Queue(
        [remote, to, folder, progress, count, connection](SftpClient& client, std::string& error) {
            const SftpProgress report = [progress, connection](uint64_t done, uint64_t total) {
                progress->done = done;
                if (total) progress->total = total;
                return !connection->cancelled();
            };
            return folder ? client.DownloadFolder(remote, to, report, *count, error)
                          : client.Download(remote, to, report, error);
        },
        [target, progress, count, folder, to](bool ok, const std::string& error) {
            if (target->progress == progress) target->progress.reset();
            const std::string name = PathName(to);
            std::string done = "Downloaded " + name;
            if (folder) done += " (" + Counted(count->files, "file") + Skipped(count->skipped) + ")";
            target->message = ok ? done : folder && count->files ? error + " " + Counted(count->files, "file") + " copied." : error;
            target->error = !ok;
            if (ok) Banner(done + " to " + WideToUtf8(to.parent_path().wstring()), 6000);
            else TellOfFailure(target->message);
            Redraw();
        });
    // Shown from when it starts; jobs before it are quick.
    b.progress = progress;
    b.transfer = "Downloading " + e.name;
    Redraw();
}

// Asks before uploading folders (`files` is how many they hold, or -1 for only files) and before replacing what is
// there already, then uploads.
void ConfirmUpload(RemoteBrowser& b, std::vector<std::filesystem::path> items, int files, uint64_t bytes) {
    const std::string folder = b.folder;
    std::wstring clashes;
    int clashCount = 0;
    for (const auto& item : items) {
        const std::string name = PathName(item);
        for (const SftpEntry& e : b.entries) {
            if (e.name != name) continue;
            if (++clashCount <= 8) clashes += L"\n    " + Utf8ToWide(name);
            break;
        }
    }
    if (clashCount > 8) clashes += L"\n    and " + std::to_wstring(clashCount - 8) + L" more";
    std::wstring question;
    if (files >= 0) {
        const std::wstring what = items.size() == 1 ? Utf8ToWide(PathName(items[0])) : std::to_wstring(items.size()) + L" items";
        question = L"Upload " + what + L" to " + Utf8ToWide(b.host) + L":" + Utf8ToWide(folder) + L"?\n\nThat is " +
                   Utf8ToWide(Counted(files, "file") + ", " + FormatSize(bytes)) + L".";
    }
    if (clashCount) {
        if (!question.empty()) question += L"\n\n";
        question += L"These are already there:\n" + clashes +
                    L"\n\nThey will be replaced. Folders are merged: files with the same names are replaced, and "
                    L"others are kept.";
        if (files < 0) question += L"\n\nReplace them?";
    }
    if (!question.empty() &&
        MessageBoxW(Owner(), question.c_str(), L"Termi-nous",
                    (clashCount ? MB_ICONWARNING : MB_ICONQUESTION) | MB_YESNO | MB_DEFBUTTON2) != IDYES)
        return;

    auto progress = std::make_shared<RemoteBrowser::Progress>();
    auto count = std::make_shared<SftpClient::TreeCount>();
    SftpConnection* connection = b.connection.get();
    RemoteBrowser* target = &b;
    b.connection->Queue(
        [items, folder, progress, count, connection](SftpClient& client, std::string& error) {
            namespace fs = std::filesystem;
            // Everything's size first, for one total across files and folders.
            std::vector<uint64_t> sizes;
            for (const auto& item : items) {
                std::error_code ec;
                uint64_t size = 0;
                if (fs::is_directory(item, ec)) {
                    for (fs::recursive_directory_iterator it(item, fs::directory_options::skip_permission_denied, ec), end;
                         !ec && it != end; it.increment(ec))
                        if (it->is_symlink(ec) || it->symlink_status(ec).type() == fs::file_type::junction) it.disable_recursion_pending();
                        else if (it->is_regular_file(ec)) size += it->file_size(ec);
                } else {
                    size = fs::file_size(item, ec);
                }
                sizes.push_back(size);
                progress->total += size;
            }
            uint64_t before = 0;
            for (size_t i = 0; i < items.size(); ++i) {
                const SftpProgress report = [&](uint64_t done, uint64_t) {
                    progress->done = before + done;
                    return !connection->cancelled();
                };
                const std::string to = SftpJoin(folder, PathName(items[i]));
                std::error_code ec;
                if (fs::is_directory(items[i], ec)) {
                    SftpClient::TreeCount one;
                    const bool ok = client.UploadFolder(items[i], to, report, one, error);
                    count->files += one.files;
                    count->skipped += one.skipped;
                    if (!ok) return false;
                } else {
                    if (!client.Upload(items[i], to, report, error)) return false;
                    ++count->files;
                }
                before += sizes[i];
                progress->done = before;
            }
            return true;
        },
        [target, progress, count, folder](bool ok, const std::string& error) {
            if (target->progress == progress) target->progress.reset();
            if (ok) {
                Banner("Uploaded " + Counted(count->files, "file") + Skipped(count->skipped), 5000);
            } else {
                target->message = count->files ? error + " " + Counted(count->files, "file") + " copied." : error;
                target->error = true;
                TellOfFailure(target->message);
            }
            if (ok && target->folder == folder) BrowseTo(*target, folder);
            Redraw();
        });
    b.progress = progress;
    b.transfer = items.size() == 1 ? "Uploading " + PathName(items[0]) : "Uploading " + std::to_string(items.size()) + " items";
    Redraw();
}

void UploadFiles(RemoteBrowser& b, std::vector<std::filesystem::path> items) {
    if (b.folder.empty() || items.empty()) return;
    const bool folders = std::any_of(items.begin(), items.end(), [](const std::filesystem::path& p) {
        std::error_code ec;
        return std::filesystem::is_directory(p, ec);
    });
    if (!folders) {
        ConfirmUpload(b, std::move(items), -1, 0);
        return;
    }
    // A folder can hold far more than it seems to, so count it first and say how much it is. The counting runs on
    // the connection's thread, so a big folder doesn't stop the window.
    struct Count {
        int files = 0;
        uint64_t bytes = 0;
    };
    auto counted = std::make_shared<Count>();
    RemoteBrowser* target = &b;
    const std::string folder = b.folder;
    b.message = "Counting what to upload...";
    b.error = false;
    b.connection->Queue(
        [items, counted](SftpClient&, std::string& error) {
            namespace fs = std::filesystem;
            for (const auto& item : items) {
                std::error_code ec;
                if (!fs::is_directory(item, ec)) {
                    ++counted->files;
                    counted->bytes += fs::file_size(item, ec);
                    continue;
                }
                for (fs::recursive_directory_iterator it(item, fs::directory_options::skip_permission_denied, ec), end;
                     !ec && it != end; it.increment(ec)) {
                    if (it->is_symlink(ec) || it->symlink_status(ec).type() == fs::file_type::junction) {
                        it.disable_recursion_pending();
                    } else if (it->is_regular_file(ec)) {
                        ++counted->files;
                        counted->bytes += it->file_size(ec);
                    }
                }
                if (ec) {
                    error = "Couldn't look through " + PathName(item) + ": " + ec.message();
                    return false;
                }
            }
            return true;
        },
        [target, items, counted, folder](bool ok, const std::string& error) {
            target->message = ok ? "" : error;
            target->error = !ok;
            if (!ok) TellOfFailure(error);
            if (ok && target->folder == folder) ConfirmUpload(*target, items, counted->files, counted->bytes);
            Redraw();
        });
}

void AskToUpload(RemoteBrowser& b) {
    std::wstring names(65536, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = Owner();
    ofn.lpstrFilter = L"All files\0*.*\0";
    ofn.lpstrFile = names.data();
    ofn.nMaxFile = static_cast<DWORD>(names.size());
    ofn.lpstrTitle = L"Upload files";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return;
    // One file is a full path; several are the folder and then each name, separated by nulls.
    std::vector<std::wstring> parts;
    for (const wchar_t* p = names.c_str(); *p; p += wcslen(p) + 1) parts.emplace_back(p);
    std::vector<std::filesystem::path> files;
    if (parts.size() == 1) files.emplace_back(parts[0]);
    for (size_t i = 1; i < parts.size(); ++i) files.push_back(std::filesystem::path(parts[0]) / parts[i]);
    UploadFiles(b, std::move(files));
}

void OpenRow(RemoteBrowser& b, int row) {
    if (b.folder.empty()) return;
    const SftpEntry* e = b.EntryAt(row);
    if (!e) {
        if (row == 0 && b.RowOffset()) BrowseTo(b, SftpParent(b.folder));
        return;
    }
    if (e->attrs.isDirectory()) {
        BrowseTo(b, SftpJoin(b.folder, e->name));
    } else if (e->attrs.isLink()) {
        // Where it leads decides: a folder opens, a file downloads.
        const std::string path = SftpJoin(b.folder, e->name);
        auto isFolder = std::make_shared<bool>(false);
        RemoteBrowser* target = &b;
        const SftpEntry entry = *e;
        const std::string from = b.folder;
        b.connection->Queue(
            [path, isFolder](SftpClient& client, std::string& error) {
                SftpAttrs a;
                if (!client.Stat(path, a, error)) return false;
                *isFolder = a.isDirectory();
                return true;
            },
            [target, path, from, isFolder, entry](bool ok, const std::string& error) {
                if (!ok) {
                    target->message = error;
                    target->error = true;
                    TellOfFailure(error);
                } else if (*isFolder) {
                    BrowseTo(*target, path);
                } else {
                    DownloadEntry(*target, from, entry, FreeName(DownloadsFolder(), WindowsFileName(entry.name)));
                }
                Redraw();
            });
    } else {
        DownloadEntry(b, b.folder, *e, FreeName(DownloadsFolder(), WindowsFileName(e->name)));
    }
}

void ShowMenu(RemoteBrowser& b, int row) {
    enum { kOpen = 1, kDownload, kDownloadTo, kRename, kDelete, kUpload, kUploadFolder, kNewFolder, kRefresh, kCopyPath };
    // Copies: a listing that comes while the menu or a box is open replaces the entries.
    const SftpEntry* listed = b.EntryAt(row);
    const SftpEntry entry = listed ? *listed : SftpEntry{};
    const SftpEntry* e = listed ? &entry : nullptr;
    const std::string folderPath = b.folder;
    const bool folder = e && e->attrs.isDirectory();
    HMENU menu = CreatePopupMenu();
    if (e) {
        if (folder) AppendMenuW(menu, MF_STRING, kOpen, L"&Open");
        AppendMenuW(menu, MF_STRING, kDownload, L"&Download");
        AppendMenuW(menu, MF_STRING, kDownloadTo, L"Download &to...");
        AppendMenuW(menu, MF_STRING, kRename, L"&Rename...");
        AppendMenuW(menu, MF_STRING, kDelete, L"De&lete");
        AppendMenuW(menu, MF_STRING, kCopyPath, L"&Copy path");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING, kUpload, L"&Upload files here...");
    AppendMenuW(menu, MF_STRING, kUploadFolder, L"Upload a f&older here...");
    AppendMenuW(menu, MF_STRING, kNewFolder, L"&New folder...");
    AppendMenuW(menu, MF_STRING, kRefresh, L"Re&fresh");
    POINT pt{};
    GetCursorPos(&pt);
    const int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, nullptr);
    DestroyMenu(menu);
    if (folderPath.empty() || b.folder != folderPath) return;  // the panel has gone to another folder meanwhile
    switch (choice) {
        case kOpen: if (e) BrowseTo(b, SftpJoin(folderPath, e->name)); break;
        case kDownload: if (e) DownloadEntry(b, folderPath, *e, FreeName(DownloadsFolder(), WindowsFileName(e->name))); break;
        case kDownloadTo: {
            if (!e) break;
            if (folder) {
                std::filesystem::path into;
                if (PickFolder(Owner(), L"Download " + Utf8ToWide(e->name) + L" into", into))
                    DownloadEntry(b, folderPath, *e, FreeName(into, WindowsFileName(e->name)));
                break;
            }
            std::wstring path = Utf8ToWide(WindowsFileName(e->name));
            path.resize(32768, L'\0');
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = Owner();
            ofn.lpstrFilter = L"All files\0*.*\0";
            ofn.lpstrFile = path.data();
            ofn.nMaxFile = static_cast<DWORD>(path.size());
            ofn.lpstrTitle = L"Download to";
            ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
            if (GetSaveFileNameW(&ofn)) DownloadEntry(b, folderPath, *e, std::filesystem::path(path.c_str()));
            break;
        }
        case kRename: {
            if (!e) break;
            std::string name = e->name;
            if (!AskForText(Owner(), L"Rename", L"New name for " + Utf8ToWide(e->name) + L":", name) || name == e->name) break;
            if (!IsPlainName(name)) {
                HelpBanner("A name can't be empty or contain /.", 4000);
                break;
            }
            const std::string from = SftpJoin(folderPath, e->name), to = SftpJoin(folderPath, name);
            RunJob(b, "Renaming " + e->name + "...",
                   [from, to](SftpClient& client, std::string& error) { return client.Rename(from, to, error); }, true);
            break;
        }
        case kDelete: {
            if (!e) break;
            const std::wstring question = L"Delete " + Utf8ToWide(e->name) + L" from " + Utf8ToWide(b.host) + L"?" +
                                          (folder ? L"\n\nOnly an empty folder can be deleted." : L"");
            if (MessageBoxW(Owner(), question.c_str(), L"Termi-nous", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES)
                break;
            const std::string path = SftpJoin(folderPath, e->name);
            RunJob(b, "Deleting " + e->name + "...",
                   [path, folder](SftpClient& client, std::string& error) {
                       return folder ? client.RemoveFolder(path, error) : client.RemoveFile(path, error);
                   },
                   true);
            break;
        }
        case kCopyPath: if (e) SetClipboardText(Utf8ToWide(SftpJoin(folderPath, e->name))); break;
        case kUpload: AskToUpload(b); break;
        case kUploadFolder: {
            std::filesystem::path chosen;
            if (PickFolder(Owner(), L"Upload a folder to " + Utf8ToWide(folderPath), chosen)) UploadFiles(b, {chosen});
            break;
        }
        case kNewFolder: {
            std::string name;
            if (!AskForText(Owner(), L"New folder", L"Name of the new folder:", name)) break;
            if (!IsPlainName(name)) {
                HelpBanner("A name can't be empty or contain /.", 4000);
                break;
            }
            const std::string path = SftpJoin(folderPath, name);
            RunJob(b, "Making " + name + "...",
                   [path](SftpClient& client, std::string& error) { return client.MakeFolder(path, error); }, true);
            break;
        }
        case kRefresh: BrowseTo(b, folderPath); break;
    }
    Redraw();
}

// Drags a file or folder out of the panel. Explorer is told what it holds now, and each file is downloaded when it is
// dropped; the window waits meanwhile.
void StartDrag(RemoteBrowser& b, int row) {
    const SftpEntry* e = b.EntryAt(row);
    if (!e || b.folder.empty()) return;
    if (b.connection->busy() || b.progress) {
        HelpBanner("Wait for the transfer to finish, then drag again.", 4000);
        return;
    }
    struct Collected {
        std::vector<RemoteDragItem> items;
        int skipped = 0;
    };
    auto collected = std::make_shared<Collected>();  // the job may outlive a wait that runs out of time
    const std::string folder = b.folder;
    const SftpEntry entry = *e;
    std::string error;
    HCURSOR before = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    const bool ok = b.connection->RunAndWait(
        [collected, folder, entry](SftpClient& client, std::string& err) {
            return CollectDragItems(client, folder, {entry}, collected->items, collected->skipped, err);
        },
        error, 30000);
    SetCursor(before);
    if (!ok) {
        TellOfFailure(error);
        return;
    }
    static int drags = 0;
    std::error_code ec;
    const std::filesystem::path tempFolder = std::filesystem::temp_directory_path(ec);
    if (ec) {
        HelpBanner("There is no folder for temporary files to put it in: " + ec.message(), 6000);
        return;
    }
    const std::filesystem::path temp = tempFolder / L"Termi-nous drags" /
                                       (std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++drags));
    // Explorer may still ask for files after the drop, by when the browser may be gone.
    const std::weak_ptr<SftpConnection> weak = b.connection;
    IDataObject* data = CreateRemoteDataObject(
        collected->items,
        [weak](const std::string& remote, const std::filesystem::path& local, std::string& err) {
            const std::shared_ptr<SftpConnection> connection = weak.lock();
            if (!connection) {
                err = "The connection has been closed.";
                return false;
            }
            return connection->RunAndWait(
                [remote, local](SftpClient& client, std::string& e2) { return client.Download(remote, local, nullptr, e2); },
                err, INFINITE);
        },
        temp);
    if (!data) return;
    DWORD effect = DROPEFFECT_NONE;
    const HRESULT hr = SHDoDragDrop(g_hwnd, data, nullptr, DROPEFFECT_COPY, &effect);
    data->Release();
    if (hr == DRAGDROP_S_DROP && collected->skipped)
        Banner(Skipped(collected->skipped).substr(2) + ": links and paths too long for Windows aren't copied.", 5000);
}

// --- Drawing

float Scale() { return g_hwnd ? static_cast<float>(GetDpiForWindow(g_hwnd)) / 96.0f : 1.0f; }

D2D1_COLOR_F Color(uint32_t rgb) {
    return D2D1::ColorF(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
                        static_cast<float>(rgb & 0xFF) / 255.0f);
}

bool MakeFormats() {
    if (g_textFormat && g_rightFormat && g_iconFormat) return true;
    if (!g_dwrite) return false;
    g_dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                               DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", g_textFormat.ReleaseAndGetAddressOf());
    g_dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                               DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", g_rightFormat.ReleaseAndGetAddressOf());
    g_dwrite->CreateTextFormat(L"Segoe MDL2 Assets", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                               DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", g_iconFormat.ReleaseAndGetAddressOf());
    if (!g_textFormat || !g_rightFormat || !g_iconFormat) return false;
    for (IDWriteTextFormat* f : {g_textFormat.Get(), g_rightFormat.Get(), g_iconFormat.Get()}) {
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    ComPtr<IDWriteInlineObject> ellipsis;
    if (SUCCEEDED(g_dwrite->CreateEllipsisTrimmingSign(g_textFormat.Get(), ellipsis.GetAddressOf())))
        g_textFormat->SetTrimming(&trimming, ellipsis.Get());
    g_rightFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    g_iconFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    return true;
}

bool MakeTarget() {
    if (g_target && g_brush) return true;
    if (!g_d2d || !MakeFormats()) return false;
    RECT rc{};
    GetClientRect(g_hwnd, &rc);
    const float dpi = Scale() * 96.0f;
    const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), dpi, dpi);
    if (FAILED(g_d2d->CreateHwndRenderTarget(
            props, D2D1::HwndRenderTargetProperties(g_hwnd, D2D1::SizeU(static_cast<UINT32>(rc.right), static_cast<UINT32>(rc.bottom))),
            g_target.ReleaseAndGetAddressOf())))
        return false;
    g_target->CreateSolidColorBrush(Color(0), g_brush.ReleaseAndGetAddressOf());
    return g_brush != nullptr;
}

void Draw() {
    const View& v = g_view;
    const D2D1_SIZE_F size = g_target->GetSize();
    const float width = size.width, height = size.height;
    const bool light = v.theme == "light";
    const uint32_t bg = light ? 0xF3F4F6 : 0x181B22, text = light ? 0x1F2937 : 0xD6DAE1,
                   dim = light ? 0x6B7280 : 0x8A93A3, line = light ? 0xD1D5DB : 0x262B36, select = light ? 0xCFE0FC : 0x24406E;
    auto fill = [&](float l, float t, float r, float b, uint32_t color) {
        g_brush->SetColor(Color(color));
        g_target->FillRectangle(D2D1::RectF(l, t, r, b), g_brush.Get());
    };
    auto write = [&](const std::wstring& s, IDWriteTextFormat* format, float l, float t, float r, float b, uint32_t color) {
        g_brush->SetColor(Color(color));
        g_target->DrawText(s.c_str(), static_cast<UINT32>(s.size()), format, D2D1::RectF(l, t, r, b), g_brush.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    g_hits.clear();
    fill(0.0f, 0.0f, width, height, bg);
    fill(0.0f, 0.0f, 1.0f, height, line);

    // The host, and the buttons: up a folder, refresh, upload, close.
    if (v.production) {
        fill(1.0f, 0.0f, width, kHeader, 0x991B1B);
        fill(1.0f, kHeader - 1.0f, width, kHeader, 0xEF4444);
    }
    const uint32_t headerText = v.production ? 0xFFFFFF : text;
    const struct { const char* action; const wchar_t* glyph; } buttons[] = {
        {"close", L"\xE711"}, {"upload", L"\xE898"}, {"refresh", L"\xE72C"}, {"up", L"\xE74A"}};
    float x = width - 4.0f;
    for (const auto& b : buttons) {
        write(b.glyph, g_iconFormat.Get(), x - kIconButton, 2.0f, x, kHeader - 2.0f, headerText);
        g_hits.push_back({b.action, -1, x - kIconButton, 2.0f, x, kHeader - 2.0f});
        x -= kIconButton;
    }
    write(v.title, g_textFormat.Get(), 10.0f, 0.0f, x - 4.0f, kHeader, headerText);
    write(v.folder, g_textFormat.Get(), 10.0f, kHeader, width - 8.0f, kHeader + kPath, dim);
    fill(1.0f, kHeader + kPath, width, kHeader + kPath + 1.0f, line);

    // The list.
    const float top = kHeader + kPath + 2.0f, bottom = height - kFooter;
    const int visible = std::max(0, static_cast<int>((bottom - top) / kRowHeight));
    g_visibleRows = visible;
    for (int i = 0; i < visible; ++i) {
        const int row = v.firstRow + i;
        if (row < 0 || row >= static_cast<int>(v.rows.size())) break;
        const Row& r = v.rows[static_cast<size_t>(row)];
        const float y = top + static_cast<float>(i) * kRowHeight;
        if (row == v.selected) fill(1.0f, y, width, y + kRowHeight, select);
        write(r.folder ? L"\xF12B" : L"\xE7C3", g_iconFormat.Get(), 6.0f, y, 26.0f, y + kRowHeight, r.folder ? 0xE0B341 : dim);
        const float sizeWidth = r.detail.empty() ? 0.0f : 64.0f;
        write(r.name, g_textFormat.Get(), 30.0f, y, width - 10.0f - sizeWidth, y + kRowHeight, text);
        if (sizeWidth > 0.0f) write(r.detail, g_rightFormat.Get(), width - 10.0f - sizeWidth, y, width - 10.0f, y + kRowHeight, dim);
        g_hits.push_back({"row", row, 1.0f, y, width, y + kRowHeight});
    }
    // A scroll position marker, when there is more than fits.
    if (static_cast<int>(v.rows.size()) > visible && visible > 0) {
        const float span = bottom - top, frac = static_cast<float>(visible) / static_cast<float>(v.rows.size());
        const float start = top + span * static_cast<float>(v.firstRow) / static_cast<float>(v.rows.size());
        fill(width - 4.0f, start, width - 1.0f, start + std::max(12.0f, span * frac), line);
    }

    // What is happening.
    fill(1.0f, bottom, width, bottom + 1.0f, line);
    float footerRight = width - 8.0f;
    if (v.progress >= 0.0f) {
        const float cl = width - kIconButton - 4.0f;
        write(L"\xE711", g_iconFormat.Get(), cl, bottom + 1.0f, width - 4.0f, height, text);
        g_hits.push_back({"cancel", -1, cl, bottom + 1.0f, width - 4.0f, height});
        footerRight = cl - 4.0f;
        fill(10.0f, height - 5.0f, footerRight, height - 3.0f, line);
        fill(10.0f, height - 5.0f, 10.0f + (footerRight - 10.0f) * std::min(1.0f, v.progress), height - 3.0f, 0x38BDF8);
    }
    write(v.footer, g_textFormat.Get(), 10.0f, bottom + 1.0f, footerRight, height - 4.0f, v.error ? 0xF87171 : dim);
}

void Paint() {
    PAINTSTRUCT ps{};
    BeginPaint(g_hwnd, &ps);
    if (MakeTarget()) {
        g_target->BeginDraw();
        Draw();
        if (g_target->EndDraw() == D2DERR_RECREATE_TARGET) {
            g_brush.Reset();
            g_target.Reset();
            Redraw();
        }
    }
    EndPaint(g_hwnd, &ps);
}

// Prepares what is drawn from the browser, and asks for drawing if that has changed.
void Present(RemoteBrowser& b) {
    View v;
    v.production = b.production;
    v.title = Utf8ToWide((b.production ? "\xE2\x9A\xA0 PROD: " : "") + b.host);
    v.folder = Utf8ToWide(b.folder);
    v.theme = plugin::Host() ? plugin::Host()->Theme(plugin::Host()->host) : "dark";
    if (b.RowOffset()) v.rows.push_back({L"..", L"", true});
    for (const SftpEntry& e : b.entries) {
        Row row;
        row.name = Utf8ToWide(e.name);
        row.folder = e.attrs.isDirectory();
        if (!row.folder && (e.attrs.flags & SftpAttrs::kSize)) row.detail = Utf8ToWide(FormatSize(e.attrs.size));
        v.rows.push_back(std::move(row));
    }
    const int rows = static_cast<int>(v.rows.size());
    b.selected = std::min(b.selected, rows - 1);
    b.firstRow = std::clamp(b.firstRow, 0, std::max(0, rows - std::max(1, g_visibleRows)));
    v.selected = b.selected;
    v.firstRow = b.firstRow;
    if (b.progress) {
        const uint64_t done = b.progress->done, total = b.progress->total;
        v.progress = total ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total)) : 0.0f;
        v.footer = Utf8ToWide(b.transfer + "  " + FormatSize(done) + (total ? " of " + FormatSize(total) : ""));
    } else {
        v.footer = Utf8ToWide(b.message);
        v.error = b.error;
    }
    if (!(v == g_view)) {
        g_view = std::move(v);
        Redraw();
    }
}

// Shows or hides the panel, at the width it should have beside the terminal's window.
void Place(bool show) {
    int width = 0;
    if (show) {
        RECT rc{};
        GetClientRect(Owner(), &rc);
        const float scale = static_cast<float>(GetDpiForWindow(Owner())) / 96.0f;
        width = static_cast<int>(std::floor(std::min(kMaxWidth, static_cast<float>(rc.right - rc.left) / scale * 0.45f)));
    }
    if (width == g_width) return;
    g_width = width;
    plugin::Host()->SetSidePanel(plugin::Host()->host, "ssh", width ? g_hwnd : nullptr, width);
    if (!width) ShowWindow(g_hwnd, SW_HIDE);
}

void Update() {
    if (!g_hwnd || !plugin::Host()) return;
    const Active a = GetActive();
    RemoteBrowser* b = g_on ? ActiveBrowser(a, true) : nullptr;
    Place(b != nullptr);
    if (!b) return;
    const ULONGLONG now = GetTickCount64();
    b->lastShown = now;
    // Now and then, let go of hosts that haven't been looked at for a while.
    if (now - g_pruned > 5000 && !g_inUse) {
        g_pruned = now;
        for (auto it = g_browsers.begin(); it != g_browsers.end();) {
            const bool keep = it->second.get() == b || it->second->connection->busy() || now - it->second->lastShown < 60000;
            it = keep ? std::next(it) : g_browsers.erase(it);
        }
    }
    // Go where the terminal is, when it says it has moved.
    if (b->connection->connected()) {
        const std::string there = RemoteFolderFromTerminal(a.workingDirectory, a.title, b->connection->home());
        if (!there.empty() && there != b->followed) {
            b->followed = there;
            if (there != b->folder) BrowseTo(*b, there);
        }
    }
    Present(*b);
}

void OnMouseDown(float x, float y, bool rightButton, bool doubleClick) {
    RemoteBrowser* b = Shown();
    if (!b) return;
    for (const Hit& h : g_hits) {
        if (!h.contains(x, y)) continue;
        const Hit hit = h;  // drawing fills the list again
        if (hit.action == "close") {
            Toggle();
            return;
        }
        const InUse hold;
        if (hit.action == "up") {
            if (!b->folder.empty() && b->folder != "/") BrowseTo(*b, SftpParent(b->folder));
        } else if (hit.action == "refresh") {
            BrowseTo(*b, b->folder.empty() ? "." : b->folder);
        } else if (hit.action == "upload") {
            AskToUpload(*b);
        } else if (hit.action == "cancel") {
            b->connection->Cancel();
        } else if (hit.action == "row") {
            b->selected = hit.row;
            Present(*b);
            if (doubleClick) {
                OpenRow(*b, hit.row);
            } else if (rightButton) {
                ShowMenu(*b, hit.row);
            } else if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) {
                // Pulling a row away drags it out, into Explorer for example.
                UpdateWindow(g_hwnd);
                POINT at{};
                GetCursorPos(&at);
                if (DragDetect(g_hwnd, at)) StartDrag(*b, hit.row);
            }
        }
        if (RemoteBrowser* still = Shown()) Present(*still);
        return;
    }
    // Below the last row: a right click still offers what applies to the folder.
    if (rightButton) {
        const InUse hold;
        b->selected = -1;
        Present(*b);
        ShowMenu(*b, -1);
    }
}

void OnDrop(HDROP drop) {
    std::vector<std::filesystem::path> items;
    const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        std::wstring path(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
        path.resize(DragQueryFileW(drop, i, path.data(), static_cast<UINT>(path.size())));
        items.emplace_back(path);
    }
    DragFinish(drop);
    const InUse hold;
    if (RemoteBrowser* b = Shown()) UploadFiles(*b, std::move(items));
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto at = [&](float& x, float& y) {
        x = static_cast<float>(GET_X_LPARAM(lParam)) / Scale();
        y = static_cast<float>(GET_Y_LPARAM(lParam)) / Scale();
    };
    float x = 0.0f, y = 0.0f;
    switch (msg) {
        case WM_PAINT: Paint(); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_SIZE:
            if (g_target) g_target->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
            if (RemoteBrowser* b = Shown()) Present(*b);
            Redraw();
            return 0;
        case WM_DPICHANGED_AFTERPARENT:
            g_brush.Reset();
            g_target.Reset();
            Redraw();
            return 0;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;  // the terminal keeps the keyboard
        case WM_LBUTTONDOWN: at(x, y); OnMouseDown(x, y, false, false); return 0;
        case WM_LBUTTONDBLCLK: at(x, y); OnMouseDown(x, y, false, true); return 0;
        case WM_RBUTTONDOWN: at(x, y); OnMouseDown(x, y, true, false); return 0;
        case WM_MOUSEWHEEL:
            if (RemoteBrowser* b = Shown()) {
                b->firstRow -= (GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA) * 3;
                Present(*b);
            }
            return 0;
        case WM_DROPFILES: OnDrop(reinterpret_cast<HDROP>(wParam)); return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace

std::string FormatSize(uint64_t bytes) {
    const char* units[] = {"bytes", "KB", "MB", "GB", "TB"};
    double v = static_cast<double>(bytes);
    int u = 0;
    while (v >= 1024.0 && u < 4) {
        v /= 1024.0;
        ++u;
    }
    char buf[32];
    if (u == 0) std::snprintf(buf, sizeof(buf), "%llu %s", static_cast<unsigned long long>(bytes), bytes == 1 ? "byte" : "bytes");
    else std::snprintf(buf, sizeof(buf), v < 10.0 ? "%.1f %s" : "%.0f %s", v, units[u]);
    return buf;
}

bool Open(std::function<void()> wake) {
    g_wake = std::move(wake);
    WNDCLASSW wc{};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = GuardedWindowProc<WindowProc>;
    wc.hInstance = plugin::Module();
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    RegisterClassW(&wc);
    g_hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, kClassName, L"Files", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0, Owner(),
                             nullptr, plugin::Module(), nullptr);
    if (!g_hwnd) return false;
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, g_d2d.GetAddressOf());
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(g_dwrite.GetAddressOf()));
    return true;
}

void Close() {
    g_on = false;
    g_browsers.clear();  // ends their ssh processes and threads
    if (g_width && plugin::Host()) plugin::Host()->SetSidePanel(plugin::Host()->host, "ssh", nullptr, 0);
    g_width = 0;
    g_brush.Reset();
    g_target.Reset();
    g_textFormat.Reset();
    g_rightFormat.Reset();
    g_iconFormat.Reset();
    g_dwrite.Reset();
    g_d2d.Reset();
    if (g_hwnd) DestroyWindow(g_hwnd);
    g_hwnd = nullptr;
    UnregisterClassW(kClassName, plugin::Module());
    g_view = {};
    g_hits.clear();
    g_wake = nullptr;
}

void Toggle() {
    g_on = !g_on;
    if (!g_on) {
        // Connections that aren't busy can go; a transfer carries on.
        for (auto it = g_browsers.begin(); it != g_browsers.end();)
            it = g_inUse || it->second->connection->busy() ? std::next(it) : g_browsers.erase(it);
    } else {
        const Active a = GetActive();
        if (!a.any || a.kind != "ssh")
            HelpBanner("The files sidebar shows the files of an SSH session's host. Switch to one to see them.", 5000);
        else if (SftpCommandLine(a.commandLine).empty())
            HelpBanner("This SSH session runs a command of its own, so its files can't be shown.", 5000, kHelpTrouble);
    }
    Update();
}

void SetSavedPasswordLookup(std::function<std::string(const std::string&)> lookup) {
    g_savedPassword = std::move(lookup);
}

bool UploadToActive(std::vector<std::filesystem::path> items, std::string& error) {
    const Active a = GetActive();
    if (!a.any || a.kind != "ssh") {
        error = "The active session isn't an SSH session. Switch to one, then send the files again.";
        return false;
    }
    if (SftpCommandLine(a.commandLine).empty()) {
        error = "This SSH session runs a command of its own, so files can't be sent to its host.";
        return false;
    }
    if (items.empty()) {
        error = "Nothing was chosen to upload.";
        return false;
    }
    for (const auto& p : items) {
        std::error_code ec;
        if (!std::filesystem::exists(p, ec)) {
            error = WideToUtf8(p.wstring()) + " isn't there.";
            return false;
        }
    }
    // The sidebar shows where they go, and what happens to them.
    g_on = true;
    RemoteBrowser* b = ActiveBrowser(a, true);
    Update();
    if (!b || b->folder.empty()) {
        // Not connected (yet): why, when it failed; else that it is on its way.
        if (b && b->error && !b->message.empty())
            error = "The remote files sidebar couldn't connect to " + a.name + ": " + b->message;
        else
            error = "The remote files sidebar is still connecting to " + a.name + ". Send them again once it shows a folder.";
        return false;
    }
    const InUse hold;
    UploadFiles(*b, std::move(items));  // asks first, as a drop on the sidebar does
    return true;
}

void Poll() {
    {
        const InUse hold;  // what has finished may ask something
        std::vector<std::shared_ptr<RemoteBrowser>> all;  // kept meanwhile: the sidebar can be closed while it asks
        for (auto& [command, b] : g_browsers) all.push_back(b);
        for (const auto& b : all) b->connection->Poll();
    }
    Update();
    Redraw();
}

void Tick() { Update(); }

}  // namespace tn::files
