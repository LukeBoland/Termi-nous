// A web console pane: the saved page in Windows' Edge WebView2 (loaded from the installed WebView2 Runtime, no
// SDK needed) under a small toolbar with Back, Reload, Home and Open in Browser.
#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>

#include "WcCore.h"

namespace tn::wc {

class WebConsoleView {
public:
    using OnStatus = std::function<void(const std::string&)>;
    using AcceptLocalNetwork = std::function<bool()>;      // asked at each certificate error
    using OnFavicon = std::function<void(const std::string& png)>;  // the page's favicon, as PNG bytes

    WebConsoleView(WebConsole page, OnStatus onStatus, AcceptLocalNetwork acceptLocalNetwork, OnFavicon onFavicon);
    ~WebConsoleView();

    WebConsoleView(const WebConsoleView&) = delete;
    WebConsoleView& operator=(const WebConsoleView&) = delete;

    bool Start(HWND owner, std::string& error);
    void Close();

    void GoBack();
    void Reload();
    void GoHome();
    void OpenInBrowser();

    HWND window() const { return hwnd_; }
    const WebConsole& page() const { return page_; }
    // True once the page's own untrusted certificate has been accepted because the page allows it (not one on the
    // local network, which is accepted without a word); the toolbar says so from then on.
    bool acceptedUntrustedCertificate() const { return certificateAccepted_; }

    static void UnregisterWindowClass();

private:
    struct WebViewState;

    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT msg, WPARAM wParam, LPARAM lParam);
    void Layout();
    void Paint(HDC hdc);
    void StartWebView();
    void WatchCertificateErrors();
    void WatchFavicon();
    void FetchFavicon();
    void SetStatusText(const std::string& text);
    void WebViewFailed(const std::string& text, long code = 0);  // said, and in the error log with Windows' code
    void WatchNavigation();

    WebConsole page_;
    std::string homeUrl_;
    OnStatus onStatus_;
    AcceptLocalNetwork acceptLocalNetwork_;
    OnFavicon onFavicon_;

    HWND hwnd_ = nullptr;
    HWND hostPanel_ = nullptr;
    HWND btnBack_ = nullptr;
    HWND btnReload_ = nullptr;
    HWND btnHome_ = nullptr;
    HWND btnBrowser_ = nullptr;
    HWND btnHelp_ = nullptr;
    HFONT font_ = nullptr;
    HBRUSH bgBrush_ = nullptr;

    bool webViewReady_ = false;
    bool webViewFailed_ = false;
    bool certificateAccepted_ = false;
    bool localCertificate_ = false;  // one of the local network was accepted: noted in the toolbar
    std::string shownUrl_;           // where the page is now, which its links and redirects can change
    std::string statusText_;

    std::shared_ptr<std::atomic<bool>> alive_;
    std::unique_ptr<WebViewState> wv_;
};

}  // namespace tn::wc
