// Uploads settings.json and Termi-nous' other settings files to a git repository, with the git that is installed, when
// the user asks for it. Sign-in is git's own business: nothing here asks for, keeps or passes on a password.
//
// The files go into a bare clone, made afresh each time, as objects: nothing of the repository is ever checked out, so
// that its links, hooks, filters and submodules have nothing to act on.
#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "Json.h"

namespace tn {

// "settingsRepository" in settings.json.
struct SettingsRepository {
    std::string address;
    std::string branch;              // empty: the repository's default
    std::string folder;              // inside the repository, with "/" between names; empty: its top
    std::vector<std::string> files;  // of SettingsUploadFiles()
};
SettingsRepository SettingsRepositoryFromJson(const Json& value);
Json SettingsRepositoryToJson(const SettingsRepository& repository);

struct SettingsUploadFile {
    const char* name;
    const char* what;
    bool chosen;  // unless settings.json says otherwise
};
// The files that can be uploaded: no logs, backups, temporary files or browser data.
const std::vector<SettingsUploadFile>& SettingsUploadFiles();

// Why it can't be used, or nothing if it can.
std::string RepositoryAddressProblem(const std::string& address);
std::string RepositoryBranchProblem(const std::string& branch);  // empty is fine
std::string RepositoryFolderProblem(const std::string& folder);  // so is this

// Where in a settings file (JSON with comments) something looks like a secret, such as
// "profiles[2].environment.API_KEY (line 41)", and never what it is. References (vault:, cred:, ...) are fine.
std::vector<std::string> FindSecretSettings(const std::string& text);

// What git said, fit to be shown and logged: no credentials or control characters, and not too long.
std::string RedactGitOutput(const std::string& text);

#ifdef _WIN32
// git.exe in one of the folders of `path` (as PATH is written), leaving out relative ones and the current folder.
std::wstring GitOnPath(const std::wstring& path, const std::wstring& currentFolder);
// The full path of the installed git.exe, or nothing.
std::wstring FindGit();
// One argument of a command line, as programs read it back.
std::wstring QuoteForCommandLine(const std::wstring& argument);

// One upload: Prepare, a question to the user, then Upload. For any one thread; `cancel` may be set from another.
class SettingsGit {
public:
    // `work`: a folder of its own, deleted before and after. `step` is told what is being done, in words that stay valid.
    SettingsGit(std::wstring git, std::wstring work, const std::atomic<bool>& cancel,
                   std::function<void(const char*)> step, std::chrono::milliseconds limit = std::chrono::minutes(5));
    ~SettingsGit();
    SettingsGit(const SettingsGit&) = delete;
    SettingsGit& operator=(const SettingsGit&) = delete;

    // Reads the files from `folder`, looks for secrets in them, and asks the repository for its branch.
    bool Prepare(const SettingsRepository& to, const std::wstring& folder, std::string& error);
    const std::string& branch() const { return to_.branch; }  // the one it goes to, after Prepare
    std::vector<std::string> Paths() const;                    // the files, as named in the repository

    // Commits and pushes what Prepare read. `changed` is false if the repository has the same files already.
    bool Upload(bool& changed, std::string& error);

private:
    struct Remote {
        std::string defaultBranch, tip;  // tip: the commit of to_.branch, if it is there
        bool empty = true;
    };
    bool Git(const std::vector<std::string>& arguments, const std::string& input, std::string& output, std::string& error);
    bool Look(Remote& remote, std::string& error);
    bool Clone(bool withBranch, std::string& error);
    bool PutFiles(const std::string& tree, size_t depth, std::string& newTree, std::string& error);

    std::wstring git_, work_;
    const std::atomic<bool>& cancel_;
    std::function<void(const char*)> step_;
    std::chrono::milliseconds limit_;
    std::chrono::steady_clock::time_point deadline_;
    SettingsRepository to_;
    std::vector<std::pair<std::string, std::string>> files_;  // name, and the bytes that were checked
    std::vector<std::string> blobs_;                          // their ids in the clone
};
#endif

}  // namespace tn
