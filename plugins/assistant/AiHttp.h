// HTTP for the AI assistant, through WinHTTP: one request at a time on the caller's thread, its response passed on
// as it arrives, and a way to stop it from another thread. HTTPS to the providers; plain HTTP as well for a local
// model's server.
#pragma once

#include <atomic>
#include <functional>
#include <string>

namespace tn::ai {

class HttpCall {
public:
    HttpCall();
    ~HttpCall();
    HttpCall(const HttpCall&) = delete;
    HttpCall& operator=(const HttpCall&) = delete;
    // Sends the request and passes the response body on in pieces (`chunk` returns false to stop). `status` gets the
    // HTTP status; false with why if it couldn't be sent or was stopped.
    bool Run(const std::string& host, const std::string& method, const std::string& path, const std::string& headers,
             const std::string& body, const std::function<bool(const char*, size_t)>& chunk, int& status,
             std::string& error) {
        return Run(host, 443, true, method, path, headers, body, chunk, status, error);
    }
    // The same to any port, with or without TLS. Loopback addresses never go through a proxy.
    // Once stopped, the call stays stopped: a stop that comes between two requests ends the next one at once.
    bool Run(const std::string& host, int port, bool secure, const std::string& method, const std::string& path,
             const std::string& headers, const std::string& body, const std::function<bool(const char*, size_t)>& chunk,
             int& status, std::string& error);
    // From any thread: ends the request under way, if any, and any made after.
    void Stop();
    bool stopped() const { return stopped_; }
    // For a local model's server: never through a proxy (the conversation, and any key, would pass through it in the
    // clear), and no redirects followed (they could take the key elsewhere).
    void SetDirect(bool direct) { direct_ = direct; }
    // Whether the last request failed because nothing could be reached at the address (refused, or no such name).
    bool unreachable() const { return unreachable_; }

private:
    void* stop_;  // an event
    std::atomic<bool> stopped_{false};
    bool direct_ = false;
    bool unreachable_ = false;
};

}  // namespace tn::ai
