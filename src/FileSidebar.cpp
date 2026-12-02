// The remote files sidebar: the files on an SSH session's host, beside its terminal, through SFTP.
#include "FileSidebar.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "AppWindow.h"
#include "SftpDrag.h"
#include "Utf.h"

#include <commdlg.h>  // after windows.h
#include <shlobj.h>
#include <shobjidl.h>

namespace tn {

namespace {

constexpr float kSidebarWidth = 300.0f;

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

void AppWindow::ToggleFileSidebar() {
    fileSidebar_ = !fileSidebar_;
    if (!fileSidebar_) {
        // Connections that aren't busy can go; a transfer carries on.
        for (auto it = browsers_.begin(); it != browsers_.end();)
            it = it->second->connection->busy() ? std::next(it) : browsers_.erase(it);
    } else {
        PaneSession* p = ActivePane();
        if (!p || p->profile().kind != "ssh")
            ShowStatusBanner("The files sidebar shows the files of an SSH session's host. Switch to one to see them.", 5000);
        else if (SftpCommandLine(p->profile().commandLine).empty())
            ShowStatusBanner("This SSH session runs a command of its own, so its files can't be shown.", 5000);
    }
    if (UpdateFileSidebar()) ResizeAllPanesToLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

RemoteBrowser* AppWindow::ActiveBrowser(bool create) {
    PaneSession* pane = ActivePane();
    if (!pane || pane->profile().kind != "ssh") return nullptr;
    const std::string command = SftpCommandLine(pane->profile().commandLine);
    if (command.empty()) return nullptr;
    auto it = browsers_.find(command);
    if (it != browsers_.end()) return it->second.get();
    if (!create) return nullptr;
    auto b = std::make_unique<RemoteBrowser>();
    b->commandLine = command;
    const std::string name = ConnectionName(pane->profile());
    b->host = name.empty() ? pane->profile().name : name;
    b->connection = std::make_unique<SftpConnection>(
        command, [hwnd = hwnd_] { PostMessageW(hwnd, WM_APP_SFTP, 0, 0); }, "Files on " + b->host);
    b->message = "Connecting to " + b->host + "...";
    RemoteBrowser* raw = b.get();
    browsers_[command] = std::move(b);
    BrowseTo(*raw, ".");  // the login's own folder, until the terminal says where it is
    return raw;
}

void AppWindow::BrowseTo(RemoteBrowser& b, const std::string& path) {
    if (!b.connection->connected() && !b.connection->busy() && b.error) {
        // The connection failed or dropped: start again.
        b.connection = std::make_unique<SftpConnection>(
            b.commandLine, [hwnd = hwnd_] { PostMessageW(hwnd, WM_APP_SFTP, 0, 0); }, "Files on " + b.host);
    }
    b.listing = true;
    if (b.connection->connected()) b.message = "Loading...";
    b.error = false;
    auto result = std::make_shared<std::pair<std::string, std::vector<SftpEntry>>>();
    RemoteBrowser* target = &b;  // done runs from this browser's own connection, so it is still there
    b.connection->Queue(
        [path, result](SftpClient& client, std::string& error) {
            return client.RealPath(path, result->first, error) && client.List(result->first, result->second, error);
        },
        [this, target, result](bool ok, const std::string& error) {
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
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
        });
}

void AppWindow::PollFileSidebar() {
    for (auto& [command, b] : browsers_) b->connection->Poll();
    if (UpdateFileSidebar()) ResizeAllPanesToLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// Follows the terminal's folder, and prepares what the renderer draws. Returns whether the sidebar's width changed.
bool AppWindow::UpdateFileSidebar() {
    const float before = renderState_.sidebarWidth;
    RemoteBrowser* b = fileSidebar_ ? ActiveBrowser(true) : nullptr;
    if (!b) {
        renderState_.sidebarWidth = 0.0f;
        return before != 0.0f;
    }

    // Now and then, let go of hosts that no session is using any more.
    const ULONGLONG now = GetTickCount64();
    if (now - browsersPruned_ > 5000) {
        browsersPruned_ = now;
        std::vector<std::string> used;
        for (const auto& tab : tabs_) {
            std::vector<PaneSession*> panes;
            CollectPanes(tab->root.get(), panes);
            for (PaneSession* p : panes)
                if (p->profile().kind == "ssh") used.push_back(SftpCommandLine(p->profile().commandLine));
        }
        for (auto it = browsers_.begin(); it != browsers_.end();) {
            const bool keep = it->second.get() == b || it->second->connection->busy() ||
                              std::find(used.begin(), used.end(), it->first) != used.end();
            it = keep ? std::next(it) : browsers_.erase(it);
        }
    }

    // Go where the terminal is, when it says it has moved.
    if (b->connection->connected()) {
        const Terminal& term = ActivePane()->terminal();
        const std::string there = RemoteFolderFromTerminal(term.workingDirectory(), term.title(), b->connection->home());
        if (!there.empty() && there != b->followed) {
            b->followed = there;
            if (there != b->folder) BrowseTo(*b, there);
        }
    }

    SidebarView& v = renderState_.sidebar;
    v = SidebarView{};
    v.title = Utf8ToWide(b->host);
    v.folder = Utf8ToWide(b->folder);
    if (b->RowOffset()) v.rows.push_back({L"..", L"", true});
    for (const SftpEntry& e : b->entries) {
        SidebarRow row;
        row.name = Utf8ToWide(e.name);
        row.folder = e.attrs.isDirectory();
        if (!row.folder && (e.attrs.flags & SftpAttrs::kSize)) row.detail = Utf8ToWide(FormatSize(e.attrs.size));
        v.rows.push_back(std::move(row));
    }
    const int rows = static_cast<int>(v.rows.size());
    b->selected = std::min(b->selected, rows - 1);
    b->firstRow = std::clamp(b->firstRow, 0, std::max(0, rows - std::max(1, renderState_.sidebarVisibleRows)));
    v.selected = b->selected;
    v.firstRow = b->firstRow;
    if (b->progress) {
        const uint64_t done = b->progress->done, total = b->progress->total;
        v.progress = total ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total)) : 0.0f;
        v.footer = Utf8ToWide(b->transfer + "  " + FormatSize(done) + (total ? " of " + FormatSize(total) : ""));
    } else {
        v.footer = Utf8ToWide(b->message);
        v.error = b->error;
    }

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const float clientWidth = static_cast<float>(rc.right - rc.left) / renderer_.dpiScale();
    renderState_.sidebarWidth = std::floor(std::min(kSidebarWidth, clientWidth * 0.45f));
    return before != renderState_.sidebarWidth;
}

bool AppWindow::InSidebar(float x) const {
    if (renderState_.sidebarWidth <= 0.0f) return false;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const float clientWidth = static_cast<float>(rc.right - rc.left) / renderer_.dpiScale();
    return x >= clientWidth - renderState_.sidebarWidth;
}

bool AppWindow::OnSidebarMouseDown(float x, float y, bool rightButton, bool doubleClick) {
    if (!InSidebar(x)) return false;
    RemoteBrowser* b = ActiveBrowser(false);
    if (!b) return true;
    for (const SidebarHit& hit : renderState_.sidebarHits) {
        if (!hit.rect.contains(x, y)) continue;
        if (hit.action == "close") {
            ToggleFileSidebar();
        } else if (hit.action == "up") {
            if (!b->folder.empty() && b->folder != "/") BrowseTo(*b, SftpParent(b->folder));
        } else if (hit.action == "refresh") {
            BrowseTo(*b, b->folder.empty() ? "." : b->folder);
        } else if (hit.action == "upload") {
            std::wstring names(65536, L'\0');
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd_;
            ofn.lpstrFilter = L"All files\0*.*\0";
            ofn.lpstrFile = names.data();
            ofn.nMaxFile = static_cast<DWORD>(names.size());
            ofn.lpstrTitle = L"Upload files";
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
            if (GetOpenFileNameW(&ofn)) {
                // One file is a full path; several are the folder and then each name, separated by nulls.
                std::vector<std::wstring> parts;
                for (const wchar_t* p = names.c_str(); *p; p += wcslen(p) + 1) parts.emplace_back(p);
                std::vector<std::filesystem::path> files;
                if (parts.size() == 1) files.emplace_back(parts[0]);
                for (size_t i = 1; i < parts.size(); ++i) files.push_back(std::filesystem::path(parts[0]) / parts[i]);
                UploadFiles(*b, std::move(files));
            }
        } else if (hit.action == "cancel") {
            b->connection->Cancel();
        } else if (hit.action == "row") {
            b->selected = hit.row;
            if (doubleClick) {
                OpenSidebarRow(*b, hit.row);
            } else if (rightButton) {
                ShowSidebarMenu(*b, hit.row);
            } else if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) {
                // Pulling a row away drags it out, into Explorer for example.
                InvalidateRect(hwnd_, nullptr, FALSE);
                UpdateWindow(hwnd_);
                POINT at{};
                GetCursorPos(&at);
                if (DragDetect(hwnd_, at)) StartSidebarDrag(*b, hit.row);
            }
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    // Below the last row: a right click still offers what applies to the folder.
    if (rightButton) {
        b->selected = -1;
        ShowSidebarMenu(*b, -1);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

bool AppWindow::OnSidebarWheel(float x, float, int delta) {
    if (!InSidebar(x)) return false;
    if (RemoteBrowser* b = ActiveBrowser(false)) {
        b->firstRow -= (delta / WHEEL_DELTA) * 3;
        UpdateFileSidebar();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    return true;
}

bool AppWindow::OnSidebarDrop(HDROP drop) {
    POINT pt{};
    DragQueryPoint(drop, &pt);
    if (!InSidebar(static_cast<float>(pt.x) / renderer_.dpiScale())) return false;
    RemoteBrowser* b = ActiveBrowser(false);
    std::vector<std::filesystem::path> files;
    const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        std::wstring path(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
        path.resize(DragQueryFileW(drop, i, path.data(), static_cast<UINT>(path.size())));
        files.emplace_back(path);
    }
    DragFinish(drop);
    if (b) UploadFiles(*b, std::move(files));
    return true;
}

// Drags a file or folder out of the sidebar. Explorer is told what it holds now, and each file is downloaded when
// it is dropped; the window waits meanwhile.
void AppWindow::StartSidebarDrag(RemoteBrowser& b, int row) {
    const SftpEntry* e = b.EntryAt(row);
    if (!e || b.folder.empty()) return;
    if (b.connection->busy() || b.progress) {
        ShowStatusBanner("Wait for the transfer to finish, then drag again.", 4000);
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
        ShowStatusBanner(error, 5000);
        return;
    }
    static int drags = 0;
    const std::filesystem::path temp = std::filesystem::temp_directory_path() / L"Termi-nous drags" /
                                       (std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++drags));
    SftpConnection* connection = b.connection.get();  // this browser stays while the drag lasts: the window waits
    IDataObject* data = CreateRemoteDataObject(
        collected->items,
        [connection](const std::string& remote, const std::filesystem::path& local, std::string& err) {
            return connection->RunAndWait(
                [remote, local](SftpClient& client, std::string& e2) { return client.Download(remote, local, nullptr, e2); },
                err, INFINITE);
        },
        temp);
    if (!data) return;
    DWORD effect = DROPEFFECT_NONE;
    const HRESULT hr = SHDoDragDrop(hwnd_, data, nullptr, DROPEFFECT_COPY, &effect);
    data->Release();
    if (hr == DRAGDROP_S_DROP && collected->skipped)
        ShowStatusBanner(Skipped(collected->skipped).substr(2) + ": links and paths too long for Windows aren't copied.", 5000);
}

void AppWindow::OpenSidebarRow(RemoteBrowser& b, int row) {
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
        b.connection->Queue(
            [path, isFolder](SftpClient& client, std::string& error) {
                SftpAttrs a;
                if (!client.Stat(path, a, error)) return false;
                *isFolder = a.isDirectory();
                return true;
            },
            [this, target, path, isFolder, entry](bool ok, const std::string& error) {
                if (!ok) {
                    target->message = error;
                    target->error = true;
                } else if (*isFolder) {
                    BrowseTo(*target, path);
                } else {
                    DownloadEntry(*target, entry, FreeName(DownloadsFolder(), WindowsFileName(entry.name)));
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
            });
    } else {
        DownloadEntry(b, *e, FreeName(DownloadsFolder(), WindowsFileName(e->name)));
    }
}

// Runs a job that changes the folder, saying what it is doing, and lists the folder again afterwards if asked.
void AppWindow::RunSidebarJob(RemoteBrowser& b, const std::string& doing, SftpConnection::Job job, bool refresh) {
    b.message = doing;
    b.error = false;
    RemoteBrowser* target = &b;
    b.connection->Queue(std::move(job), [this, target, refresh](bool ok, const std::string& error) {
        if (!ok) {
            target->message = error;
            target->error = true;
        } else if (refresh) {
            BrowseTo(*target, target->folder);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    });
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::ShowSidebarMenu(RemoteBrowser& b, int row) {
    enum { kOpen = 1, kDownload, kDownloadTo, kRename, kDelete, kUpload, kUploadFolder, kNewFolder, kRefresh, kCopyPath };
    const SftpEntry* e = b.EntryAt(row);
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
    const int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (b.folder.empty()) return;
    const std::string folderPath = b.folder;
    switch (choice) {
        case kOpen: OpenSidebarRow(b, row); break;
        case kDownload: if (e) DownloadEntry(b, *e, FreeName(DownloadsFolder(), WindowsFileName(e->name))); break;
        case kDownloadTo: {
            if (!e) break;
            if (folder) {
                std::filesystem::path into;
                if (PickFolder(hwnd_, L"Download " + Utf8ToWide(e->name) + L" into", into))
                    DownloadEntry(b, *e, FreeName(into, WindowsFileName(e->name)));
                break;
            }
            std::wstring path = Utf8ToWide(WindowsFileName(e->name));
            path.resize(32768, L'\0');
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd_;
            ofn.lpstrFilter = L"All files\0*.*\0";
            ofn.lpstrFile = path.data();
            ofn.nMaxFile = static_cast<DWORD>(path.size());
            ofn.lpstrTitle = L"Download to";
            ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
            if (GetSaveFileNameW(&ofn)) DownloadEntry(b, *e, std::filesystem::path(path.c_str()));
            break;
        }
        case kRename: {
            if (!e) break;
            std::string name = e->name;
            if (!AskForText(hwnd_, L"Rename", L"New name for " + Utf8ToWide(e->name) + L":", name) || name == e->name) break;
            if (!IsPlainName(name)) {
                ShowStatusBanner("A name can't be empty or contain /.", 4000);
                break;
            }
            const std::string from = SftpJoin(folderPath, e->name), to = SftpJoin(folderPath, name);
            RunSidebarJob(b, "Renaming " + e->name + "...",
                          [from, to](SftpClient& client, std::string& error) { return client.Rename(from, to, error); }, true);
            break;
        }
        case kDelete: {
            if (!e) break;
            const std::wstring question = L"Delete " + Utf8ToWide(e->name) + L" from " + Utf8ToWide(b.host) + L"?" +
                                          (folder ? L"\n\nOnly an empty folder can be deleted." : L"");
            if (MessageBoxW(hwnd_, question.c_str(), L"Termi-nous", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES)
                break;
            const std::string path = SftpJoin(folderPath, e->name);
            RunSidebarJob(b, "Deleting " + e->name + "...",
                          [path, folder](SftpClient& client, std::string& error) {
                              return folder ? client.RemoveFolder(path, error) : client.RemoveFile(path, error);
                          },
                          true);
            break;
        }
        case kCopyPath: if (e) SetClipboardText(Utf8ToWide(SftpJoin(folderPath, e->name))); break;
        case kUpload: {
            // The same as the upload button.
            for (const SidebarHit& hit : renderState_.sidebarHits) {
                if (hit.action != "upload") continue;
                OnSidebarMouseDown(hit.rect.left + 1.0f, hit.rect.top + 1.0f, false, false);
                break;
            }
            break;
        }
        case kUploadFolder: {
            std::filesystem::path chosen;
            if (PickFolder(hwnd_, L"Upload a folder to " + Utf8ToWide(folderPath), chosen)) UploadFiles(b, {chosen});
            break;
        }
        case kNewFolder: {
            std::string name;
            if (!AskForText(hwnd_, L"New folder", L"Name of the new folder:", name)) break;
            if (!IsPlainName(name)) {
                ShowStatusBanner("A name can't be empty or contain /.", 4000);
                break;
            }
            const std::string path = SftpJoin(folderPath, name);
            RunSidebarJob(b, "Making " + name + "...",
                          [path](SftpClient& client, std::string& error) { return client.MakeFolder(path, error); }, true);
            break;
        }
        case kRefresh: BrowseTo(b, folderPath); break;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::DownloadEntry(RemoteBrowser& b, const SftpEntry& e, const std::filesystem::path& to) {
    const std::string remote = SftpJoin(b.folder, e.name);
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
        [this, target, progress, count, folder, to](bool ok, const std::string& error) {
            if (target->progress == progress) target->progress.reset();
            const std::string name = PathName(to);
            std::string done = "Downloaded " + name;
            if (folder) done += " (" + Counted(count->files, "file") + Skipped(count->skipped) + ")";
            target->message = ok ? done : folder && count->files ? error + " " + Counted(count->files, "file") + " copied." : error;
            target->error = !ok;
            if (ok) ShowStatusBanner(done + " to " + WideToUtf8(to.parent_path().wstring()), 6000);
            InvalidateRect(hwnd_, nullptr, FALSE);
        });
    // Shown from when it starts; jobs before it are quick.
    b.progress = progress;
    b.transfer = "Downloading " + e.name;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::UploadFiles(RemoteBrowser& b, std::vector<std::filesystem::path> items) {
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
                    if (it->is_symlink(ec)) {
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
        [this, target, items, counted, folder](bool ok, const std::string& error) {
            target->message = ok ? "" : error;
            target->error = !ok;
            if (ok && target->folder == folder) ConfirmUpload(*target, items, counted->files, counted->bytes);
            InvalidateRect(hwnd_, nullptr, FALSE);
        });
}

// Asks before uploading folders (`files` is how many they hold, or -1 for only files) and before replacing what is
// there already, then uploads.
void AppWindow::ConfirmUpload(RemoteBrowser& b, std::vector<std::filesystem::path> items, int files, uint64_t bytes) {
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
        MessageBoxW(hwnd_, question.c_str(), L"Termi-nous", (clashCount ? MB_ICONWARNING : MB_ICONQUESTION) | MB_YESNO |
                                                                 MB_DEFBUTTON2) != IDYES)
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
                        if (!it->is_symlink(ec) && it->is_regular_file(ec)) size += it->file_size(ec);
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
        [this, target, progress, count, folder](bool ok, const std::string& error) {
            if (target->progress == progress) target->progress.reset();
            if (ok) {
                ShowStatusBanner("Uploaded " + Counted(count->files, "file") + Skipped(count->skipped), 5000);
            } else {
                target->message = count->files ? error + " " + Counted(count->files, "file") + " copied." : error;
                target->error = true;
            }
            if (ok && target->folder == folder) BrowseTo(*target, folder);
            InvalidateRect(hwnd_, nullptr, FALSE);
        });
    b.progress = progress;
    b.transfer = items.size() == 1 ? "Uploading " + PathName(items[0]) : "Uploading " + std::to_string(items.size()) + " items";
    InvalidateRect(hwnd_, nullptr, FALSE);
}

}  // namespace tn
