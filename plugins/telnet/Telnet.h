// Telnet: the protocol (RFC 854 and the options terminals need), and sessions that speak it over TCP.
#pragma once

#include <functional>
#include <memory>
#include <string>

namespace tn {

// Separates terminal data from telnet commands, and answers the other side's option requests.
class TelnetCodec {
public:
    TelnetCodec(int cols, int rows) : cols_(cols), rows_(rows) {}

    // Returns the terminal data in what was received, and appends anything to send back to `reply`.
    std::string Receive(const char* data, size_t size, std::string& reply);

    // Prepares typed input for sending.
    std::string Encode(const std::string& input) const;

    // Returns the message that tells the other side the new size, if it wants to know.
    std::string Resize(int cols, int rows);

    // Whether the other side shows what is typed. If not, it has to be shown here.
    bool remoteEcho() const { return remoteEcho_; }

private:
    enum class State { Data, Command, Option, Sub, SubCommand };

    void OnOption(unsigned char verb, unsigned char option, std::string& reply);
    void OnSub(std::string& reply);
    std::string SizeMessage() const;

    State state_ = State::Data;
    unsigned char verb_ = 0;
    std::string sub_;
    bool afterCr_ = false;
    bool remoteEcho_ = false, remoteSga_ = false;                      // options the other side has turned on
    bool localSga_ = false, localType_ = false, localSize_ = false;   // options turned on here
    int cols_, rows_;
};

#ifdef _WIN32
struct TelnetConnection;

// A connection to a telnet server, made and run on a thread of its own. `onData` and `onExit` are called on that
// thread; neither is called once Close has returned. The thread holds a reference to the module it runs in, so a
// plugin DLL stays loaded until a connection that was still looking up its host name has finished.
class TelnetClient {
public:
    TelnetClient(const std::string& host, int port, std::function<void(const char*, size_t)> onData,
                 std::function<void(int)> onExit);
    ~TelnetClient();
    TelnetClient(const TelnetClient&) = delete;
    TelnetClient& operator=(const TelnetClient&) = delete;

    bool Start(int cols, int rows);
    void Write(const std::string& data);
    void WriteRaw(const std::string& bytes);
    // Where the client's own messages ("Connecting to...", "Connection closed") and its local echo go, rather than
    // with what the other side sends.
    void SetNoticeHandler(std::function<void(const char*, size_t)> onNotice);  // bytes as they are (IAC doubled, CR as CR NUL), without echo
    void Resize(int cols, int rows);
    void Close();
    bool alive() const;
    int exitCode() const;

private:
    std::shared_ptr<TelnetConnection> c_;
};
#endif

}  // namespace tn
