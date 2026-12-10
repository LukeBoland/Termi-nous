// Embedded Home Assistant Lovelace dashboard pane using Windows Edge WebView2 (dynamically loaded from the
// system WebView2 Runtime with zero NuGet/SDK dependencies) and a compact navigation toolbar.
#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>

#include "HaCore.h"

namespace tn::ha {

class HaView {
public:
    using OnStatus = std::function<void(const std::string&)>;
    using OnQuickControl = std::function<void()>;

    HaView(HaDashboard dashboard, OnStatus onStatus, OnQuickControl onQuickControl);
    ~HaView();

    HaView(const HaView&) = delete;
    HaView& operator=(const HaView&) = delete;

    bool Start(HWND owner, std::string& error);
    void Close();

    void GoBack();
    void Reload();
    void GoHome();
    void OpenInBrowser();

    HWND window() const { return hwnd_; }
    const HaDashboard& dashboard() const { return dashboard_; }

    static void UnregisterWindowClass();

private:
    struct WebViewState;

    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT msg, WPARAM wParam, LPARAM lParam);
    void Layout();
    void Paint(HDC hdc);
    void StartWebView();
    void SetStatusText(const std::string& text);

    HaDashboard dashboard_;
    std::string homeUrl_;
    OnStatus onStatus_;
    OnQuickControl onQuickControl_;

    HWND hwnd_ = nullptr;
    HWND hostPanel_ = nullptr;
    HWND btnBack_ = nullptr;
    HWND btnReload_ = nullptr;
    HWND btnHome_ = nullptr;
    HWND btnEntities_ = nullptr;
    HWND btnBrowser_ = nullptr;
    HFONT font_ = nullptr;
    HBRUSH bgBrush_ = nullptr;

    bool webViewReady_ = false;
    bool webViewFailed_ = false;
    std::string statusText_;

    std::shared_ptr<std::atomic<bool>> alive_;
    std::unique_ptr<WebViewState> wv_;
};

}  // namespace tn::ha
