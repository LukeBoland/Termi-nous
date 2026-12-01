// Elevated (Run as administrator) command prompts inside a non-elevated Termi-nous.
//
// A process can't raise its own rights, so Termi-nous starts a second, windowless copy of itself elevated, which hosts
// the shell and relays its input and output over a pair of named pipes. That copy is deliberately limited: it only ever
// runs the system's cmd.exe, and the pipe carries keystrokes and sizes, never what to run.
#pragma once

#ifdef _WIN32

#include <functional>
#include <memory>
#include <string>

#include "Session.h"

namespace tn {

bool IsProcessElevated();

// A session in an elevated helper, or directly in this process if it is already elevated. `owner` is the window the
// consent prompt belongs to.
std::unique_ptr<ISession> CreateElevatedSession(HWND owner, std::function<void(const char*, size_t)> onData,
                                                std::function<void(int)> onExit);

// Runs the helper: "--elevated-host <pipe name> <parent process id>".
int RunElevatedHost(const std::wstring& pipeName, unsigned long parentId);

}  // namespace tn

#endif  // _WIN32
