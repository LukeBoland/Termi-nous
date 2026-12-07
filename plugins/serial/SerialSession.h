// A session on a serial port: its line settings, flow control, sending delays, local echo and what Enter sends.
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

#include "SerialConfig.h"
#include "PacedWriter.h"
#include "Win32Common.h"

namespace tn {

class SerialSession {
public:
    SerialSession(const SerialSettings& settings, std::function<void(const char*, size_t)> onData,
                  std::function<void(int)> onExit)
        : cfg_(settings), onData_(std::move(onData)), onExit_(std::move(onExit)) {}
    ~SerialSession() { Close(); }

    bool Open(std::string& error);
    void Write(const std::string& typed);  // turns Enter into the line end the settings ask for
    void WriteRaw(const std::string& bytes);  // as they are, without echo: for file transfers
    // Stops it; onExit is not called once this returns.
    void Close();
    bool alive() const { return alive_; }

private:
    void ReaderLoop();

    SerialSettings cfg_;
    std::function<void(const char*, size_t)> onData_;
    std::function<void(int)> onExit_;
    HANDLE comm_ = INVALID_HANDLE_VALUE;
    PacedWriter writer_;
    std::thread reader_;
    std::atomic<bool> alive_{false};
    std::atomic<bool> closing_{false};
    std::atomic<bool> reading_{false};  // the reader thread hasn't finished
};

}  // namespace tn
