// Modal dialog to diff a Pull Request (or Git diff / file list) against a remote SSH host over SFTP and upload
// only the changed / new files.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "SshConfig.h"

namespace tn::prsync {

struct PrSyncInitial {
    std::string activeHostName;    // pre-selected SSH host if an SSH session is active
    std::string activeRemoteDir;   // pre-filled remote base directory if known
    std::string activeLocalDir;    // pre-filled local repo folder if known
};

// Opens the modal "Diff PR with SSH Host & Upload Changed Files" dialog.
void ShowPrSyncDialog(HWND owner, const std::vector<Host>& savedHosts, const std::vector<std::string>& configHosts,
                      const PrSyncInitial& initial = {});

}  // namespace tn::prsync
