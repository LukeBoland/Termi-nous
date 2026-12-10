// The Cloud & VMs Settings dialog: saved/marked Cloud & VM hosts (with profile, region, production warning and
// timezone) and multi-profile/region discovery scopes.
#pragma once

#include <vector>

#include "CloudDiscovery.h"
#include "Win32Common.h"

namespace tn::cloud {

// Shows the modal Cloud & VMs Settings dialog. Returns true if the user clicked OK (updating `settings`).
bool ShowCloudSettingsDialog(HWND owner, CloudSettings& settings, const std::vector<CloudTarget>& discovered);

}  // namespace tn::cloud
