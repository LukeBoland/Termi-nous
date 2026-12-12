// Web Consoles dialogs: the list of saved pages and the box that asks for an address to open once.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "WcCore.h"

namespace tn::wc {

// The list of saved pages, with Add, Edit and Remove. With `addOne`, the editor for a new page opens straight away.
// False if cancelled.
bool EditWebConsoles(HWND owner, std::vector<WebConsole>& pages, bool addOne);

// Asks for an address to open once without saving it.
bool AskWebConsoleUrl(HWND owner, std::string& url);

}  // namespace tn::wc
