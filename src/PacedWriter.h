// Sends text on a thread of its own, optionally pausing after each character and line.
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace tn {

// Sends text through `sink` on its own thread, optionally pausing after each character and line, so that slow
// sending doesn't hold up the caller. Pending text is dropped when it stops.
class PacedWriter {
public:
    using Sink = std::function<bool(const char*, size_t)>;  // false stops sending
    ~PacedWriter() { Stop(); }

    void Start(Sink sink, int charDelayMs, int lineDelayMs);
    void Write(const std::string& data);
    // `cancel` is called repeatedly while the sink is blocked, until it returns; it gets the thread's native handle.
    void Stop(const std::function<void(std::thread&)>& cancel = nullptr);
    size_t pending() const;

private:
    void Run();

    Sink sink_;
    int charDelayMs_ = 0, lineDelayMs_ = 0;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::string queue_;
    bool stopping_ = false;
    std::atomic<bool> running_{false};
    std::thread thread_;
};

}  // namespace tn
