// The RCON Servers list dialog, server editor dialog, quick-connect dialog, and password prompt.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "RconCore.h"

namespace tn::rcon {

// Opens the modal RCON Servers list dialog. If `addOne` is true, immediately opens the Add Server editor.
// Returns true if the user confirmed with OK (updating `servers`).
bool EditRconServers(HWND owner, std::vector<RconServer>& servers, bool addOne);

// Prompts for an ad-hoc host[:port] (defaults to 25575).
bool AskRconAddress(HWND owner, std::string& host, int& port);

// Prompts for the RCON password (masked) when no saved password reference is configured.
bool AskRconPassword(HWND owner, const std::string& label, std::string& password);

}  // namespace tn::rcon
