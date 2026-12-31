// The AI Agents tab's "Command Lines" window: what each entry runs, and the flags of an agent (shared by its copies in
// Windows and WSL) or of one model.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "Win32Common.h"

namespace tn::agents {

struct CommandLineEntry {
    std::string profileId, name;
    std::string group, groupName;  // whose flags it takes (its own profileId if nobody else's), and that as shown
    std::string head, tail;        // its command line either side of the flags
};

// Shows the window over `owner`, the flags (by group) changed in place. True if OK was chosen; otherwise they are as
// they were.
bool EditCommandLines(HWND owner, const std::vector<CommandLineEntry>& entries, std::map<std::string, std::string>& flags);

}  // namespace tn::agents
