// The SSH Hosts and Tunnels window, where saved hosts and tunnels are added, changed and removed.
#pragma once

#include "SshConfig.h"
#include "Win32Common.h"

namespace tn {

enum class SshDialogStart { List, AddHost, AddTunnel };

// Shows the hosts and tunnels, owned by `owner`. True if they were changed and kept.
bool EditSshSettings(HWND owner, SshSettings& settings, SshDialogStart start);

}  // namespace tn
