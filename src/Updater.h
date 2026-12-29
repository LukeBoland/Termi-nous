// Updates from the project's GitHub releases: whether a newer version is out, its installer downloaded and checked
// against the SHA-256 GitHub gives for it, and the installer run once Termi-nous has closed, Termi-nous starting
// again afterwards.
#pragma once

#include <atomic>
#include <cstdint>
#include <ctime>
#include <functional>
#include <string>
#include <vector>

namespace tn::update {

// Where releases are looked for.
inline constexpr char kOwner[] = "LukeBoland";
inline constexpr char kRepo[] = "Termi-nous";
// The installer's upgrade code: CPACK_WIX_UPGRADE_GUID in CMakeLists.txt.
inline constexpr wchar_t kUpgradeCode[] = L"{B4CD6EAE-257D-41B4-B0F8-8095A7EB00E8}";
// Larger installers are refused.
inline constexpr uint64_t kMaxInstallerBytes = 256ull * 1024 * 1024;

// A version such as "0.1.4", "v0.1.4", "0.1.4-beta" or "0.1.4 beta" (TERMINOUS_VERSION's form): its numbers, and
// what follows them (a prerelease). False when it doesn't start with a number.
bool ParseVersion(const std::string& text, std::vector<int>& numbers, std::string& prerelease);
// Below zero when a is older than b, zero when the same, above zero when newer. A prerelease is older than its
// release; one that can't be read is older than any that can.
int CompareVersions(const std::string& a, const std::string& b);

struct Release {
    std::string tag;          // "v0.1.4"
    std::string version;      // "0.1.4"
    std::string name;         // "Termi-nous v0.1.4"
    std::string notes;        // Markdown
    std::string page;         // the release's page on GitHub
    std::string assetName;    // "Termi-nous-0.1.4-win64.msi"
    std::string assetUrl;     // its download, on github.com
    std::string sha256;       // lowercase hex
    uint64_t assetSize = 0;
};

// The newest release, from GitHub's answer to /repos/{owner}/{repo}/releases/latest. Its Windows installer is the
// asset named Termi-nous-*-win64.msi; its SHA-256 is the asset's digest, or else the one given in the notes. False,
// with why, when there is no such installer or no SHA-256 for it.
bool ParseLatestRelease(const std::string& json, Release& out, std::string& error);
// Only downloads from this project's releases on github.com, over HTTPS.
bool TrustedDownloadUrl(const std::string& url);
// The notes as plain lines for a dialog: headings and emphasis dropped, at most maxChars.
std::string NotesSummary(const std::string& markdown, size_t maxChars);
// Whether text is 64 hex digits.
bool IsSha256Hex(const std::string& text);

// The automatic check, at start and while running, at most once a day. When the last one was made is kept in settings.json as
// "lastUpdateCheck", in UTC: "2026-12-12T22:30:00Z".
inline constexpr long long kCheckIntervalSeconds = 24 * 60 * 60;
std::string FormatCheckTime(std::time_t when);
bool ParseCheckTime(const std::string& text, std::time_t& when);
// Whether a check is due at `now`: none made yet, the last a day or more ago, or one that can't be read or is more
// than a day ahead (the clock was set back).
bool CheckDue(const std::string& lastCheck, std::time_t now);

// --- Windows only

// Where the newest release is asked for: GitHub's API for this project, fixed in the program. Only the unit tests point
// it elsewhere (SetReleaseCheckUrlForTests, empty for GitHub's again), to test the check's failures.
std::string ReleaseCheckUrl();
void SetReleaseCheckUrlForTests(const std::string& url);
// Asks GitHub for the newest release (no prereleases or drafts).
bool FetchLatestRelease(Release& out, std::string& error);
// Downloads the installer to `path`, telling `progress` (done, total) as it goes; false from it, or `cancel` set,
// stops. The file is removed unless its size and SHA-256 are the release's.
bool DownloadInstaller(const Release& release, const std::wstring& path,
                       const std::function<void(uint64_t, uint64_t)>& progress, const std::atomic<bool>& cancel,
                       std::string& error);
bool FileSha256(const std::wstring& path, std::string& hexLower, std::string& error);
// Where installers are downloaded to: a folder of its own under %TEMP%, created when needed.
std::wstring DownloadFolder();
// Whether the running program is the one the installer put there, so that an installer can replace it. Portable
// copies and builds aren't.
bool InstalledByInstaller();
// Runs the installer (Windows asks for permission; it shows only its progress), and when it has finished, whether it
// installed or not, starts `relaunch`. The caller then closes Termi-nous at once, so that its files are free to be
// replaced; the installer's log is kept next to it, as <msi>.log.
// `held` is an open, inheritable handle to the file: the process that waits for the installer keeps it open.
bool StartInstaller(const std::wstring& msi, const std::wstring& relaunch, void* held, std::string& error);

}  // namespace tn::update
