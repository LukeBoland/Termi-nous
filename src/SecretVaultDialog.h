// Modal dialog for managing named secrets stored in Windows Credential Manager for profile environment injection.
#pragma once

#include "Win32Common.h"

namespace tn {

void ShowSecretVaultDialog(HWND owner);

}  // namespace tn
