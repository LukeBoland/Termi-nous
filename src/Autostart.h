// Starting Termi-nous when the user signs in to Windows: a value under HKCU's Run key, the same one that Task
// Manager's Startup apps page lists and can turn off. Windows' record is the setting, not settings.json, so that a
// change made in Task Manager or the Settings app shows here too.
#pragma once

#include <string>

namespace tn {

// The command line given to Termi-nous when Windows starts it at sign-in; it then waits in the notification area
// rather than showing the terminal.
constexpr const wchar_t* kAtLoginArg = L"--at-login";

// Whether Windows starts it at sign-in: the Run value is there and Task Manager hasn't turned it off.
// `name` is the value's name, which tests change so as not to touch the real one.
bool StartsAtLogin(const wchar_t* name = L"Termi-nous");

// Turns starting at sign-in on (this program's path, quoted, with kAtLoginArg; turned on in Task Manager too if it
// was turned off there) or off. False, with the reason, if the registry refused.
bool SetStartAtLogin(bool on, std::string* error = nullptr, const wchar_t* name = L"Termi-nous");

// The command line the Run value should hold for this copy of the program.
std::wstring StartAtLoginCommand();

// If it is set to start at sign-in but the program the value names is gone (moved, or its folder renamed), points
// the value at this copy. Another copy that still exists is left alone.
void RefreshStartAtLogin(const wchar_t* name = L"Termi-nous");

}  // namespace tn
