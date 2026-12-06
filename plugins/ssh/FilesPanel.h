// The remote files sidebar: the files on the active SSH session's host, through SFTP, in a panel along the right of
// the terminals.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace tn::files {

// Sets it up, hidden. `wake` is called from SFTP worker threads when a job has finished; it must lead to Poll on the
// window's thread.
bool Open(std::function<void()> wake);
// Where the saved password of the host a session is named after comes from ("vault:..." or "cred:..."), empty for
// none, offered in the password box when the sidebar connects.
void SetSavedPasswordLookup(std::function<std::string(const std::string& hostName)> lookup);
// Ends its connections and takes the panel away.
void Close();

void Toggle();
// Uploads local files and folders to the folder the sidebar shows for the active SSH session, showing the sidebar
// first, and asking first as a drop on it does. False with why when there is nowhere to send them yet.
bool UploadToActive(std::vector<std::filesystem::path> items, std::string& error);
// Runs what finished SFTP jobs have left to do.
void Poll();
// Follows the active session and its folder; call it a few times a second.
void Tick();

// "1.5 KB", "23 MB" and so on.
std::string FormatSize(uint64_t bytes);

}  // namespace tn::files
