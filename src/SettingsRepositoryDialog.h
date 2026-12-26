// Modal dialogs that upload the settings files to a git repository, and restore them from it.
#pragma once

#include "Win32Common.h"

#include <functional>
#include <string>
#include <vector>

namespace tn {

void ShowSettingsUploadDialog(HWND owner);
// `restored` is told which files were replaced, as soon as they are.
void ShowSettingsRestoreDialog(HWND owner, const std::function<void(const std::vector<std::string>&)>& restored);

}  // namespace tn
