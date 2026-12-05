// The VNC Hosts window, the box asking for a computer, and the box asking for a server's password.
#pragma once

#include <string>
#include <vector>

#include "VncHosts.h"
#include "Win32Common.h"

namespace tn {

// Shows the hosts, owned by `owner`; `addOne` starts by adding one. True if they were changed and kept.
bool EditVncHosts(HWND owner, std::vector<VncHost>& hosts, bool addOne);
// Asks for a computer's address ("host", "host:display" or "host::port"). False if cancelled.
bool AskVncAddress(HWND owner, std::string& address);
// Asks for the password of the VNC server at `address`; `retry` says the last one was refused. `remember` comes back
// as whether to keep it in Windows Credential Manager. False if cancelled.
bool AskVncPassword(HWND owner, const std::string& address, bool retry, std::string& password, bool& remember);

}  // namespace tn
