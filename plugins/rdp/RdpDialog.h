// The Remote Desktop Hosts window, and the box asking which computer to connect to.
#pragma once

#include <string>
#include <vector>

#include "RdpHosts.h"
#include "Win32Common.h"

namespace tn {

// Shows the hosts, owned by `owner`; `addOne` starts by adding one. True if they were changed and kept.
bool EditRdpHosts(HWND owner, std::vector<RdpHost>& hosts, bool addOne);
// Asks for a computer's address ("host" or "host:port"). False if cancelled.
bool AskRdpAddress(HWND owner, std::string& address);

}  // namespace tn
