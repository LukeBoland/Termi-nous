// The AI Agents tab's windows for agents you add yourself: one to add or change an agent (its name, program and
// options), and "Your Agents" to see, change and remove them.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "Agents.h"
#include "Win32Common.h"

namespace tn::agents {

// What an agent would run, or why its program can't be found, as shown under its boxes.
using AgentPreview = std::function<std::string(const CustomAgent&)>;

// The window to add an agent (`a.id` empty) or change one, over `owner`. `others` are the rest of your agents. True if
// OK was chosen, `a` then checked and tidied (CheckCustomAgent); a new one is given no id here.
bool EditCustomAgent(HWND owner, CustomAgent& a, const std::vector<CustomAgent>& others, const AgentPreview& preview);

// "Your Agents" over `owner`: add, change and remove. True if OK was chosen, `agents` then as left, new ones with ids.
bool ManageCustomAgents(HWND owner, std::vector<CustomAgent>& agents, const AgentPreview& preview);

}  // namespace tn::agents
