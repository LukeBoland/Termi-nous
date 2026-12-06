// The SSH Keys & Known Hosts window: list, generate, import, copy and delete SSH keys, and inspect or remove
// known_hosts entries.
#pragma once

#include <string>

#include "Win32Common.h"

namespace tn {

// Shows the modal SSH Keys & Known Hosts dialog, owned by `owner`. If `sshDir` is empty, uses ~/.ssh.
void ShowSshKeysDialog(HWND owner, const std::wstring& sshDir = {});

}  // namespace tn
