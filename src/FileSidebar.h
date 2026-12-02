// The remote files sidebar's state for one SSH host. AppWindow's sidebar code is in FileSidebar.cpp.
#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "Sftp.h"

namespace tn {

struct RemoteBrowser {
    std::string host;  // as shown
    std::string commandLine;  // the ssh command that runs SFTP
    std::unique_ptr<SftpConnection> connection;
    std::string folder;  // shown; empty until the first listing
    std::vector<SftpEntry> entries;
    std::string message;  // what happened last, or what went wrong
    bool error = false;
    bool listing = false;
    std::string followed;  // the terminal's folder, when it was last followed
    int selected = -1;     // a row of the list, which starts with ".." unless the folder is "/"
    int firstRow = 0;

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

// "1.5 KB", "23 MB" and so on.
std::string FormatSize(uint64_t bytes);

}  // namespace tn
