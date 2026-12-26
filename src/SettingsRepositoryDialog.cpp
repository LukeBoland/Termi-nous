#include "SettingsRepositoryDialog.h"

#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "Config.h"
#include "DialogKit.h"
#include "ErrorLog.h"
#include "GuardedProc.h"
#include "SettingsRepository.h"

namespace tn {

namespace {

enum : WORD {
    kIdAddress = 540,
    kIdBranch,
    kIdFolder,
    kIdStatus,
    kIdFiles,  // and those after it
};
constexpr UINT kMsgStep = WM_APP + 1;  // lParam: what is being done, a const char* that stays valid
constexpr UINT kMsgDone = WM_APP + 2;
constexpr HelpAt kHelp{"Uploading the settings to a git repository"};

std::wstring WorkFolder() {
    PWSTR path = nullptr;
    std::wstring folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path))) folder = std::wstring(path) + L"\\Termi-nous\\settings-upload";
    CoTaskMemFree(path);
    return folder;
}

struct UploadDialog {
    HWND hwnd = nullptr;
    SettingsRepository to;
    std::vector<const SettingsUploadFile*> files;  // those there are

    std::atomic<bool> cancel = false;
    std::unique_ptr<SettingsGit> upload;
    std::thread worker;
    // The worker's, until it is joined.
    bool sending = false, ok = false, changed = false;
    std::string error;

    void Run(HWND owner) {
        to = SettingsRepositoryFromJson(ReadSettingsValue("settingsRepository"));
        for (const SettingsUploadFile& f : SettingsUploadFiles()) {
            const std::wstring path = SettingsDirectory() + L"\\" + Utf8ToWide(f.name);
            if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) files.push_back(&f);
        }
        const short below = static_cast<short>(96 + 12 * files.size());
        TemplateBuilder t(L"Upload Settings", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 320,
                          static_cast<short>(below + 80));
        t.Add(kStatic, L"&Repository:", kNoId, SS_LEFT, 10, 12, 48, 9);
        t.Add(kEditBox, L"", kIdAddress, WS_TABSTOP | ES_AUTOHSCROLL, 60, 10, 250, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"https://..., ssh://..., user@host:path, or a folder. Without a password: git signs in by itself.", kNoId,
              SS_LEFT, 60, 25, 250, 9);
        t.Add(kStatic, L"&Branch:", kNoId, SS_LEFT, 10, 42, 48, 9);
        t.Add(kEditBox, L"", kIdBranch, WS_TABSTOP | ES_AUTOHSCROLL, 60, 40, 110, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Empty: the repository's default", kNoId, SS_LEFT, 176, 42, 134, 9);
        t.Add(kStatic, L"&Folder in it:", kNoId, SS_LEFT, 10, 60, 48, 9);
        t.Add(kEditBox, L"", kIdFolder, WS_TABSTOP | ES_AUTOHSCROLL, 60, 58, 110, 13, WS_EX_CLIENTEDGE);
        t.Add(kStatic, L"Empty: its top", kNoId, SS_LEFT, 176, 60, 134, 9);
        t.Add(kStatic, L"Files to upload:", kNoId, SS_LEFT, 10, 80, 300, 9);
        for (size_t i = 0; i < files.size(); ++i)
            t.Add(kButton, Utf8ToWide(std::string(files[i]->name) + " (" + files[i]->what + ")").c_str(), static_cast<WORD>(kIdFiles + i),
                  WS_TABSTOP | BS_AUTOCHECKBOX, 18, static_cast<short>(91 + 12 * i), 292, 11);
        t.Add(kStatic, L"They have host names, addresses and folder names in them. Use a private repository.", kNoId, SS_LEFT, 10, below, 300, 9);
        t.Add(kStatic, L"", kIdStatus, SS_LEFT | SS_NOPREFIX, 10, static_cast<short>(below + 16), 300, 28);
        const short row = static_cast<short>(below + 56);
        t.Add(kButton, L"Help", IDHELP, WS_TABSTOP | BS_PUSHBUTTON, 10, row, 54, 15);
        t.Add(kButton, L"&Upload...", IDOK, WS_TABSTOP | BS_DEFPUSHBUTTON, 198, row, 54, 15);
        t.Add(kButton, L"Close", IDCANCEL, WS_TABSTOP | BS_PUSHBUTTON, 256, row, 54, 15);
        DialogBoxIndirectParamW(GetModuleHandleW(nullptr), t.get(), owner, GuardedDialogProc<Proc>, reinterpret_cast<LPARAM>(this));
        // Also when the dialog went with Termi-nous' own window: git is stopped, and what the worker uses outlives it.
        cancel = true;
        if (worker.joinable()) worker.join();
    }

    void Status(const std::string& text) { SetText(hwnd, kIdStatus, text); }

    void Working(bool on) {
        for (int id : {static_cast<int>(kIdAddress), static_cast<int>(kIdBranch), static_cast<int>(kIdFolder), static_cast<int>(IDOK)})
            EnableWindow(GetDlgItem(hwnd, id), !on);
        for (size_t i = 0; i < files.size(); ++i) EnableWindow(GetDlgItem(hwnd, kIdFiles + static_cast<int>(i)), !on);
        SetText(hwnd, IDCANCEL, on ? "Stop" : "Close");
        // The button that had the focus is disabled now, or the one to go on with is back.
        SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(GetDlgItem(hwnd, on ? IDCANCEL : IDOK)), TRUE);
    }

    // The first half finds the branch and checks the files, the second sends them.
    void Start(bool second) {
        sending = second;
        ok = changed = false;
        error.clear();
        worker = std::thread([this, from = SettingsDirectory()] {
            std::string why;
            if (!Guarded("Uploading the settings", [&] { ok = sending ? upload->Upload(changed, error) : upload->Prepare(to, from, error); }, &why)) {
                ok = false;
                error.swap(why);
            }
            PostMessageW(hwnd, kMsgDone, 0, 0);
        });
    }

    void OnUpload() {
        to = {GetText(hwnd, kIdAddress), GetText(hwnd, kIdBranch), GetText(hwnd, kIdFolder), {}};
        while (!to.folder.empty() && (to.folder.back() == '/' || to.folder.back() == '\\') && to.folder.size() > 1) to.folder.pop_back();
        for (size_t i = 0; i < files.size(); ++i)
            if (IsDlgButtonChecked(hwnd, kIdFiles + static_cast<int>(i)) == BST_CHECKED) to.files.push_back(files[i]->name);
        const std::pair<int, std::string> problems[] = {
            {kIdAddress, RepositoryAddressProblem(to.address)},
            {kIdBranch, RepositoryBranchProblem(to.branch)},
            {kIdFolder, RepositoryFolderProblem(to.folder)},
            {kIdFiles, to.files.empty() ? "Choose at least one file." : ""},
        };
        for (const auto& [id, problem] : problems)
            if (!problem.empty()) {
                ErrorBox(hwnd, Utf8ToWide(problem), kHelp);
                SetFocus(GetDlgItem(hwnd, id));
                return;
            }
        const std::wstring git = FindGit(), work = WorkFolder();
        if (git.empty()) {
            ErrorBox(hwnd, L"Git isn't installed, or Termi-nous can't find it. Install Git for Windows, then try again.", kHelp);
            return;
        }
        if (work.empty()) {
            ErrorBox(hwnd, L"Windows doesn't say where your local settings folder is.", kHelp);
            return;
        }
        std::string why;
        if (!UpdateSettingsFile({{"settingsRepository", SettingsRepositoryToJson(to)}}, &why)) {
            ErrorBox(hwnd, Utf8ToWide(why), kHelpSettingsFile);
            return;
        }
        cancel = false;
        upload = std::make_unique<SettingsGit>(git, work, cancel, [window = hwnd](const char* step) {
            PostMessageW(window, kMsgStep, 0, reinterpret_cast<LPARAM>(step));
        });
        Working(true);
        Start(false);
    }

    void OnDone() {
        if (worker.joinable()) worker.join();
        std::string status;
        if (!ok) {
            Status("");
            upload.reset();
            Working(false);
            if (cancel) {
                Status(error);
                return;
            }
            LogError("Uploading the settings to a git repository", error);
            ErrorBox(hwnd, Utf8ToWide(error), kHelp);
            return;
        }
        const std::string where = to.address + ", branch " + upload->branch();
        if (!sending) {
            Status("");
            std::string question = "Upload these files?\n";
            for (const std::string& path : upload->Paths()) question += "\n- " + path;
            question += "\n\nTo: " + to.address + "\nBranch: " + upload->branch() +
                        "\n\nThey contain host names, addresses, user names and folder names, so the repository should be private. "
                        "Files of these names that are there already are replaced; their history stays.";
            if (!cancel && MessageBoxW(hwnd, Utf8ToWide(question).c_str(), L"Upload Settings", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES &&
                IsWindow(hwnd)) {
                Start(true);
                return;
            }
            status = "Nothing was uploaded.";
        } else {
            status = changed ? "Uploaded to " + where + "." : "Nothing to upload: " + where + " has the same files already.";
        }
        upload.reset();
        if (!IsWindow(hwnd)) return;  // Termi-nous was closed while the question was up
        Working(false);
        Status(status);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
            auto* self = reinterpret_cast<UploadDialog*>(lParam);
            self->hwnd = hwnd;
            CenterOnOwner(hwnd);
            SetText(hwnd, kIdAddress, self->to.address);
            SetText(hwnd, kIdBranch, self->to.branch);
            SetText(hwnd, kIdFolder, self->to.folder);
            for (size_t i = 0; i < self->files.size(); ++i) {
                const auto& chosen = self->to.files;
                const bool on = std::find(chosen.begin(), chosen.end(), self->files[i]->name) != chosen.end();
                CheckDlgButton(hwnd, kIdFiles + static_cast<int>(i), on ? BST_CHECKED : BST_UNCHECKED);
            }
            return TRUE;
        }
        auto* self = reinterpret_cast<UploadDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!self) return FALSE;
        if (msg == kMsgStep) {
            if (!self->cancel) self->Status(reinterpret_cast<const char*>(lParam));
            return TRUE;
        }
        if (msg == kMsgDone) {
            self->OnDone();
            return TRUE;
        }
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(wParam)) {
            case IDOK: self->OnUpload(); return TRUE;
            case IDHELP: OpenHelp(kHelp); return TRUE;
            case IDCANCEL:
                if (self->worker.joinable()) {
                    self->cancel = true;
                    self->Status("Stopping...");
                } else {
                    EndDialog(hwnd, IDCANCEL);
                }
                return TRUE;
        }
        return FALSE;
    }
};

}  // namespace

void ShowSettingsRepositoryDialog(HWND owner) {
    UploadDialog d;
    d.Run(owner);
}

}  // namespace tn
