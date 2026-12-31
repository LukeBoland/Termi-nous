// Updates from the GitHub releases: the check (by hand, and once a day), the offer, the download and the install.
// The network is used on threads of their own, which post what they found back to the window.
#include "AppWindow.h"

#include <commctrl.h>
#include <shellapi.h>

#include <ctime>
#include <filesystem>
#include <memory>
#include <thread>

#include "ErrorLog.h"
#include "Json.h"

#include "Updater.h"
#include "Utf.h"

namespace tn {

namespace {

constexpr WPARAM kUpdateChecked = 1;
constexpr WPARAM kUpdateProgress = 2;  // lParam: the percentage
constexpr WPARAM kUpdateDownloaded = 3;

constexpr UINT kUpdateBannerMs = 5 * 60 * 1000;  // the check at start: long enough to be seen when the panel comes down

constexpr int kButtonInstall = 100;
constexpr int kButtonPage = 101;
constexpr int kButtonLater = 102;

struct UpdateResult {
    bool asked = false;
    bool ok = false;
    update::Release release;
    std::string error;
    std::wstring file;
};

void PostResult(HWND hwnd, WPARAM what, UpdateResult* result) {
    if (!PostMessageW(hwnd, WM_APP_UPDATE, what, reinterpret_cast<LPARAM>(result))) delete result;  // window gone
}

std::string CurrentVersion() {
    // For trying the offer out against a real release (tests/live_update_test.py): the version to compare with.
    wchar_t pretend[32] = {};
    const DWORD n = GetEnvironmentVariableW(L"TN_UPDATE_AS_VERSION", pretend, static_cast<DWORD>(std::size(pretend)));
    if (n > 0 && n < std::size(pretend)) return WideToUtf8(pretend);
#ifdef TERMINOUS_VERSION
    return TERMINOUS_VERSION;
#else
    return "0";
#endif
}

std::wstring SelfPath() {
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    return self;
}

std::string Megabytes(uint64_t bytes) {
    const uint64_t tenths = (bytes * 10 + 512 * 1024) / (1024 * 1024);
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " MB";
}

}  // namespace

int AskWithLinks(HWND owner, const wchar_t* title, const std::wstring& instruction, const std::wstring& content,
                 const std::vector<std::pair<int, std::wstring>>& links, DWORD commonButtons) {
    std::vector<TASKDIALOG_BUTTON> buttons;
    for (const auto& [id, text] : links) buttons.push_back({id, text.c_str()});
    TASKDIALOGCONFIG config{};
    config.cbSize = sizeof(config);
    config.hwndParent = owner;
    config.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.dwCommonButtons = commonButtons;
    config.pszWindowTitle = title;
    config.pszMainIcon = TD_INFORMATION_ICON;
    config.pszMainInstruction = instruction.c_str();
    config.pszContent = content.c_str();
    config.pButtons = buttons.empty() ? nullptr : buttons.data();
    config.cButtons = static_cast<UINT>(buttons.size());
    int pressed = IDCANCEL;
    if (FAILED(TaskDialogIndirect(&config, &pressed, nullptr, nullptr))) return IDCANCEL;
    return pressed;
}

HWND AppWindow::UpdateDialogOwner() const {
    // Over the Settings dialog when the check was asked for from its About page.
    const HWND settings = settingsDialog_.hwnd();
    return settings && IsWindowVisible(settings) ? settings : hwnd_;
}

void AppWindow::CheckForUpdates(bool asked) {
    if (updateBusy_) {
        if (asked) ShowStatusBanner("Termi-nous is already checking for, or downloading, an update.", 4000);
        return;
    }
    updateBusy_ = true;
    if (asked) ShowStatusBanner("Checking for updates...", 4000);
    const HWND hwnd = hwnd_;
    std::thread([hwnd, asked] {
        auto* result = new UpdateResult;
        result->asked = asked;
        Guarded("Checking for updates", [&] { result->ok = update::FetchLatestRelease(result->release, result->error); },
                &result->error);
        PostResult(hwnd, kUpdateChecked, result);
    }).detach();
}

void AppWindow::OnUpdateMessage(WPARAM what, LPARAM payload) {
    if (what == kUpdateProgress) {
        if (updateBusy_) ShowStatusBanner("Downloading the update: " + std::to_string(payload) + "%", 15000);
        return;
    }
    std::unique_ptr<UpdateResult> result(reinterpret_cast<UpdateResult*>(payload));
    if (!result) return;
    updateBusy_ = false;
    if (what == kUpdateDownloaded) {
        updateCancel_.reset();
        if (!result->ok) {
            if (result->error != "Stopped.") ShowErrorBanner("The update couldn't be downloaded: " + result->error, 8000, HelpAt{"Updates"});
            return;
        }
        DismissStatusBanner();
        OfferInstall(result->release, result->file);
        return;
    }
    if (what != kUpdateChecked) return;
    if (!result->ok) {  // not recorded: the next start tries again
        if (result->asked) ShowErrorBanner("Couldn't check for updates: " + result->error, 8000, HelpAt{"Updates"});
        return;
    }
    RecordUpdateCheck();
    const std::string current = CurrentVersion();
    const update::Release& release = result->release;
    if (update::CompareVersions(release.version, current) <= 0) {
        if (result->asked) ShowStatusBanner("Termi-nous " + current + " is the newest version.", 5000);
        return;
    }
    if (!result->asked) {
        // Told of once a run, in a banner that stays a while and, as the panel may be up, a notification; a click on
        // either offers it.
        if (updateAnnounced_ == release.version) return;
        updateAnnounced_ = release.version;
        updateFound_ = release;
        const auto offer = [this] {
            if (!updateFound_.version.empty()) OfferUpdate(updateFound_);
        };
        ShowStatusBanner("Termi-nous " + release.version + " is available. Click here to update.", kUpdateBannerMs, offer);
        if (settings_.notifications)
            ShowToastNotification("Termi-nous " + release.version + " is available", "Click here to update.", offer);
        return;
    }
    OfferUpdate(release);
}

void AppWindow::RecordUpdateCheck() {
    settings_.lastUpdateCheck = update::FormatCheckTime(std::time(nullptr));
    std::string error;
    // Only the one key is written; the rest of the file, its comments too, stays as it is.
    if (!UpdateSettingsFile({{"lastUpdateCheck", Json(settings_.lastUpdateCheck)}}, &error))
        ShowErrorBanner("When updates were last looked for couldn't be saved: " + error, 6000, kHelpSettingsFile);
}

void AppWindow::OfferUpdate(const update::Release& release) {
    const bool canInstall = update::InstalledByInstaller();
    std::wstring content = L"You have " + Utf8ToWide(CurrentVersion()) + L".";
    const std::string notes = update::NotesSummary(release.notes, 1200);
    if (!notes.empty()) content += L"\n\n" + Utf8ToWide(notes);
    if (!canInstall)
        content += L"\n\nThis copy of Termi-nous wasn't put there by its installer, so it can't update itself. "
                   L"The release's page has the installer.";
    std::vector<std::pair<int, std::wstring>> links;
    if (canInstall)
        links.push_back({kButtonInstall, L"Download and install\n" + Utf8ToWide(release.assetName) + L" (" +
                                             Utf8ToWide(Megabytes(release.assetSize)) +
                                             L"), checked against the SHA-256 GitHub gives for it"});
    links.push_back({kButtonPage, L"Open the release's page on GitHub"});
    const int pressed = AskWithLinks(UpdateDialogOwner(), L"Termi-nous Update", L"Termi-nous " + Utf8ToWide(release.version) + L" is available",
                                     content, links, TDCBF_CLOSE_BUTTON);
    if (pressed == kButtonPage) {
        const std::string page = release.page.rfind("https://github.com/", 0) == 0
                                     ? release.page
                                     : std::string("https://github.com/") + update::kOwner + "/" + update::kRepo + "/releases";
        ShellExecuteW(nullptr, L"open", Utf8ToWide(page).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (pressed != kButtonInstall) return;
    // Downloaded already (and then left for later): used again if it is still the same file.
    const std::wstring file = update::DownloadFolder() + L"\\" + Utf8ToWide(release.assetName);
    std::string hash, error;
    if (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES && update::FileSha256(file, hash, error) &&
        hash == release.sha256) {
        OfferInstall(release, file);
        return;
    }
    DownloadUpdate(release);
}

void AppWindow::DownloadUpdate(const update::Release& release) {
    if (updateBusy_) return;
    updateBusy_ = true;
    updateCancel_ = std::make_shared<std::atomic<bool>>(false);
    ShowStatusBanner("Downloading Termi-nous " + release.version + "...", 15000);
    const HWND hwnd = hwnd_;
    const std::wstring file = update::DownloadFolder() + L"\\" + Utf8ToWide(release.assetName);
    std::thread([hwnd, release, file, cancel = updateCancel_] {
        auto* result = new UpdateResult;
        result->asked = true;
        result->release = release;
        result->file = file;
        int last = -1;
        Guarded("Downloading an update", [&] {
            result->ok = update::DownloadInstaller(
                release, file,
                [&](uint64_t done, uint64_t total) {
                    const int percent = total ? static_cast<int>(done * 100 / total) : 0;
                    if (percent / 5 != last / 5) {
                        last = percent;
                        PostMessageW(hwnd, WM_APP_UPDATE, kUpdateProgress, percent);
                    }
                },
                *cancel, result->error);
        }, &result->error);
        PostResult(hwnd, kUpdateDownloaded, result);
    }).detach();
}

void AppWindow::OfferInstall(const update::Release& release, const std::wstring& file) {
    std::wstring content =
        L"Termi-nous closes while the installer runs, and starts again when it has finished. Windows asks for "
        L"permission to install it.";
    content += settings_.restoreSession
                   ? L"\n\nThe open tabs are saved and come back; what runs in them now ends."
                   : L"\n\nThe open sessions end, and as \"restoreSession\" is off, they don't come back.";
    const int pressed =
        AskWithLinks(UpdateDialogOwner(), L"Termi-nous Update", L"Install Termi-nous " + Utf8ToWide(release.version) + L" now?", content,
                     {{kButtonInstall, L"Install now"}, {kButtonLater, L"Later\nCheck for Updates... installs it then"}}, 0);
    if (pressed != kButtonInstall) {
        ShowStatusBanner("The update is downloaded. Check for Updates... installs it.", 6000);
        return;
    }
    // The installer would find Termi-nous still open while it waits for them.
    if (!StopServersFirst([this, release, file] { InstallUpdate(release, file); })) InstallUpdate(release, file);
}

void AppWindow::InstallUpdate(const update::Release& release, const std::wstring& file) {
    // Checked again just before it is used, as it has sat in a folder of the user's since. It is held open from before
    // the check until the installer has ended, so that it can't be changed or replaced in between.
    std::string hash, error;
    SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
    const HANDLE held = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, &inherited, OPEN_EXISTING, 0, nullptr);
    struct Close {
        HANDLE h;
        ~Close() {
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        }
    } close{held};
    if (held == INVALID_HANDLE_VALUE) error = WideToUtf8(LastErrorMessage());
    if (held == INVALID_HANDLE_VALUE || !update::FileSha256(file, hash, error) || hash != release.sha256) {
        if (held != INVALID_HANDLE_VALUE) CloseHandle(held), close.h = INVALID_HANDLE_VALUE;
        DeleteFileW(file.c_str());
        ShowErrorBanner(error.empty() ? "The downloaded installer has changed since it was checked, so it was deleted."
                                       : "The downloaded installer couldn't be checked: " + error,
                         8000, HelpAt{"Updates"});
        return;
    }
    if (!update::StartInstaller(file, SelfPath(), held, error)) {
        ShowErrorBanner(error, 8000, HelpAt{"Updates"});
        return;
    }
    PostMessageW(hwnd_, WM_CLOSE, 0, 0);  // saves the open tabs, if they come back, and closes
}

}  // namespace tn
