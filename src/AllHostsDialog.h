// Every host with all that is known about it, in one window: see HostLookup.h for how they are kept.
#pragma once

#include "Win32Common.h"

namespace tn {

class PluginManager;

void ShowAllHostsDialog(HWND owner, PluginManager& plugins);

}  // namespace tn
