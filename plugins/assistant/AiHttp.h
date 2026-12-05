// HTTPS for the AI assistant, through WinHTTP: one request at a time on the caller's thread, its response passed on
// as it arrives, and a way to stop it from another thread.
#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>

namespace tn::ai {

class HttpCall {
public:
    // Sends the request and passes the response body on in pieces (`chunk` returns false to stop). `status` gets the
    // HTTP status; false with why if it couldn't be sent or was stopped.
    bool Run(const std::string& host, const std::string& method, const std::string& path, const std::string& headers,
             const std::string& body, const std::function<bool(const char*, size_t)>& chunk, int& status,
             std::string& error);
    // From any thread: ends the request under way, if any.
    void Stop();
    bool stopped() const { return stopped_; }

private:
    std::mutex lock_;
    void* request_ = nullptr;
    std::atomic<bool> stopped_{false};
};

}  // namespace tn::ai
