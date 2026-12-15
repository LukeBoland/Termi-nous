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
// A secret of the plugin's own, such as a new key's passphrase, for an askpass to read without the secret going on a
// command line or in an environment (where other programs could read it): `ref` ("once:" and random hex) for
// TERMINOUS_ASKPASS_SECRET and `broker` for TERMINOUS_ASKPASS_BROKER. False if there is no broker. Revoke wipes it.
bool GrantSecret(const std::string& secret, std::string& ref, std::wstring& broker);
void Revoke(const std::string& ref);

}  // namespace tn::askpass
