// SSH tunnels: background ssh processes that keep port forwards open, reconnecting when they drop.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Config.h"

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

enum class TunnelState { Stopped, Connecting, Open, Retrying, Failed };
const char* TunnelStateName(TunnelState state);  // as shown in the menu

// How long to wait before the next attempt, after `failures` attempts in a row have failed.
unsigned RetryDelayMs(int failures);

#ifdef _WIN32

// ssh without a terminal asks its questions (a password, a passphrase, whether to trust a new host key) through
// another program, named in SSH_ASKPASS. Termi-nous is that program when started with TERMINOUS_ASKPASS set. Until
// SetAskPassProgram is called, nothing is set up and ssh can't ask.
void SetAskPassProgram(const std::wstring& path);
// The environment for such an ssh: this process's own, plus what makes ssh ask through the askpass program, whose
// window is titled after `purpose`. Empty to inherit the environment unchanged.
std::wstring AskPassEnvironment(const std::string& purpose);

class TunnelManager {
public:
    // `wake` is called, from any thread, when Poll has something to do.
    explicit TunnelManager(std::function<void()> wake);
    ~TunnelManager();
    TunnelManager(const TunnelManager&) = delete;
    TunnelManager& operator=(const TunnelManager&) = delete;

    // Takes a new list. Tunnels that are unchanged keep running; others are stopped. New and changed tunnels that
    // start automatically are started.
    void Configure(const std::vector<Tunnel>& tunnels, const std::vector<Host>& hosts);

    size_t size() const { return entries_.size(); }
    const Tunnel& tunnel(size_t i) const { return entries_[i]->tunnel; }
    TunnelState state(size_t i) const { return entries_[i]->state; }
    const std::string& message(size_t i) const { return entries_[i]->message; }
    bool running(size_t i) const { return entries_[i]->state != TunnelState::Stopped && entries_[i]->state != TunnelState::Failed; }

    void Start(size_t i);
    void Stop(size_t i);
    void StopAll();

    // Reads what the ssh processes said, notices those that ended, and retries those whose time has come. Returns
    // news for the user, such as a tunnel opening or dropping.
    std::vector<std::string> Poll();

private:
    struct Channel;
    struct Entry {
        Tunnel tunnel;
        Host host;
        TunnelState state = TunnelState::Stopped;
        std::string message;      // why it isn't open
        std::string lastError;    // from this attempt
        bool fatal = false;
        bool wasOpen = false;     // this attempt got as far as opening
        int failures = 0;         // attempts in a row that failed
        uint64_t retryAt = 0;
        uint64_t authenticatedAt = 0;
        void* process = nullptr;  // HANDLEs
        void* job = nullptr;
        std::shared_ptr<Channel> channel;
    };

    bool Launch(Entry& e);
    void Kill(Entry& e);

    std::function<void()> wake_;
    std::vector<std::unique_ptr<Entry>> entries_;
};

#endif  // _WIN32

}  // namespace tn
