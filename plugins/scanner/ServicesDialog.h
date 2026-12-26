// The Port Services window: the list of what is usually on each port, and the box for editing an entry.
#pragma once

#include <windows.h>

#include <vector>

#include "Scan.h"

namespace tn::scan {

// False if cancelled, with `services` as it was.
bool EditServices(HWND owner, std::vector<Service>& services);

}  // namespace tn::scan
