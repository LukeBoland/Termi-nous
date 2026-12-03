// The Serial Ports window, where configurations are added, changed and removed.
#pragma once

#include <vector>

#include "SerialConfig.h"
#include "Win32Common.h"

namespace tn {

// Shows the configurations, owned by `owner`; `addOne` starts by adding one. True if they were changed and kept.
bool EditSerialPresets(HWND owner, std::vector<SerialPreset>& presets, bool addOne);

}  // namespace tn
