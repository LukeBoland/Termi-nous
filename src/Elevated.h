// Elevated (Run as administrator) shells inside a non-elevated Termi-nous.
//
// A process can't raise its own rights, so Termi-nous starts a second, windowless copy of itself elevated, which hosts
// the shell and relays its input and output over a pair of named pipes. That copy is deliberately limited: it only ever
// runs one of the shells in ElevatedShell, from where Windows or its installer put it, and the pipe carries keystrokes
// and sizes, never what to run.
#pragma once

#ifdef _WIN32

#include <functional>
#include <memory>
#include <string>

#include "Session.h"

namespace tn {

bool IsProcessElevated();

// The current user's security identifier as text ("S-1-5-..."), or empty.
std::wstring CurrentUserSid();
// Security for a pipe: full access for the current user alone, or for administrators too (who may be another account,
// if this user is not one). The caller frees `descriptor` with LocalFree.
bool MakePipeSecurity(SECURITY_ATTRIBUTES& sa, PSECURITY_DESCRIPTOR& descriptor, bool administrators);

// A session in an elevated helper, or directly in this process if it is already elevated. `owner` is the window the
// consent prompt belongs to.
std::unique_ptr<ISession> CreateElevatedSession(ElevatedShell shell, const std::string& target, HWND owner,
                                                std::function<void(const char*, size_t)> onData,
                                                std::function<void(int)> onExit);

// Whether the shell is installed where it would be run from. `target` names PwshOther's PowerShell.
bool IsElevatedShellAvailable(ElevatedShell shell, const std::string& target = {});

// Runs the helper: "--elevated-host <shell> <pipe name> <parent process id> [<target>]".
int RunElevatedHost(const std::wstring& shellName, const std::wstring& pipeName, unsigned long parentId,
                    const std::wstring& target);

}  // namespace tn

#endif  // _WIN32
