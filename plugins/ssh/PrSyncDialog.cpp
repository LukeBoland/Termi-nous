// Modal Win32 dialog for diffing a PR file list against a remote SSH host and uploading only changed files over SFTP.
#include "PrSyncDialog.h"
#include "ErrorLog.h"

#include <commdlg.h>
#include <shobjidl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../PluginKit.h"
#include "DialogKit.h"
#include "PrSync.h"
#include "Sftp.h"
#include "Utf.h"
#include "GuardedProc.h"

namespace tn::prsync {

namespace {

enum : WORD {
    kIdHost = 200,
    kIdRemoteDir,
    kIdLocalDir,
    kIdBrowseLocal,
    kIdSourceMode,
    kIdPrInput,
    kIdBrowseList,
    kIdUseSha256,
    kIdCompare,
    kIdProdWarning,
    kIdList,
    kIdSelectChanged,
    kIdUpload,
    kIdCancelOp,
    kIdStatus,
};

constexpr UINT kMsgStatus = WM_APP + 20;
constexpr UINT kMsgCompareDone = WM_APP + 21;
constexpr UINT kMsgUploadDone = WM_APP + 22;

struct TargetHost {
    std::string name;
    std::string sshCommandLine;
    std::string passwordFrom;
    bool production = false;
};

std::string QuoteWinArg(const std::string& arg) {
    if (arg.empty()) return "\"\"";
    bool needsQuote = false;
    for (char c : arg) {
        if (c == ' ' || c == '\t' || c == '"') {
            needsQuote = true;
            break;
        }
    }
    if (!needsQuote) return arg;
    std::string out = "\"";
    size_t backslashes = 0;
    for (char c : arg) {
        if (c == '\\') {
            ++backslashes;
        } else if (c == '"') {
            out.append(backslashes * 2 + 1, '\\');
            out.push_back('"');
            backslashes = 0;
        } else {
            out.append(backslashes, '\\');
            out.push_back(c);
            backslashes = 0;
        }
    }
    out.append(backslashes * 2, '\\');
    out.push_back('"');
    return out;
}

std::string QuotePosixSingle(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out.push_back(c);
    }
    out.push_back('\'');
    return out;
}

bool RunProcessCapture(const std::wstring& cmdLine, const std::wstring& workDir, std::atomic<bool>& cancel,
                       std::string& stdoutOut, std::string& stderrOut, DWORD& exitCodeOut, std::string& errorOut) {
    stdoutOut.clear();
    stderrOut.clear();
    exitCodeOut = 1;

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE outR = nullptr, outW = nullptr, errR = nullptr, errW = nullptr;
    if (!CreatePipe(&outR, &outW, &sa, 0) || !CreatePipe(&errR, &errW, &sa, 0)) {
        if (outR) CloseHandle(outR);
        if (outW) CloseHandle(outW);
        if (errR) CloseHandle(errR);
        if (errW) CloseHandle(errW);
        errorOut = "Could not create pipes for subprocess.";
        return false;
    }
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = outW;
    si.hStdError = errW;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmdLine;
    const BOOL ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                   workDir.empty() ? nullptr : workDir.c_str(), &si, &pi);
    const DWORD startError = GetLastError();
    CloseHandle(outW);
    CloseHandle(errW);
    if (!ok) {
        CloseHandle(outR);
        CloseHandle(errR);
        errorOut = "Could not start " + WideToUtf8(cmdLine.substr(0, cmdLine.find(L' '))) + ": " +
                   WideToUtf8(LastErrorMessage(startError)) + " Check that it is installed and on PATH.";
        return false;
    }

    auto readPipe = [](HANDLE h, std::string& dst) {
        char buf[4096];
        DWORD got = 0;
        while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0) {
            if (dst.size() < 4 * 1024 * 1024) dst.append(buf, got);
        }
    };
    std::thread outReader(readPipe, outR, std::ref(stdoutOut));
    std::thread errReader(readPipe, errR, std::ref(stderrOut));

    while (WaitForSingleObject(pi.hProcess, 80) == WAIT_TIMEOUT) {
        if (cancel.load()) {
            TerminateProcess(pi.hProcess, 1);
            break;
        }
    }
    GetExitCodeProcess(pi.hProcess, &exitCodeOut);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (outReader.joinable()) outReader.join();
    if (errReader.joinable()) errReader.join();
    CloseHandle(outR);
    CloseHandle(errR);
    if (cancel.load()) {
        errorOut = "Operation cancelled.";
        return false;
    }
    return true;
}

bool PickFolder(HWND owner, std::string& folder) {
    IFileDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg)
        return false;
    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts))) dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST);
    bool picked = false;
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                folder = WideToUtf8(path);
                CoTaskMemFree(path);
                picked = true;
            }
            item->Release();
        }
    }
    dlg->Release();
    return picked;
}

bool PickTextFile(HWND owner, std::string& filePath) {
    wchar_t buf[MAX_PATH * 4] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"PR File Lists (*.json;*.txt;*.diff)\0*.json;*.txt;*.diff\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(buf));
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    filePath = WideToUtf8(buf);
    return true;
}

std::string FormatSize(uint64_t bytes, bool exists) {
    if (!exists) return "-";
    if (bytes < 1024) return std::to_string(bytes) + " B";
    if (bytes < 1024 * 1024) return std::to_string(bytes / 1024) + " KB";
    return std::to_string(bytes / (1024 * 1024)) + " MB";
}

int64_t FileWriteUnixSeconds(const std::filesystem::path& p) {
    std::error_code ec;
    const auto ft = std::filesystem::last_write_time(p, ec);
    if (ec) return 0;
    const auto sys = std::chrono::clock_cast<std::chrono::system_clock>(ft);
    return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
}

// Runs a non-interactive batch sha256sum over SSH to compare exact remote content hashes.
// Best-effort: returns empty map silently if the remote host does not support sha256sum or requires interactive auth.
std::map<std::string, std::string> FetchRemoteSha256(const TargetHost& target, const std::string& remoteBase,
                                                     const std::vector<std::string>& existingRelPaths,
                                                     std::atomic<bool>& cancel) {
    if (existingRelPaths.empty() || target.sshCommandLine.empty()) return {};
    // Build remote shell command: sha256sum -- '<path1>' '<path2>' ...
    // Chunk to avoid exceeding remote ARG_MAX / Windows 32 KB command-line limits.
    std::map<std::string, std::string> allHashes;
    size_t idx = 0;
    while (idx < existingRelPaths.size() && !cancel.load()) {
        std::string remoteCmd = "sha256sum --";
        size_t count = 0;
        while (idx < existingRelPaths.size() && remoteCmd.size() < 4000) {
            const std::string full = JoinRemotePath(remoteBase, existingRelPaths[idx]);
            if (PlainRemotePath(full)) {
                remoteCmd += " " + QuotePosixSingle(full);
                ++count;
            }
            ++idx;
        }
        if (count == 0) break;

        // Strip leading "ssh.exe " / "ssh " and inject -o BatchMode=yes -T so it never blocks waiting for a TTY prompt.
        std::string sshArgs = target.sshCommandLine;
        const size_t firstSpace = sshArgs.find(' ');
        if (firstSpace == std::string::npos) return {};
        const std::string exe = sshArgs.substr(0, firstSpace);
        const std::string rest = sshArgs.substr(firstSpace + 1);
        const std::string fullCmd = exe + " -o BatchMode=yes -o ClearAllForwardings=yes -o RemoteCommand=none "
                                          "-o ForwardAgent=no -T " + rest + " " + QuoteWinArg(remoteCmd);

        std::string out, err;
        DWORD code = 0;
        std::string procErr;
        if (!RunProcessCapture(Utf8ToWide(fullCmd), L"", cancel, out, err, code, procErr)) return allHashes;
        auto parsed = ParseSha256SumOutput(out, remoteBase);
        for (auto& kv : parsed) allHashes[kv.first] = kv.second;
    }
    return allHashes;
}

struct PrSyncDialogState {
    std::vector<TargetHost> targets;
    PrSyncInitial initial;
    HWND hwnd = nullptr;

    std::vector<PrDiffRow> rows;
    std::string resolvedRemoteBase;
    std::string localRepoDir;

    std::atomic<bool> busy{false};
    std::atomic<bool> cancel{false};
    std::thread worker;
    std::mutex activeSftpLock;
    std::shared_ptr<SftpConnection> activeSftp;

    std::mutex msgLock;
    std::string pendingStatus;
    std::vector<PrDiffRow> pendingRows;
    std::string pendingResolvedBase;
    std::string pendingError;
    int uploadedCount = 0;
    int skippedCount = 0;

    ~PrSyncDialogState() { JoinWorker(); }

    void JoinWorker() {
        cancel.store(true);
        {
            std::lock_guard<std::mutex> g(activeSftpLock);
            if (activeSftp) activeSftp->Abort();
        }
        if (worker.joinable()) worker.join();
    }

    void PostStatus(const std::string& text) {
        {
            std::lock_guard<std::mutex> g(msgLock);
            pendingStatus = text;
        }
        if (hwnd) PostMessageW(hwnd, kMsgStatus, 0, 0);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<PrSyncDialogState*>(lParam);
            self->hwnd = hwnd;
            self->OnInit();
            return TRUE;
        }
        auto* self = reinterpret_cast<PrSyncDialogState*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;

        if (msg == kMsgStatus) {
            std::string text;
            {
                std::lock_guard<std::mutex> g(self->msgLock);
                text = self->pendingStatus;
            }
            SetText(hwnd, kIdStatus, text);
            return TRUE;
        }
        if (msg == kMsgCompareDone) {
            self->OnCompareDone();
            return TRUE;
        }
        if (msg == kMsgUploadDone) {
            self->OnUploadDone();
            return TRUE;
        }
        if (msg == WM_CLOSE) {
            self->JoinWorker();
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        if (msg != WM_COMMAND) return FALSE;

        switch (LOWORD(wParam)) {
            case kIdHost:
                if (HIWORD(wParam) == CBN_SELCHANGE) self->UpdateHostBanner();
                return TRUE;
            case kIdSourceMode:
                if (HIWORD(wParam) == CBN_SELCHANGE) self->UpdateSourceModeUi();
                return TRUE;
            case kIdBrowseLocal: {
                std::string dir = GetText(hwnd, kIdLocalDir);
                if (PickFolder(hwnd, dir)) SetText(hwnd, kIdLocalDir, dir);
                return TRUE;
            }
            case kIdBrowseList: {
                std::string file;
                if (PickTextFile(hwnd, file)) SetText(hwnd, kIdPrInput, file);
                return TRUE;
            }
            case kIdCompare: self->StartCompare(); return TRUE;
            case kIdSelectChanged: self->SelectChangedOnly(); return TRUE;
            case kIdUpload: self->StartUpload(); return TRUE;
            case kIdCancelOp:
                self->cancel.store(true);
                {
                    std::lock_guard<std::mutex> g(self->activeSftpLock);
                    if (self->activeSftp) self->activeSftp->Cancel();
                }
                self->PostStatus("Cancelling...");
                return TRUE;
            case IDHELP: OpenHelp(HelpAt{"Uploading a pull request's files"}); return TRUE;
            case IDCANCEL:
                self->JoinWorker();
                EndDialog(hwnd, IDCANCEL);
                return TRUE;
        }
        return FALSE;
    }

    HWND List() const { return GetDlgItem(hwnd, kIdList); }

    const TargetHost* SelectedTarget() const {
        const int sel = static_cast<int>(SendDlgItemMessageW(hwnd, kIdHost, CB_GETCURSEL, 0, 0));
        if (sel < 0 || static_cast<size_t>(sel) >= targets.size()) return nullptr;
        return &targets[static_cast<size_t>(sel)];
    }

    void OnInit() {
        CenterOnOwner(hwnd);
        int initialHostIdx = 0;
        for (size_t i = 0; i < targets.size(); ++i) {
            std::wstring label = Utf8ToWide(targets[i].name + (targets[i].production ? "  [PRODUCTION]" : ""));
            SendDlgItemMessageW(hwnd, kIdHost, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
            if (!initial.activeHostName.empty() && targets[i].name == initial.activeHostName)
                initialHostIdx = static_cast<int>(i);
        }
        if (!targets.empty()) SendDlgItemMessageW(hwnd, kIdHost, CB_SETCURSEL, static_cast<WPARAM>(initialHostIdx), 0);

        SetText(hwnd, kIdRemoteDir, initial.activeRemoteDir.empty() ? "." : initial.activeRemoteDir);
        if (!initial.activeLocalDir.empty()) {
            SetText(hwnd, kIdLocalDir, initial.activeLocalDir);
        }

        SendDlgItemMessageW(hwnd, kIdSourceMode, CB_ADDSTRING, 0,
                            reinterpret_cast<LPARAM>(L"GitHub PR # or URL (gh pr view)"));
        SendDlgItemMessageW(hwnd, kIdSourceMode, CB_ADDSTRING, 0,
                            reinterpret_cast<LPARAM>(L"Git diff vs base branch (git diff)"));
        SendDlgItemMessageW(hwnd, kIdSourceMode, CB_ADDSTRING, 0,
                            reinterpret_cast<LPARAM>(L"File list on disk (JSON / git / txt)"));
        SendDlgItemMessageW(hwnd, kIdSourceMode, CB_SETCURSEL, 0, 0);
        CheckDlgButton(hwnd, kIdUseSha256, BST_CHECKED);

        HWND list = List();
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_CHECKBOXES | LVS_EX_GRIDLINES);
        SetColumns(list, {{L"File", 34}, {L"PR", 10}, {L"Diff Status", 13}, {L"Local", 10}, {L"Remote", 10},
                          {L"Details", 23}});

        UpdateHostBanner();
        UpdateSourceModeUi();
        UpdateBusyUi();
        if (targets.empty())
            SetText(hwnd, kIdStatus, "No SSH hosts configured. Add an SSH host first under SSH > Add a host...");
        else
            SetText(hwnd, kIdStatus,
                    "Enter a PR number/URL or Git base branch, then click Compare PR with SSH.");
    }

    void UpdateHostBanner() {
        const TargetHost* t = SelectedTarget();
        if (t && t->production) {
            SetText(hwnd, kIdProdWarning,
                    "WARNING: \"" + t->name + "\" is marked as a PRODUCTION system. Uploads will require confirmation.");
        } else {
            SetText(hwnd, kIdProdWarning, "");
        }
    }

    void UpdateSourceModeUi() {
        const int mode = static_cast<int>(SendDlgItemMessageW(hwnd, kIdSourceMode, CB_GETCURSEL, 0, 0));
        EnableWindow(GetDlgItem(hwnd, kIdBrowseList), mode == 2);
        if (mode == 1 && GetText(hwnd, kIdPrInput).empty()) SetText(hwnd, kIdPrInput, "origin/main");
    }

    void UpdateBusyUi() {
        const bool b = busy.load();
        const bool hasTargets = !targets.empty();
        EnableWindow(GetDlgItem(hwnd, kIdHost), !b && hasTargets);
        EnableWindow(GetDlgItem(hwnd, kIdRemoteDir), !b);
        EnableWindow(GetDlgItem(hwnd, kIdLocalDir), !b);
        EnableWindow(GetDlgItem(hwnd, kIdBrowseLocal), !b);
        EnableWindow(GetDlgItem(hwnd, kIdSourceMode), !b);
        EnableWindow(GetDlgItem(hwnd, kIdPrInput), !b);
        EnableWindow(GetDlgItem(hwnd, kIdUseSha256), !b);
        EnableWindow(GetDlgItem(hwnd, kIdCompare), !b && hasTargets);
        EnableWindow(GetDlgItem(hwnd, kIdSelectChanged), !b && !rows.empty());
        EnableWindow(GetDlgItem(hwnd, kIdUpload), !b && !rows.empty());
        EnableWindow(GetDlgItem(hwnd, kIdCancelOp), b);
    }

    void FillTable() {
        HWND list = List();
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < rows.size(); ++i) {
            const PrDiffRow& r = rows[i];
            SetRow(list, static_cast<int>(i),
                   {Utf8ToWide(r.path), Utf8ToWide(PrStatusLabel(r.prStatus)), Utf8ToWide(SyncStateLabel(r.state)),
                    Utf8ToWide(FormatSize(r.local.size, r.local.exists)),
                    Utf8ToWide(FormatSize(r.remote.size, r.remote.exists)), Utf8ToWide(r.detail)});
            ListView_SetCheckState(list, static_cast<int>(i), r.selected ? TRUE : FALSE);
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
    }

    void SyncChecksFromList() {
        HWND list = List();
        for (size_t i = 0; i < rows.size(); ++i) {
            rows[i].selected = ListView_GetCheckState(list, static_cast<int>(i)) != 0;
        }
    }

    void SelectChangedOnly() {
        HWND list = List();
        for (size_t i = 0; i < rows.size(); ++i) {
            rows[i].selected = (rows[i].state == SyncState::NewOnRemote || rows[i].state == SyncState::Changed);
            ListView_SetCheckState(list, static_cast<int>(i), rows[i].selected ? TRUE : FALSE);
        }
    }

    void StartCompare() {
        if (busy.load()) return;
        const TargetHost* targetPtr = SelectedTarget();
        if (!targetPtr) {
            ErrorBox(hwnd, L"Select an SSH host first.", HelpAt{"Uploading a pull request's files"});
            return;
        }
        const TargetHost target = *targetPtr;
        const std::string remoteDir = GetText(hwnd, kIdRemoteDir);
        const std::string localDir = GetText(hwnd, kIdLocalDir);
        const int mode = static_cast<int>(SendDlgItemMessageW(hwnd, kIdSourceMode, CB_GETCURSEL, 0, 0));
        const std::string sourceInput = GetText(hwnd, kIdPrInput);
        const bool useSha256 = IsDlgButtonChecked(hwnd, kIdUseSha256) == BST_CHECKED;

        std::error_code ec;
        if (localDir.empty() || !std::filesystem::is_directory(Utf8ToWide(localDir), ec)) {
            ErrorBox(hwnd, L"Choose an existing local repository folder.", HelpAt{"Uploading a pull request's files"});
            return;
        }
        if (mode == 0 || mode == 1) {
            const std::string refErr = ValidatePrSource(sourceInput);
            if (!refErr.empty()) {
                ErrorBox(hwnd, Utf8ToWide(refErr), HelpAt{"Uploading a pull request's files"});
                return;
            }
        } else if (sourceInput.empty()) {
            ErrorBox(hwnd, L"Choose a PR file list on disk.", HelpAt{"Uploading a pull request's files"});
            return;
        }

        const std::string sftpCmd = SftpCommandLine(target.sshCommandLine);
        if (sftpCmd.empty()) {
            ErrorBox(hwnd, L"Cannot derive an SFTP command for the selected SSH host.", HelpAt{"Uploading a pull request's files"});
            return;
        }

        JoinWorker();
        busy.store(true);
        cancel.store(false);
        localRepoDir = localDir;
        UpdateBusyUi();

        worker = std::thread([this, target, sftpCmd, remoteDir, localDir, mode, sourceInput, useSha256]() {
            std::string why;
            if (Guarded("Comparing a pull request", [&] {
                std::string error;
                std::vector<PrFileEntry> prFiles;
                std::string resolvedBase = remoteDir.empty() ? "." : remoteDir;
                // SFTP doesn't expand ~ (the folder is often filled in from a prompt's "~/src"): a path that isn't absolute
                // is taken from the login's own folder, so ~ is the same as "." there.
                if (resolvedBase == "~") resolvedBase = ".";
                else if (resolvedBase.rfind("~/", 0) == 0) resolvedBase = resolvedBase.size() > 2 ? resolvedBase.substr(2) : ".";

                if (mode == 0) {
                    PostStatus("Fetching PR file list via gh pr view " + sourceInput + "...");
                    std::string out, err;
                    DWORD code = 0;
                    const std::string cmd = "gh pr view " + QuoteWinArg(sourceInput) + " --json files";
                    if (!RunProcessCapture(Utf8ToWide(cmd), Utf8ToWide(localDir), cancel, out, err, code, error)) {
                        // error already set
                    } else if (code != 0) {
                        error = "gh pr view failed: " + (err.empty() ? out : err);
                    } else {
                        prFiles = ParseGhPrFilesJson(out, &error);
                    }
                } else if (mode == 1) {
                    PostStatus("Running git diff --name-status " + sourceInput + "...HEAD...");
                    std::string out, err;
                    DWORD code = 0;
                    const std::string cmd = "git diff --name-status " + QuoteWinArg(sourceInput + "...HEAD");
                    if (!RunProcessCapture(Utf8ToWide(cmd), Utf8ToWide(localDir), cancel, out, err, code, error)) {
                        // error already set
                    } else if (code != 0) {
                        error = "git diff failed: " + (err.empty() ? out : err);
                    } else {
                        prFiles = ParseGitNameStatus(out);
                    }
                } else {
                    PostStatus("Reading PR file list from disk...");
                    std::ifstream in(Utf8ToWide(sourceInput), std::ios::binary);
                    if (!in) {
                        error = "Could not open the selected file list.";
                    } else {
                        std::ostringstream ss;
                        ss << in.rdbuf();
                        prFiles = ParsePrFileList(ss.str(), &error);
                    }
                }

                std::vector<PrDiffRow> computed;
                if (error.empty() && prFiles.empty()) {
                    error = "No files were found in that PR / diff list.";
                }

                if (error.empty() && !cancel.load()) {
                    PostStatus("Inspecting " + std::to_string(prFiles.size()) + " local files...");
                    std::map<std::string, LocalFileInfo> localMap;
                    const std::filesystem::path baseLocal(Utf8ToWide(localDir));
                    for (const PrFileEntry& e : prFiles) {
                        if (cancel.load()) break;
                        if (e.status == PrFileStatus::Deleted) continue;
                        const std::filesystem::path full = baseLocal / Utf8ToWide(e.path);
                        LocalFileInfo info;
                        std::error_code ec;
                        if (std::filesystem::is_regular_file(full, ec)) {
                            // A link in the branch mustn't have a file from elsewhere on this computer sent.
                            const std::filesystem::path inside = std::filesystem::canonical(full, ec).lexically_relative(std::filesystem::canonical(baseLocal, ec));
                            if (ec || inside.empty() || *inside.begin() == "..") {
                                error = e.path + " is a link to a file outside the repository's folder, so nothing was compared.";
                                break;
                            }
                            info.exists = true;
                            info.size = std::filesystem::file_size(full, ec);
                            info.mtime = FileWriteUnixSeconds(full);
                            if (useSha256) {
                                std::string hash;
                                if (ComputeFileSha256Hex(full, hash)) info.sha256 = std::move(hash);
                            }
                        }
                        localMap[e.path] = std::move(info);
                    }

                    if (error.empty() && !cancel.load()) {
                        PostStatus("Connecting via SFTP to " + target.name + "...");
                        auto conn = std::make_shared<SftpConnection>(sftpCmd, [] {}, "PR Sync on " + target.name,
                                                                     target.passwordFrom);
                        {
                            std::lock_guard<std::mutex> g(activeSftpLock);
                            activeSftp = conn;
                            if (cancel.load()) conn->Abort();  // closed just before
                        }

                        std::map<std::string, RemoteFileInfo> remoteMap;
                        std::vector<std::string> remoteExisting;
                        std::string sftpErr;
                        const bool ok = conn->RunAndWait(
                            [&](SftpClient& client, std::string& jobErr) -> bool {
                                std::string real;
                                if (!client.RealPath(resolvedBase, real, jobErr)) return false;
                                resolvedBase = real;
                                for (size_t i = 0; i < prFiles.size(); ++i) {
                                    if (cancel.load()) {
                                        jobErr = "Operation cancelled.";
                                        return false;
                                    }
                                    PostStatus("Checking remote files (" + std::to_string(i + 1) + "/" +
                                               std::to_string(prFiles.size()) + ")...");
                                    const std::string rpath = JoinRemotePath(resolvedBase, prFiles[i].path);
                                    SftpAttrs attrs{};
                                    std::string statErr;
                                    RemoteFileInfo ri;
                                    if (client.Stat(rpath, attrs, statErr) && !attrs.isDirectory()) {
                                        ri.exists = true;
                                        ri.size = attrs.size;
                                        ri.mtime = attrs.mtime;
                                        remoteExisting.push_back(prFiles[i].path);
                                    }
                                    remoteMap[prFiles[i].path] = ri;
                                }
                                return true;
                            },
                            sftpErr, 60000);

                        {
                            std::lock_guard<std::mutex> g(activeSftpLock);
                            activeSftp.reset();
                        }
                        // Ends the job if it outran its time limit: it writes to the variables here.
                        conn.reset();

                        if (!ok) {
                            error = sftpErr.empty() ? "SFTP comparison failed." : sftpErr;
                        } else if (!cancel.load()) {
                            if (useSha256 && !remoteExisting.empty()) {
                                PostStatus("Computing remote SHA-256 digests on " + target.name + "...");
                                auto remoteHashes = FetchRemoteSha256(target, resolvedBase, remoteExisting, cancel);
                                for (const auto& kv : remoteHashes) {
                                    auto it = remoteMap.find(kv.first);
                                    if (it != remoteMap.end()) it->second.sha256 = kv.second;
                                }
                            }
                            computed = ComputePrSshDiff(prFiles, localMap, remoteMap);
                        }
                    }
                }

                {
                    std::lock_guard<std::mutex> g(msgLock);
                    pendingError = error;
                    pendingRows = std::move(computed);
                    pendingResolvedBase = resolvedBase;
                }
                if (hwnd) PostMessageW(hwnd, kMsgCompareDone, 0, 0);
            }, &why))
                return;
            Stopped(why, kMsgCompareDone);
        });
    }

    // On the worker, when an unexpected error ended it: the dialog mustn't stay busy.
    void Stopped(const std::string& why, UINT done) {
        {
            std::lock_guard<std::mutex> g(activeSftpLock);
            activeSftp.reset();
        }
        {
            std::lock_guard<std::mutex> g(msgLock);
            pendingError = "It stopped because of an unexpected error: " + why;
            pendingRows.clear();
            uploadedCount = 0;
        }
        if (hwnd) PostMessageW(hwnd, done, 0, 0);
    }

    void OnCompareDone() {
        if (worker.joinable()) worker.join();
        busy.store(false);
        std::string err;
        {
            std::lock_guard<std::mutex> g(msgLock);
            err = pendingError;
            if (err.empty()) {
                rows = std::move(pendingRows);
                resolvedRemoteBase = pendingResolvedBase;
            }
        }
        UpdateBusyUi();
        if (!err.empty()) {
            if (!cancel.load()) LogError("Comparing a pull request", err);
            SetText(hwnd, kIdStatus, err);
            return;
        }
        if (!resolvedRemoteBase.empty()) SetText(hwnd, kIdRemoteDir, resolvedRemoteBase);
        FillTable();
        size_t changedCount = 0, unchangedCount = 0;
        for (const PrDiffRow& r : rows) {
            if (r.state == SyncState::NewOnRemote || r.state == SyncState::Changed) ++changedCount;
            else if (r.state == SyncState::Unchanged) ++unchangedCount;
        }
        SetText(hwnd, kIdStatus,
                "Compared " + std::to_string(rows.size()) + " PR files: " + std::to_string(changedCount) +
                    " changed/new (checked), " + std::to_string(unchangedCount) + " unchanged.");
    }

    void StartUpload() {
        if (busy.load() || rows.empty()) return;
        SyncChecksFromList();
        const std::vector<std::string> toUpload = SelectFilesToUpload(rows);
        if (toUpload.empty()) {
            ErrorBox(hwnd, L"No changed or new files are checked for upload.", HelpAt{"Uploading a pull request's files"}, L"Termi-nous", MB_ICONINFORMATION);
            return;
        }
        const TargetHost* targetPtr = SelectedTarget();
        if (!targetPtr) return;
        const TargetHost target = *targetPtr;
        if (target.production) {
            const std::wstring msg = Utf8ToWide("WARNING: \"" + target.name +
                                                "\" is marked as a PRODUCTION system.\n\nUpload " +
                                                std::to_string(toUpload.size()) + " changed file(s) to " +
                                                resolvedRemoteBase + "?");
            if (MessageBoxW(hwnd, msg.c_str(), L"Production Upload Confirmation", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) !=
                IDYES)
                return;
        }
        const std::string sftpCmd = SftpCommandLine(target.sshCommandLine);
        if (sftpCmd.empty()) {
            ErrorBox(hwnd, L"Cannot derive an SFTP command for the selected SSH host.", HelpAt{"Uploading a pull request's files"});
            return;
        }

        JoinWorker();
        busy.store(true);
        cancel.store(false);
        UpdateBusyUi();
        const std::string remoteBase = resolvedRemoteBase;
        const std::string localDir = localRepoDir;

        worker = std::thread([this, target, sftpCmd, remoteBase, localDir, toUpload]() {
            std::string why;
            if (Guarded("Uploading a pull request's files", [&] {
                PostStatus("Connecting via SFTP to upload " + std::to_string(toUpload.size()) + " changed file(s)...");
                auto conn = std::make_shared<SftpConnection>(sftpCmd, [] {}, "PR Upload to " + target.name,
                                                             target.passwordFrom);
                {
                    std::lock_guard<std::mutex> g(activeSftpLock);
                    activeSftp = conn;
                }

                int uploaded = 0;
                std::string error;
                const std::filesystem::path baseLocal(Utf8ToWide(localDir));
                const bool ok = conn->RunAndWait(
                    [&](SftpClient& client, std::string& jobErr) -> bool {
                        std::string base = remoteBase;
                        if (base.empty() || base == ".") {
                            if (!client.RealPath(".", base, jobErr)) return false;
                        }
                        for (size_t i = 0; i < toUpload.size(); ++i) {
                            if (cancel.load()) {
                                jobErr = "Upload cancelled.";
                                return false;
                            }
                            const std::string& rel = toUpload[i];
                            PostStatus("Uploading (" + std::to_string(i + 1) + "/" + std::to_string(toUpload.size()) +
                                       "): " + rel);
                            for (const std::string& dir : RemoteParentDirs(base, rel)) {
                                SftpAttrs attrs{};
                                std::string statErr;
                                if (!client.Stat(dir, attrs, statErr)) {
                                    std::string mkErr;
                                    client.MakeFolder(dir, mkErr);  // ignore if created concurrently
                                }
                            }
                            const std::filesystem::path localFile = baseLocal / Utf8ToWide(rel);
                            const std::string remoteFile = JoinRemotePath(base, rel);
                            const bool upOk = client.Upload(
                                localFile, remoteFile,
                                [this](uint64_t, uint64_t) -> bool { return !cancel.load(); }, jobErr);
                            if (!upOk) return false;
                            ++uploaded;
                        }
                        return true;
                    },
                    error, 300000);

                {
                    std::lock_guard<std::mutex> g(activeSftpLock);
                    activeSftp.reset();
                }
                conn.reset();  // as when comparing

                {
                    std::lock_guard<std::mutex> g(msgLock);
                    pendingError = ok ? std::string() : (error.empty() ? "SFTP upload failed." : error);
                    uploadedCount = uploaded;
                    skippedCount = static_cast<int>(rows.size()) - uploaded;
                }
                if (hwnd) PostMessageW(hwnd, kMsgUploadDone, 0, 0);
            }, &why))
                return;
            Stopped(why, kMsgUploadDone);
        });
    }

    void OnUploadDone() {
        if (worker.joinable()) worker.join();
        busy.store(false);
        std::string err;
        int uploaded = 0;
        {
            std::lock_guard<std::mutex> g(msgLock);
            err = pendingError;
            uploaded = uploadedCount;
        }
        UpdateBusyUi();
        if (!err.empty()) {
            if (!cancel.load()) LogError("Uploading a pull request's files", err);
            SetText(hwnd, kIdStatus,
                    "Uploaded " + std::to_string(uploaded) + " file(s) before stopping: " + err);
            return;
        }
        for (PrDiffRow& r : rows) {
            if (r.selected && (r.state == SyncState::NewOnRemote || r.state == SyncState::Changed)) {
                r.state = SyncState::Unchanged;
                r.selected = false;
                r.remote.exists = true;
                r.remote.size = r.local.size;
                r.detail = "Uploaded to remote";
            }
        }
        FillTable();
        SetText(hwnd, kIdStatus, "Successfully uploaded " + std::to_string(uploaded) + " changed file(s) via SFTP.");
    }
};

}  // namespace

void ShowPrSyncDialog(HWND owner, const std::vector<Host>& savedHosts, const std::vector<std::string>& configHosts,
                      const PrSyncInitial& initial) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);

    PrSyncDialogState d;
    d.initial = initial;
    for (const Host& h : savedHosts) {
        d.targets.push_back({h.name, HostCommandLine(h), h.passwordFrom, h.production});
    }
    for (const std::string& alias : configHosts) {
        const bool exists = std::any_of(savedHosts.begin(), savedHosts.end(),
                                        [&](const Host& h) { return h.name == alias; });
        if (!exists) d.targets.push_back({alias, "ssh.exe " + alias, "", false});
    }

    TemplateBuilder t(L"Diff PR with SSH Host & Upload Changed Files",
                      WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 440, 304);
    t.Add(kStatic, L"SSH &Host:", kNoId, SS_LEFT, 8, 10, 56, 9);
    t.Add(kComboBox, L"", kIdHost, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 68, 8, 170, 120);
    t.Add(kStatic, L"&Remote dir:", kNoId, SS_LEFT, 246, 10, 42, 9);
    t.Add(kEditBox, L"", kIdRemoteDir, WS_TABSTOP | ES_AUTOHSCROLL, 290, 8, 142, 13, WS_EX_CLIENTEDGE);

    t.Add(kStatic, L"&Local repo:", kNoId, SS_LEFT, 8, 28, 56, 9);
    t.Add(kEditBox, L"", kIdLocalDir, WS_TABSTOP | ES_AUTOHSCROLL, 68, 26, 304, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"&Browse...", kIdBrowseLocal, WS_TABSTOP | BS_PUSHBUTTON, 376, 25, 56, 15);

    t.Add(kStatic, L"PR &Source:", kNoId, SS_LEFT, 8, 46, 56, 9);
    t.Add(kComboBox, L"", kIdSourceMode, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 68, 44, 146, 90);
    t.Add(kEditBox, L"", kIdPrInput, WS_TABSTOP | ES_AUTOHSCROLL, 218, 44, 154, 13, WS_EX_CLIENTEDGE);
    t.Add(kButton, L"&File...", kIdBrowseList, WS_TABSTOP | BS_PUSHBUTTON, 376, 43, 56, 15);

    t.Add(kButton, L"Compare exact SH&A-256 on remote (via SSH, falls back to size/mtime)", kIdUseSha256,
          WS_TABSTOP | BS_AUTOCHECKBOX, 68, 63, 272, 11);
    t.Add(kButton, L"&Compare PR with SSH", kIdCompare, WS_TABSTOP | BS_DEFPUSHBUTTON, 344, 61, 88, 15);

    t.Add(kStatic, L"", kIdProdWarning, SS_LEFT | SS_ENDELLIPSIS, 8, 79, 424, 10);

    t.Add(WC_LISTVIEWW, L"", kIdList,
          WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 8, 92, 424, 168);

    t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_ENDELLIPSIS, 8, 266, 424, 10);
    t.Add(kButton, L"Select Chan&ged Only", kIdSelectChanged, WS_TABSTOP | BS_PUSHBUTTON, 8, 282, 86, 15);
    t.Add(kButton, L"&Upload Selected Changed", kIdUpload, WS_TABSTOP | BS_PUSHBUTTON, 98, 282, 104, 15);
    t.Add(kButton, L"S&top", kIdCancelOp, WS_TABSTOP | BS_PUSHBUTTON, 206, 282, 44, 15);
    t.Add(kButton, L"&Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 320, 282, 54, 15);
    t.Add(kButton, L"Close", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 378, 282, 54, 15);

    DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<PrSyncDialogState::Proc>,
                            reinterpret_cast<LPARAM>(&d));
}

}  // namespace tn::prsync
