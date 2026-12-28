// The private named pipe between Termi-nous and the command AI agents run (AgentClient.cpp): a request and its answer
// per connection, each a 32-bit length and that many bytes of JSON (AgentAccess.h).
//
// A pipe, not a network port: only programs of the same Windows user can open it (by its access list), never another
// computer, and each end can tell which program is at the other.
#pragma once

#ifdef _WIN32

#include <functional>
#include <memory>
#include <string>

namespace tn::agent {

// The pipe's name for this user in this Windows session. Empty if Windows won't say who the user is.
std::wstring PipeName();

class PipeServer {
public:
    static constexpr int kAtOnce = 4;  // connections

    // `answer` makes the answer to a request, on one of the server's threads, and may take its time; `connected` says
    // whether the program that asked is still there.
    using Answer = std::function<std::string(const std::string& request, const std::function<bool()>& connected)>;
    explicit PipeServer(Answer answer);
    ~PipeServer();  // Stop
    PipeServer(const PipeServer&) = delete;
    PipeServer& operator=(const PipeServer&) = delete;

    bool Start(const std::wstring& name, std::string& error);
    // Closes every connection and waits for the threads: `answer` must return soon once Stopping.
    void Stop();
    bool Stopping() const;
    // Waits, at most this long; false once it is stopping.
    bool Pause(unsigned long milliseconds) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

// Sends a request to the server and gives its answer. False with why. `program`, if given, is what the server must be:
// the full path of its program.
bool PipeCall(const std::wstring& name, const std::wstring& program, const std::string& request, std::string& answer, std::string& error);

}  // namespace tn::agent

#endif  // _WIN32
