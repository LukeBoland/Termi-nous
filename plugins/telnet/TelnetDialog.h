// The Telnet Hosts window, where hosts are added, changed and removed.
#pragma once

#include <vector>

#include "TelnetHosts.h"
#include "Win32Common.h"

namespace tn {

// Shows the hosts, owned by `owner`; `addOne` starts by adding one. True if they were changed and kept.
bool EditTelnetHosts(HWND owner, std::vector<TelnetHost>& hosts, bool addOne);

}  // namespace tn
