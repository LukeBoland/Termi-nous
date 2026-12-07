// Reads a password manager's entry for ssh's askpass program, which is Termi-nous run again without plugins: the box
// there asks this window, in the Termi-nous that started ssh, when the user chooses to fill from the host's saved
// password (see kAskPassRequest in SecretVault.h).
//
// Each reference handed to an askpass gets a random token, and the broker answers only a request with a token it gave
// for that very reference, from a window of a process running this same Termi-nous.exe.
#pragma once

#include <string>

namespace tn::askpass {

// The broker's window, on the window's thread. False if it couldn't be made.
bool OpenBroker();
void CloseBroker();
// "<window>:<token>" for TERMINOUS_ASKPASS_BROKER, for a password manager's reference; empty if there is no broker or
// it isn't one. Any thread.
std::wstring Grant(const std::string& ref);

}  // namespace tn::askpass
