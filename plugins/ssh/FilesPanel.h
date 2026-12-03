// The remote files sidebar: the files on the active SSH session's host, through SFTP, in a panel along the right of
// the terminals.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace tn::files {

// Sets it up, hidden. `wake` is called from SFTP worker threads when a job has finished; it must lead to Poll on the
// window's thread.
bool Open(std::function<void()> wake);
// Ends its connections and takes the panel away.
void Close();

void Toggle();
// Runs what finished SFTP jobs have left to do.
void Poll();
// Follows the active session and its folder; call it a few times a second.
void Tick();

// "1.5 KB", "23 MB" and so on.
std::string FormatSize(uint64_t bytes);

}  // namespace tn::files
