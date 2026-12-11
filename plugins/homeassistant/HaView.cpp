#include "HaView.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "Utf.h"

namespace tn::ha {

namespace {

constexpr wchar_t kClass[] = L"TermiNousHaView";
constexpr wchar_t kHostClass[] = L"TermiNousHaHost";

enum : int {
    kIdBack = 1001,
    kIdReload = 1002,
    kIdHome = 1003,
    kIdEntities = 1004,
    kIdBrowser = 1005,
};

constexpr COLORREF kToolbarBg = RGB(24, 28, 36);
constexpr COLORREF kCanvasBg = RGB(16, 19, 25);
constexpr COLORREF kTextColor = RGB(224, 232, 240);
constexpr COLORREF kMutedColor = RGB(148, 163, 184);

// --- Minimal frozen COM ABI definitions for Microsoft Edge WebView2 (v1.0) ---
// Avoids bundling any third-party SDK/NuGet packages while talking directly to the system WebView2 Runtime.

struct ICoreWebView2;
struct ICoreWebView2Controller;
struct ICoreWebView2Environment;

struct ICoreWebView2CreateCoreWebView2ControllerCompletedHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, ICoreWebView2Controller* createdController) = 0;
};

struct ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, ICoreWebView2Environment* createdEnvironment) = 0;
};

struct ICoreWebView2Environment : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateCoreWebView2Controller(
        HWND parentWindow, ICoreWebView2CreateCoreWebView2ControllerCompletedHandler* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateWebResourceResponse(IUnknown*, int, LPCWSTR, LPCWSTR, IUnknown**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_BrowserVersionString(LPWSTR* versionInfo) = 0;
};

struct ICoreWebView2Controller : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_IsVisible(BOOL* isVisible) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsVisible(BOOL isVisible) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Bounds(RECT* bounds) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Bounds(RECT bounds) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ZoomFactor(double* zoomFactor) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ZoomFactor(double zoomFactor) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_ZoomFactorChanged(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_ZoomFactorChanged(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetBoundsAndZoomFactor(RECT bounds, double zoomFactor) = 0;
    virtual HRESULT STDMETHODCALLTYPE MoveFocus(int reason) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_MoveFocusRequested(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_MoveFocusRequested(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_GotFocus(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_GotFocus(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_LostFocus(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_LostFocus(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_AcceleratorKeyPressed(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_AcceleratorKeyPressed(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ParentWindow(HWND* parentWindow) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ParentWindow(HWND parentWindow) = 0;
    virtual HRESULT STDMETHODCALLTYPE NotifyParentWindowPositionChanged() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_CoreWebView2(ICoreWebView2** coreWebView2) = 0;
};

struct ICoreWebView2 : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_Settings(IUnknown** settings) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Source(LPWSTR* uri) = 0;
    virtual HRESULT STDMETHODCALLTYPE Navigate(LPCWSTR uri) = 0;
    virtual HRESULT STDMETHODCALLTYPE NavigateToString(LPCWSTR htmlContent) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_NavigationStarting(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_NavigationStarting(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_ContentLoading(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_ContentLoading(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_SourceChanged(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_SourceChanged(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_HistoryChanged(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_HistoryChanged(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_NavigationCompleted(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_NavigationCompleted(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_FrameNavigationStarting(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_FrameNavigationStarting(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_FrameNavigationCompleted(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_FrameNavigationCompleted(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_ScriptDialogOpening(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_ScriptDialogOpening(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_PermissionRequested(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_PermissionRequested(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_ProcessFailed(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_ProcessFailed(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddScriptToExecuteOnDocumentCreated(LPCWSTR, IUnknown*) = 0;
    virtual HRESULT STDMETHODCALLTYPE RemoveScriptToExecuteOnDocumentCreated(LPCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE ExecuteScript(LPCWSTR, IUnknown*) = 0;
    virtual HRESULT STDMETHODCALLTYPE CapturePreview(int, IUnknown*, IUnknown*) = 0;
    virtual HRESULT STDMETHODCALLTYPE Reload() = 0;
    virtual HRESULT STDMETHODCALLTYPE PostWebMessageAsJson(LPCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE PostWebMessageAsString(LPCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_WebMessageReceived(IUnknown*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_WebMessageReceived(int64_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE CallDevToolsProtocolMethod(LPCWSTR, LPCWSTR, IUnknown*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_BrowserProcessId(UINT32*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_CanGoBack(BOOL* canGoBack) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_CanGoForward(BOOL* canGoForward) = 0;
    virtual HRESULT STDMETHODCALLTYPE GoBack() = 0;
    virtual HRESULT STDMETHODCALLTYPE GoForward() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDevToolsProtocolEventReceiver(LPCWSTR, IUnknown**) = 0;
    virtual HRESULT STDMETHODCALLTYPE Stop() = 0;
};

// ICoreWebView2Settings (v1.0) - the object ICoreWebView2::get_Settings returns.
struct ICoreWebView2Settings : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_IsScriptEnabled(BOOL*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsScriptEnabled(BOOL) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsWebMessageEnabled(BOOL*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsWebMessageEnabled(BOOL) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AreDefaultScriptDialogsEnabled(BOOL*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_AreDefaultScriptDialogsEnabled(BOOL) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_IsStatusBarEnabled(BOOL*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsStatusBarEnabled(BOOL) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AreDevToolsEnabled(BOOL*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_AreDevToolsEnabled(BOOL) = 0;
};

constexpr GUID kIidEnvHandler = {
    0x4e8a3389, 0xc9d8, 0x4bd2, {0xb6, 0xb5, 0x12, 0x4f, 0xee, 0x6c, 0xc1, 0x4d}};
constexpr GUID kIidCtrlHandler = {
    0x6c4819f3, 0xc9b7, 0x4260, {0x81, 0x27, 0xc9, 0xf5, 0xbd, 0xe7, 0xf6, 0x8c}};

using CreateEnvInternalFn = HRESULT(STDAPICALLTYPE*)(
    bool checkRunningInstance, int runtimeType, PCWSTR userDataFolder, IUnknown* environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* environmentCreatedHandler);

class EnvHandler final : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
public:
    EnvHandler(std::shared_ptr<std::atomic<bool>> alive,
               std::function<void(HRESULT, ICoreWebView2Environment*)> cb)
        : alive_(std::move(alive)), cb_(std::move(cb)) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == kIidEnvHandler) {
            *ppv = static_cast<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = --refs_;
        if (n == 0) delete this;
        return n;
    }
    STDMETHODIMP Invoke(HRESULT errorCode, ICoreWebView2Environment* env) override {
        if (alive_ && alive_->load() && cb_) cb_(errorCode, env);
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    std::shared_ptr<std::atomic<bool>> alive_;
    std::function<void(HRESULT, ICoreWebView2Environment*)> cb_;
};

class CtrlHandler final : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
public:
    CtrlHandler(std::shared_ptr<std::atomic<bool>> alive,
                std::function<void(HRESULT, ICoreWebView2Controller*)> cb)
        : alive_(std::move(alive)), cb_(std::move(cb)) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == kIidCtrlHandler) {
            *ppv = static_cast<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = --refs_;
        if (n == 0) delete this;
        return n;
    }
    STDMETHODIMP Invoke(HRESULT errorCode, ICoreWebView2Controller* ctrl) override {
        if (alive_ && alive_->load() && cb_) cb_(errorCode, ctrl);
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    std::shared_ptr<std::atomic<bool>> alive_;
    std::function<void(HRESULT, ICoreWebView2Controller*)> cb_;
};

bool FileExists(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring ReadRegString(HKEY root, const wchar_t* subkey, const wchar_t* value) {
    wchar_t buf[512] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, subkey, value, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS) return buf;
    return {};
}

std::wstring FindWebView2DllInBase(const std::wstring& baseDir, const std::wstring& preferredVer) {
    if (!preferredVer.empty()) {
        const std::wstring candidate = baseDir + L"\\" + preferredVer + L"\\EBWebView\\x64\\EmbeddedBrowserWebView.dll";
        if (FileExists(candidate)) return candidate;
    }
    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileW((baseDir + L"\\*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return {};
    std::vector<std::wstring> versions;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] >= L'0' && fd.cFileName[0] <= L'9')
            versions.emplace_back(fd.cFileName);
    } while (FindNextFileW(find, &fd));
    FindClose(find);
    std::sort(versions.begin(), versions.end(), std::greater<>());
    for (const std::wstring& ver : versions) {
        const std::wstring candidate = baseDir + L"\\" + ver + L"\\EBWebView\\x64\\EmbeddedBrowserWebView.dll";
        if (FileExists(candidate)) return candidate;
    }
    return {};
}

std::wstring FindEmbeddedWebViewDll() {
    constexpr wchar_t kClientKeyWow[] =
        L"SOFTWARE\\WOW6432Node\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";
    constexpr wchar_t kClientKey[] =
        L"SOFTWARE\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";

    std::wstring ver = ReadRegString(HKEY_LOCAL_MACHINE, kClientKeyWow, L"pv");
    if (ver.empty()) ver = ReadRegString(HKEY_LOCAL_MACHINE, kClientKey, L"pv");
    if (ver.empty()) ver = ReadRegString(HKEY_CURRENT_USER, kClientKey, L"pv");

    wchar_t pf86[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"ProgramFiles(x86)", pf86, MAX_PATH) > 0) {
        std::wstring dll = FindWebView2DllInBase(std::wstring(pf86) + L"\\Microsoft\\EdgeWebView\\Application", ver);
        if (!dll.empty()) return dll;
    }
    wchar_t pf[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH) > 0) {
        std::wstring dll = FindWebView2DllInBase(std::wstring(pf) + L"\\Microsoft\\EdgeWebView\\Application", ver);
        if (!dll.empty()) return dll;
    }
    wchar_t localApp[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH) > 0) {
        std::wstring dll =
            FindWebView2DllInBase(std::wstring(localApp) + L"\\Microsoft\\EdgeWebView\\Application", ver);
        if (!dll.empty()) return dll;
    }
    return {};
}

std::wstring WebViewUserDataDir() {
    wchar_t localApp[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH) > 0) {
        std::wstring dir = std::wstring(localApp) + L"\\Termi-nous\\WebView2\\HomeAssistant";
        SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
        return dir;
    }
    return {};
}

HINSTANCE ThisModule() {
    HINSTANCE mod = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&ThisModule), &mod);
    return mod;
}

int ToolbarHeight(HWND hwnd) {
    const UINT dpi = hwnd ? GetDpiForWindow(hwnd) : 96;
    return MulDiv(32, static_cast<int>(dpi), 96);
}

}  // namespace

struct HaView::WebViewState {
    bool comOwned = false;
    HMODULE dll = nullptr;
    ICoreWebView2Environment* env = nullptr;
    ICoreWebView2Controller* controller = nullptr;
    ICoreWebView2* webview = nullptr;

    ~WebViewState() { ReleaseAll(); }

    void ReleaseAll() {
        if (webview) {
            webview->Release();
            webview = nullptr;
        }
        if (controller) {
            controller->Close();
            controller->Release();
            controller = nullptr;
        }
        if (env) {
            env->Release();
            env = nullptr;
        }
        if (dll) {
            FreeLibrary(dll);
            dll = nullptr;
        }
        if (comOwned) {
            CoUninitialize();
            comOwned = false;
        }
    }
};

HaView::HaView(HaDashboard dashboard, OnStatus onStatus, OnQuickControl onQuickControl)
    : dashboard_(std::move(dashboard)),
      homeUrl_(BuildDashboardUrl(dashboard_)),
      onStatus_(std::move(onStatus)),
      onQuickControl_(std::move(onQuickControl)),
      alive_(std::make_shared<std::atomic<bool>>(true)),
      wv_(std::make_unique<WebViewState>()) {}

HaView::~HaView() { Close(); }

void HaView::UnregisterWindowClass() {
    HINSTANCE mod = ThisModule();
    UnregisterClassW(kClass, mod);
    UnregisterClassW(kHostClass, mod);
}

bool HaView::Start(HWND owner, std::string& error) {
    HINSTANCE mod = ThisModule();
    WNDCLASSEXW wc{sizeof(wc)};
    if (!GetClassInfoExW(mod, kClass, &wc)) {
        wc = WNDCLASSEXW{sizeof(wc)};
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = Proc;
        wc.hInstance = mod;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kClass;
        if (!RegisterClassExW(&wc)) {
            error = "Could not register the Home Assistant view window class.";
            return false;
        }
    }
    WNDCLASSEXW hc{sizeof(hc)};
    if (!GetClassInfoExW(mod, kHostClass, &hc)) {
        hc = WNDCLASSEXW{sizeof(hc)};
        hc.lpfnWndProc = DefWindowProcW;
        hc.hInstance = mod;
        hc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        hc.hbrBackground = nullptr;
        hc.lpszClassName = kHostClass;
        RegisterClassExW(&hc);
    }

    bgBrush_ = CreateSolidBrush(kCanvasBg);
    const std::wstring title = Utf8ToWide("Home Assistant - " + dashboard_.name);
    RECT around{100, 100, 960, 720};
    if (owner) GetWindowRect(owner, &around);
    hwnd_ = CreateWindowExW(0, kClass, title.c_str(), WS_OVERLAPPEDWINDOW, around.left + 40, around.top + 40, 860, 620,
                            owner, nullptr, mod, this);
    if (!hwnd_) {
        error = "Could not create the Home Assistant dashboard window.";
        return false;
    }

    StartWebView();
    return true;
}

void HaView::Close() {
    if (alive_) alive_->store(false);
    if (wv_) wv_->ReleaseAll();
    if (hwnd_) {
        HWND w = hwnd_;
        hwnd_ = nullptr;
        DestroyWindow(w);
    }
    if (font_) {
        DeleteObject(font_);
        font_ = nullptr;
    }
    if (bgBrush_) {
        DeleteObject(bgBrush_);
        bgBrush_ = nullptr;
    }
}

void HaView::GoBack() {
    if (wv_ && wv_->webview) {
        BOOL can = FALSE;
        if (SUCCEEDED(wv_->webview->get_CanGoBack(&can)) && can) wv_->webview->GoBack();
    }
}

void HaView::Reload() {
    if (wv_ && wv_->webview) {
        wv_->webview->Reload();
    } else if (webViewFailed_) {
        webViewFailed_ = false;
        StartWebView();
    }
}

void HaView::GoHome() {
    if (wv_ && wv_->webview) wv_->webview->Navigate(Utf8ToWide(homeUrl_).c_str());
}

void HaView::OpenInBrowser() {
    if (!homeUrl_.empty())
        ShellExecuteW(hwnd_, L"open", Utf8ToWide(homeUrl_).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void HaView::SetStatusText(const std::string& text) {
    statusText_ = text;
    if (onStatus_) onStatus_(text);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void HaView::StartWebView() {
    SetStatusText("Loading Home Assistant (" + homeUrl_ + ")...");
    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (coHr == S_OK || coHr == S_FALSE) wv_->comOwned = true;

    const std::wstring dllPath = FindEmbeddedWebViewDll();
    if (dllPath.empty()) {
        webViewFailed_ = true;
        SetStatusText("Microsoft Edge WebView2 Runtime not found. Install WebView2 or click 'Open in Browser'.");
        return;
    }

    wv_->dll = LoadLibraryW(dllPath.c_str());
    if (!wv_->dll) {
        webViewFailed_ = true;
        SetStatusText("Could not load Edge WebView2 Runtime. Click 'Open in Browser' to view the dashboard.");
        return;
    }

    auto createEnv = reinterpret_cast<CreateEnvInternalFn>(
        GetProcAddress(wv_->dll, "CreateWebViewEnvironmentWithOptionsInternal"));
    if (!createEnv) {
        webViewFailed_ = true;
        SetStatusText("Installed WebView2 Runtime is missing expected entry point. Click 'Open in Browser'.");
        return;
    }

    const std::wstring userData = WebViewUserDataDir();
    auto* envHandler = new EnvHandler(alive_, [this](HRESULT hr, ICoreWebView2Environment* env) {
        if (FAILED(hr) || !env || !hwnd_ || !hostPanel_) {
            webViewFailed_ = true;
            SetStatusText("WebView2 environment failed to start. Click 'Open in Browser' to open " + homeUrl_);
            return;
        }
        wv_->env = env;
        wv_->env->AddRef();
        auto* ctrlHandler = new CtrlHandler(alive_, [this](HRESULT chr, ICoreWebView2Controller* ctrl) {
            if (FAILED(chr) || !ctrl || !hwnd_ || !hostPanel_) {
                webViewFailed_ = true;
                SetStatusText("WebView2 controller failed to start. Click 'Open in Browser' to open " + homeUrl_);
                return;
            }
            wv_->controller = ctrl;
            wv_->controller->AddRef();
            if (SUCCEEDED(ctrl->get_CoreWebView2(&wv_->webview)) && wv_->webview) {
                // The dashboard is not a browser: keep Ctrl+Shift+J/I/C, F12 and "Inspect" from opening DevTools.
                IUnknown* settings = nullptr;
                if (SUCCEEDED(wv_->webview->get_Settings(&settings)) && settings) {
                    static_cast<ICoreWebView2Settings*>(settings)->put_AreDevToolsEnabled(FALSE);
                    settings->Release();
                }
                webViewReady_ = true;
                ShowWindow(hostPanel_, SW_SHOW);
                Layout();
                wv_->controller->put_IsVisible(TRUE);
                wv_->webview->Navigate(Utf8ToWide(homeUrl_).c_str());
                SetStatusText("Connected to " + homeUrl_);
            } else {
                webViewFailed_ = true;
                SetStatusText("WebView2 core failed to initialize. Click 'Open in Browser'.");
            }
        });
        const HRESULT cHr = wv_->env->CreateCoreWebView2Controller(hostPanel_, ctrlHandler);
        ctrlHandler->Release();
        if (FAILED(cHr)) {
            webViewFailed_ = true;
            SetStatusText("Could not create WebView2 controller. Click 'Open in Browser'.");
        }
    });

    const HRESULT hr = createEnv(true, 0, userData.empty() ? nullptr : userData.c_str(), nullptr, envHandler);
    envHandler->Release();
    if (FAILED(hr)) {
        webViewFailed_ = true;
        SetStatusText("Could not initialize Edge WebView2. Click 'Open in Browser' to open " + homeUrl_);
    }
}

LRESULT CALLBACK HaView::Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<HaView*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
        return TRUE;
    }
    auto* self = reinterpret_cast<HaView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->Handle(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT HaView::Handle(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            const UINT dpi = GetDpiForWindow(hwnd_);
            LOGFONTW lf{};
            lf.lfHeight = -MulDiv(9, static_cast<int>(dpi), 72);
            lf.lfWeight = FW_NORMAL;
            wcscpy_s(lf.lfFaceName, L"Segoe UI");
            font_ = CreateFontIndirectW(&lf);

            HINSTANCE mod = ThisModule();
            auto makeBtn = [&](const wchar_t* text, int id) -> HWND {
                HWND b = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 60, 22, hwnd_,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), mod, nullptr);
                if (font_) SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
                return b;
            };
            btnBack_ = makeBtn(L"Back", kIdBack);
            btnReload_ = makeBtn(L"Reload", kIdReload);
            btnHome_ = makeBtn(L"Home", kIdHome);
            btnEntities_ = makeBtn(L"Quick Control", kIdEntities);
            btnBrowser_ = makeBtn(L"Open in Browser", kIdBrowser);

            hostPanel_ = CreateWindowExW(0, kHostClass, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 100,
                                         100, hwnd_, nullptr, mod, nullptr);
            Layout();
            return 0;
        }
        case WM_SIZE:
            Layout();
            return 0;
        case WM_MOVE:
            if (wv_ && wv_->controller) wv_->controller->NotifyParentWindowPositionChanged();
            return 0;
        case WM_SETFOCUS:
            if (wv_ && wv_->controller) wv_->controller->MoveFocus(0);
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case kIdBack: GoBack(); return 0;
                case kIdReload: Reload(); return 0;
                case kIdHome: GoHome(); return 0;
                case kIdEntities:
                    if (onQuickControl_) onQuickControl_();
                    return 0;
                case kIdBrowser: OpenInBrowser(); return 0;
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            Paint(hdc);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_DESTROY:
            if (alive_) alive_->store(false);
            if (wv_) wv_->ReleaseAll();
            hwnd_ = nullptr;
            hostPanel_ = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void HaView::Layout() {
    if (!hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const UINT dpi = GetDpiForWindow(hwnd_);
    auto sc = [dpi](int px) { return MulDiv(px, static_cast<int>(dpi), 96); };
    const int barH = ToolbarHeight(hwnd_);
    const int pad = sc(4);
    const int btnH = barH - pad * 2;
    int x = pad;

    auto place = [&](HWND b, int w) {
        if (!b) return;
        MoveWindow(b, x, pad, sc(w), btnH, TRUE);
        x += sc(w) + pad;
    };
    place(btnBack_, 48);
    place(btnReload_, 58);
    place(btnHome_, 52);
    place(btnEntities_, 92);
    place(btnBrowser_, 106);

    const int contentW = std::max(0, static_cast<int>(rc.right - rc.left));
    const int contentH = std::max(0, static_cast<int>(rc.bottom - rc.top) - barH);
    if (hostPanel_) {
        MoveWindow(hostPanel_, 0, barH, contentW, contentH, TRUE);
        if (wv_ && wv_->controller) {
            RECT bounds{0, 0, contentW, contentH};
            wv_->controller->put_Bounds(bounds);
        }
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void HaView::Paint(HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int barH = ToolbarHeight(hwnd_);

    RECT barRc{rc.left, rc.top, rc.right, std::min(rc.bottom, static_cast<LONG>(barH))};
    HBRUSH barBrush = CreateSolidBrush(kToolbarBg);
    FillRect(hdc, &barRc, barBrush);
    DeleteObject(barBrush);

    // Draw URL / status text on the right side of the toolbar.
    const UINT dpi = GetDpiForWindow(hwnd_);
    const int textLeft = MulDiv(380, static_cast<int>(dpi), 96);
    if (rc.right > textLeft + 40) {
        RECT txtRc{textLeft, barRc.top, rc.right - 8, barRc.bottom};
        HGDIOBJ oldFont = font_ ? SelectObject(hdc, font_) : nullptr;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kMutedColor);
        const std::wstring urlText = Utf8ToWide(homeUrl_);
        DrawTextW(hdc, urlText.c_str(), -1, &txtRc, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        if (oldFont) SelectObject(hdc, oldFont);
    }

    if (!webViewReady_) {
        RECT bodyRc{rc.left, barH, rc.right, rc.bottom};
        FillRect(hdc, &bodyRc, bgBrush_ ? bgBrush_ : static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        HGDIOBJ oldFont = font_ ? SelectObject(hdc, font_) : nullptr;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, kTextColor);
        RECT msgRc = bodyRc;
        InflateRect(&msgRc, -24, -24);
        const std::wstring msg = Utf8ToWide(statusText_.empty() ? ("Loading " + homeUrl_ + "...") : statusText_);
        DrawTextW(hdc, msg.c_str(), -1, &msgRc, DT_CENTER | DT_VCENTER | DT_WORDBREAK | DT_NOPREFIX);
        if (oldFont) SelectObject(hdc, oldFont);
    }
}

}  // namespace tn::ha
