// One WinHTTP request, waited for on the caller's thread and stopped from any other. WinHTTP works asynchronously
// underneath, because a synchronous request can only be ended by closing its handle while it is in use, which Windows
// warns against: only this object's own thread, or WinHTTP's callback, closes it.
#pragma once

#include <algorithm>
#include <atomic>
#include <functional>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

namespace tn {

class WebRequest {
public:
    // `stop` is a manual-reset event: once set, whatever is under way is given up.
    explicit WebRequest(HANDLE stop)
        : stop_(stop), done_(CreateEventW(nullptr, FALSE, FALSE, nullptr)), closed_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~WebRequest() {
        Close();
        if (told_) WaitForSingleObject(closed_, INFINITE);  // until then WinHTTP may use this
        if (connection_) WinHttpCloseHandle(connection_);
        if (session_) WinHttpCloseHandle(session_);
        if (done_) CloseHandle(done_);
        if (closed_) CloseHandle(closed_);
    }
    WebRequest(const WebRequest&) = delete;
    WebRequest& operator=(const WebRequest&) = delete;

    // Asked once the server has shown its certificate, before the request is sent, on a WinHTTP thread: false refuses it.
    std::function<bool(HINTERNET)> allowed;

    bool Open(DWORD access, const std::wstring& host, int port, const std::wstring& method, const std::wstring& path, bool secure,
              int resolveMs, int connectMs, int sendMs, int receiveMs) {
        if (!stop_ || !done_ || !closed_) return Failed(ERROR_NOT_ENOUGH_MEMORY);
        session_ = WinHttpOpen(L"Termi-nous", access, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
        if (!session_) return Failed(GetLastError());
        WinHttpSetTimeouts(session_, resolveMs, connectMs, sendMs, receiveMs);
        connection_ = WinHttpConnect(session_, host.c_str(), static_cast<INTERNET_PORT>(port), 0);
        if (!connection_) return Failed(GetLastError());
        request_ = WinHttpOpenRequest(connection_, method.c_str(), path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                      secure ? WINHTTP_FLAG_SECURE : 0);
        if (!request_) return Failed(GetLastError());
        DWORD_PTR context = reinterpret_cast<DWORD_PTR>(this);
        told_ = WinHttpSetOption(request_, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)) &&
                WinHttpSetStatusCallback(request_, Told, WINHTTP_CALLBACK_FLAG_ALL_NOTIFICATIONS, 0) != WINHTTP_INVALID_STATUS_CALLBACK;
        return told_ || Failed(GetLastError());
    }
    bool Set(DWORD option, DWORD value) {
        return WinHttpSetOption(request_, option, &value, sizeof(value)) || Failed(GetLastError());
    }
    // `headers` and `body` must stay as they are until this object is gone.
    bool Send(const std::wstring& headers, const std::string& body) {
        return Step([&](HINTERNET h) {
                   return WinHttpSendRequest(h, headers.c_str(), static_cast<DWORD>(headers.size()), const_cast<char*>(body.data()),
                                             static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()),
                                             reinterpret_cast<DWORD_PTR>(this));
               }) &&
               Step([](HINTERNET h) { return WinHttpReceiveResponse(h, nullptr); });
    }
    int Status() const {
        DWORD status = 0, size = sizeof(status);
        const HINTERNET h = request_;
        if (h) WinHttpQueryHeaders(h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                                   WINHTTP_NO_HEADER_INDEX);
        return static_cast<int>(status);
    }
    // The next piece of the answer, as it arrives; `size` 0 at its end.
    bool Read(const char*& data, size_t& size) {
        data = buffer_;
        size = 0;
        if (!Step([](HINTERNET h) { return WinHttpQueryDataAvailable(h, nullptr); })) return false;
        const DWORD ask = std::min<DWORD>(got_, sizeof(buffer_));
        if (ask == 0) return true;
        if (!Step([&](HINTERNET h) { return WinHttpReadData(h, buffer_, ask, nullptr); })) return false;
        size = got_;
        return true;
    }
    DWORD error() const { return error_; }  // why the last step failed

private:
    bool Failed(DWORD code) {
        error_ = code;
        return false;
    }
    void Close() {
        if (const HINTERNET h = request_.exchange(nullptr)) WinHttpCloseHandle(h);
    }
    template <typename Start>
    bool Step(Start&& start) {
        const HINTERNET h = request_;
        if (!h || WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) return Failed(ERROR_WINHTTP_OPERATION_CANCELLED);
        failed_ = 0;
        if (!start(h)) return Failed(GetLastError());
        const HANDLE any[] = {done_, stop_, closed_};
        if (WaitForMultipleObjects(3, any, FALSE, INFINITE) != WAIT_OBJECT_0) return Failed(ERROR_WINHTTP_OPERATION_CANCELLED);
        return failed_ == 0 || Failed(failed_);
    }
    static void CALLBACK Told(HINTERNET h, DWORD_PTR context, DWORD what, void* info, DWORD size) {
        auto* self = reinterpret_cast<WebRequest*>(context);
        if (!self) return;
        switch (what) {
            case WINHTTP_CALLBACK_STATUS_SENDING_REQUEST:
                if (self->allowed && !self->allowed(h)) self->Close();
                break;
            case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE:
                self->got_ = *static_cast<DWORD*>(info);
                SetEvent(self->done_);
                break;
            case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
                self->got_ = size;
                SetEvent(self->done_);
                break;
            case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
            case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
                SetEvent(self->done_);
                break;
            case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
                self->failed_ = static_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError;
                SetEvent(self->done_);
                break;
            case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
                SetEvent(self->closed_);  // the last use of this
                break;
            default: break;
        }
    }

    HANDLE stop_, done_, closed_;
    HINTERNET session_ = nullptr, connection_ = nullptr;
    std::atomic<HINTERNET> request_{nullptr};
    std::atomic<DWORD> failed_{0}, got_{0};
    DWORD error_ = 0;
    bool told_ = false;
    char buffer_[16384];
};

}  // namespace tn
