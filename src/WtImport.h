// Importing from Windows Terminal's settings.json: its profiles that run a command line of their own, with their
// folder, font, colour scheme and tab colour, and its colour schemes. Profiles Windows Terminal makes itself (WSL
// distributions, Azure Cloud Shell, Visual Studio's prompts: those with a "source") have no command line to bring
// over; Termi-nous finds WSL, Git Bash and PowerShell itself.
#pragma once

#include <string>
#include <vector>

#include "Config.h"
#include "Json.h"

namespace tn {

struct WtImport {
    Json profiles = Json::MakeArray();  // new ones, in Termi-nous's form for settings.json
    Json schemes = Json::MakeArray();
    std::vector<std::string> alreadyThere;  // names of profiles and schemes Termi-nous has already
    std::vector<std::string> generated;     // profiles Windows Terminal makes itself, left out
};

// What to add from Windows Terminal's settings (`wt`), leaving out what `profiles` and `schemes` have by name or
// (for profiles) by command line.
WtImport ImportWindowsTerminal(const Json& wt, const std::vector<Profile>& profiles,
                               const std::vector<ColorScheme>& schemes);

// Where Windows Terminal keeps its settings: the Store's stable and preview versions, and an unpackaged one. Only those
// that are there.
std::vector<std::wstring> WindowsTerminalSettingsPaths();

}  // namespace tn
