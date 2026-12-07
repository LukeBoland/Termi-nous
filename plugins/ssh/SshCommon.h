// What the SSH plugin and the files sidebar share: reading ssh's log, and letting ssh ask for passwords through
// Termi-nous when it has no terminal.
#pragma once

#include <string>

namespace tn {

// What a line of `ssh -v` output means for a tunnel.
struct SshLogLine {
    enum Kind {
        Ignore,
        Authenticated,  // logged in
        Forwarding,     // the forward is listening
        Error,          // a reason it stopped, worth trying again
        Fatal,          // a reason it stopped that trying again won't fix
    };
    Kind kind = Ignore;
    std::string message;  // for errors, as shown to the user
};
SshLogLine ClassifySshLine(const std::string& line);

#ifdef _WIN32

// ssh without a terminal asks its questions (a password, a passphrase, whether to trust a new host key) through
// another program, named in SSH_ASKPASS. Termi-nous is that program when started with TERMINOUS_ASKPASS set. Until
// SetAskPassProgram is called, nothing is set up and ssh can't ask.
void SetAskPassProgram(const std::wstring& path);
// What gives an askpass program a way to read a password manager's entry (TERMINOUS_ASKPASS_BROKER): the broker's
// "<window>:<token>" for a reference, or empty. Null for none.
void SetAskPassBroker(std::wstring (*grant)(const std::string& ref));
// The environment for such an ssh: this process's own, plus what makes ssh ask through the askpass program, whose
// window is titled after `purpose`. Empty to inherit the environment unchanged.
// `savedPassword` names the host's saved password ("vault:...", "cred:..." or a password manager's), offered in the
// box; empty for none.
std::wstring AskPassEnvironment(const std::string& purpose, const std::string& savedPassword = {});

#endif  // _WIN32

}  // namespace tn
