// The AI Agents tab's "Command Lines" window: flags of your own for each kind of entry (an agent, Ollama's models,
// llama.cpp's chats and servers), extra flags for any one entry, and a whole command line of its own for any one entry.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "Win32Common.h"

namespace tn::agents {

struct CommandLineEntry {
    std::string profileId, name;
    std::string group, groupName;  // whose flags it takes, and that as shown
    std::string head, tail;        // its command line either side of the flags
};

// Shows the window over `owner`, the group flags (by group), per-entry flags (by profile id) and command lines (by
// profile id) changed in place. True if OK was chosen; otherwise they are as they were.
bool EditCommandLines(HWND owner, const std::vector<CommandLineEntry>& entries, std::map<std::string, std::string>& flags,
                      std::map<std::string, std::string>& entryFlags, std::map<std::string, std::string>& lines);

}  // namespace tn::agents
