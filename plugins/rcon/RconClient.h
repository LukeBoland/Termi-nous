// Interactive Winsock2 Source RCON client session: connects, authenticates, echoes commands with line editing and
// history, sends SERVERDATA_EXECCOMMAND packets, and streams responses into the terminal pane.
#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "RconCore.h"

namespace tn::rcon {

class RconClient {
public:
    using OnOutput = std::function<void(const char*, size_t)>;
    using OnExit = std::function<void(int)>;

    RconClient(RconServer server, std::string password, OnOutput onOutput, OnExit onExit);
    ~RconClient();

    void Start();
    void Write(const char* data, size_t size);
    void Close();

private:
    void Run();
    void EmitError(const std::string& text);  // in red, and in the error log
    void Emit(const std::string& text);
    void EmitPrompt();
    void SendCommand(const std::string& cmd);
    bool SendRaw(const std::string& bytes);
    void CloseSocket();  // on the session's own thread, which reads from it
    void Disconnect();   // from any thread: ends the connection, and the session's thread then closes the socket

    RconServer server_;
    std::string password_;
    OnOutput onOutput_;
    OnExit onExit_;

    std::atomic<bool> stopping_{false};
    std::atomic<bool> authed_{false};
    std::atomic<int32_t> nextId_{2};
    std::mutex sendLock_;
    uintptr_t sock_ = static_cast<uintptr_t>(~0ULL);  // INVALID_SOCKET

    // Interactive terminal line editing & history.
    std::mutex lineLock_;
    std::string line_;
    std::vector<std::string> history_;
    int historyPos_ = -1;
    std::string escBuf_;

    std::thread thread_;
};

}  // namespace tn::rcon
