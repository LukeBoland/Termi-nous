// The Port Services window: the list of what is usually on each port, and the box for editing an entry. And the window
// that asks which plugin to open new ports with.
#pragma once

#include <windows.h>

#include <vector>

#include "Scan.h"

namespace tn::scan {

// False if cancelled, with `services` as it was.
bool EditServices(HWND owner, std::vector<Service>& services);
// Which plugin each port is for, empty for those not to add. False if cancelled, with `ports` as it was.
bool ChoosePlugins(HWND owner, std::vector<NewPort>& ports, const std::vector<Service>& services);

}  // namespace tn::scan
