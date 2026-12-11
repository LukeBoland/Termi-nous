#include "AiHttp.h"

#include "AiCore.h"
#include "Utf.h"
#include "Win32Common.h"

#include <winhttp.h>

#pragma comment(lib, "winhttp.lib")

namespace tn::ai {

namespace {

struct Handle {
    HINTERNET h = nullptr;
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
};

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
    const auto failed = [&](DWORD code) {
        unreachable_ = code == ERROR_WINHTTP_CANNOT_CONNECT || code == ERROR_WINHTTP_NAME_NOT_RESOLVED;
        error = WinHttpError(code);
    };
    Handle session, connection, request;
    // A server on this computer, or a local model's anywhere, is reached directly: a proxy (or a PAC script) would have
    // no way to the first, and would see the second's traffic in the clear.
    session.h = WinHttpOpen(L"Termi-nous", direct_ || IsLoopback(host) ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        failed(GetLastError());
        return false;
    }
    // Answers can take a while to begin while the model thinks (or a local server loads it); the stream keeps itself
    // alive after that.
    WinHttpSetTimeouts(session.h, 30000, 30000, 30000, 300000);
    connection.h = WinHttpConnect(session.h, Utf8ToWide(host).c_str(), static_cast<INTERNET_PORT>(port), 0);
    if (!connection.h) {
        failed(GetLastError());
        return false;
    }
    request.h = WinHttpOpenRequest(connection.h, Utf8ToWide(method).c_str(), Utf8ToWide(path).c_str(), nullptr,
                                   WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
    if (!request.h) {
        failed(GetLastError());
        return false;
    }
    if (direct_) {
        DWORD feature = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(request.h, WINHTTP_OPTION_DISABLE_FEATURE, &feature, sizeof(feature));
    }
    {
        std::lock_guard<std::mutex> hold(lock_);
        if (stopped_) {  // stopped while it was being set up
            error = "Stopped.";
            return false;
        }
        request_ = request.h;
    }
    const auto done = [&](bool ok) {
        std::lock_guard<std::mutex> hold(lock_);
        if (request_) request_ = nullptr;
        else request.h = nullptr;  // Stop closed it already
        if (stopped_) {
            error = "Stopped.";
            return false;
        }
        return ok;
    };
    const std::wstring wideHeaders = Utf8ToWide(headers);
    if (!WinHttpSendRequest(request.h, wideHeaders.c_str(), static_cast<DWORD>(wideHeaders.size()),
                            const_cast<char*>(body.data()), static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) ||
        !WinHttpReceiveResponse(request.h, nullptr)) {
        failed(GetLastError());
        return done(false);
    }
    DWORD code = 0, size = sizeof(code);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code,
                        &size, WINHTTP_NO_HEADER_INDEX);
    status = static_cast<int>(code);
    char buffer[16384];
    for (;;) {
        // Stop closes the request to end a read under way. A stop that came while the last piece was being handled
        // has closed it already, so it mustn't be read from again.
        if (stopped_) return done(false);
        DWORD got = 0;
        if (!WinHttpReadData(request.h, buffer, sizeof(buffer), &got)) {
            failed(GetLastError());
            return done(false);
        }
        if (got == 0) break;
        if (!chunk(buffer, got)) break;
    }
    return done(true);
}

void HttpCall::Stop() {
    std::lock_guard<std::mutex> hold(lock_);
    stopped_ = true;
    // Closing the request ends a send or read under way on the other thread, which then leaves the handle alone.
    if (request_) {
        WinHttpCloseHandle(static_cast<HINTERNET>(request_));
        request_ = nullptr;
    }
}

}  // namespace tn::ai
