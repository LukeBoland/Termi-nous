#include "AiHttp.h"

#include "AiCore.h"
#include "Utf.h"
#include "Win32Common.h"
#include "../WebRequest.h"

#pragma comment(lib, "winhttp.lib")

namespace tn::ai {

namespace {

std::string WinHttpError(DWORD code) {
    switch (code) {
        case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "The server wasn't found (is the computer online?).";
        case ERROR_WINHTTP_CANNOT_CONNECT: return "The server couldn't be reached.";
        case ERROR_WINHTTP_TIMEOUT: return "The server took too long to answer.";
        case ERROR_WINHTTP_SECURE_FAILURE: return "The secure connection to the server failed.";
        case ERROR_WINHTTP_CONNECTION_ERROR: return "The connection to the server was lost.";
        // What a server that stops partway through an answer (it quit or restarted) leaves behind.
        case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: return "The server stopped answering partway (did it stop or restart?).";
        default: return "The request failed (WinHTTP error " + std::to_string(code) + ").";
    }
}

}  // namespace

bool HttpCall::Run(const std::string& host, int port, bool secure, const std::string& method, const std::string& path,
                   const std::string& headers, const std::string& body, const std::function<bool(const char*, size_t)>& chunk,
                   int& status, std::string& error) {
    status = 0;
    unreachable_ = false;
    if (stopped_) {
        error = "Stopped.";
        return false;
    }
    const std::wstring wideHeaders = Utf8ToWide(headers);
    WebRequest request(stop_);
    const auto failed = [&] {
        if (stopped_) {
            error = "Stopped.";
            return false;
        }
        unreachable_ = request.error() == ERROR_WINHTTP_CANNOT_CONNECT || request.error() == ERROR_WINHTTP_NAME_NOT_RESOLVED;
        error = WinHttpError(request.error());
        return false;
    };
    // A server on this computer, or a local model's anywhere, is reached directly: a proxy (or a PAC script) would have
    // no way to the first, and would see the second's traffic in the clear. Answers can take a while to begin while the
    // model thinks (or a local server loads it); the stream keeps itself alive after that.
    if (!request.Open(direct_ || IsLoopback(host) ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, Utf8ToWide(host),
                      port, Utf8ToWide(method), Utf8ToWide(path), secure, 30000, 30000, 30000, 300000) ||
        (direct_ && !request.Set(WINHTTP_OPTION_DISABLE_FEATURE, WINHTTP_DISABLE_REDIRECTS)) || !request.Send(wideHeaders, body))
        return failed();
    status = request.Status();
    for (;;) {
        const char* data = nullptr;
        size_t size = 0;
        if (!request.Read(data, size)) return failed();
        if (size == 0 || !chunk(data, size)) break;
    }
    if (!stopped_) return true;
    error = "Stopped.";
    return false;
}

HttpCall::HttpCall() : stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

HttpCall::~HttpCall() {
    if (stop_) CloseHandle(stop_);
}

void HttpCall::Stop() {
    stopped_ = true;
    if (stop_) SetEvent(stop_);
}

}  // namespace tn::ai
