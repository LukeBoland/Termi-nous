// The one window for credentials: choosing, adding, editing and deleting what the Secret Vault, Windows Credential Manager
// and, as far as their tools allow, password managers have. Passwords are never shown.
#pragma once

#include <functional>
#include <string>

#include "Win32Common.h"

namespace tn {

class PluginManager;

// `settingsChanged` is called after a new name was put into settings.json wherever the old one was.
void ShowCredentialsDialog(HWND owner, const PluginManager& plugins, const std::function<void()>& settingsChanged);

// The same window, to choose one from: true with its reference. `plugins` is null in the askpass box, which has none.
bool ChooseCredential(HWND owner, const PluginManager* plugins, std::string& ref);

}  // namespace tn
