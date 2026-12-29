#include "WcView.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "Utf.h"
#include "GuardedProc.h"

namespace tn::wc {

namespace {

constexpr wchar_t kClass[] = L"TermiNousWebConsoleView";
constexpr wchar_t kHostClass[] = L"TermiNousWebConsoleHost";

enum : int {
    kIdBack = 1001,
    kIdReload = 1002,
    kIdHome = 1003,
    kIdBrowser = 1004,
};

constexpr COLORREF kToolbarBg = RGB(24, 28, 36);
constexpr COLORREF kCanvasBg = RGB(16, 19, 25);
constexpr COLORREF kTextColor = RGB(224, 232, 240);
constexpr COLORREF kMutedColor = RGB(148, 163, 184);
constexpr COLORREF kWarningColor = RGB(251, 191, 36);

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

// The certificate-error event, added in ICoreWebView2_14 (WebView2 Runtime 1.0.1245 and later). Only that
// interface's three methods are used, so they're called through their slots in its table rather than declaring the
// 103 methods ICoreWebView2 to _13 add before them: 3 from IUnknown, 58 from ICoreWebView2, 45 from _2 to _13.
constexpr GUID kIidCoreWebView2_14 = {
    0x6daa4f10, 0x4a90, 0x4753, {0x88, 0x98, 0x77, 0xc5, 0xdf, 0x53, 0x41, 0x65}};
constexpr size_t kSlotAddServerCertificateErrorDetected = 3 + 58 + 45;
constexpr size_t kSlotRemoveServerCertificateErrorDetected = kSlotAddServerCertificateErrorDetected + 1;

struct ICoreWebView2ServerCertificateErrorDetectedEventArgs : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_ErrorStatus(int* status) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_RequestUri(LPWSTR* uri) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ServerCertificate(IUnknown** certificate) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Action(int* action) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Action(int action) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeferral(IUnknown** deferral) = 0;
};

struct ICoreWebView2ServerCertificateErrorDetectedEventHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender,
                                             ICoreWebView2ServerCertificateErrorDetectedEventArgs* args) = 0;
};

constexpr GUID kIidCertificateErrorHandler = {
    0x969b3a26, 0xd85e, 0x4795, {0x81, 0x99, 0xfe, 0xf5, 0x73, 0x44, 0xda, 0x22}};
constexpr int kCertificateActionAlwaysAllow = 0;  // COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_ALWAYS_ALLOW

using AddCertificateHandlerFn = HRESULT(STDMETHODCALLTYPE*)(IUnknown* self,
                                                             ICoreWebView2ServerCertificateErrorDetectedEventHandler*,
                                                             int64_t* token);
using RemoveCertificateHandlerFn = HRESULT(STDMETHODCALLTYPE*)(IUnknown* self, int64_t token);

template <typename Fn>
Fn Slot(IUnknown* object, size_t slot) {
    return reinterpret_cast<Fn>((*reinterpret_cast<void***>(object))[slot]);
}

// The handlers WebView2 still holds. It can keep one past its pane, such as one closed while WebView2 was starting, and
// calls it later.
std::atomic<int> g_handlers{0};
struct Counted {
    Counted() { ++g_handlers; }
    ~Counted() { --g_handlers; }
};

class CertificateErrorHandler final : public ICoreWebView2ServerCertificateErrorDetectedEventHandler {
public:
    CertificateErrorHandler(std::shared_ptr<std::atomic<bool>> alive, std::function<bool(const std::string&)> accept)
        : alive_(std::move(alive)), accept_(std::move(accept)) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == kIidCertificateErrorHandler) {
            *ppv = static_cast<ICoreWebView2ServerCertificateErrorDetectedEventHandler*>(this);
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
    // Leaves the action alone (the WebView2 default: refuse the page) unless `accept_` excuses the address.
    STDMETHODIMP Invoke(ICoreWebView2*, ICoreWebView2ServerCertificateErrorDetectedEventArgs* args) override {
        if (!args || !alive_ || !alive_->load() || !accept_) return S_OK;
        LPWSTR uri = nullptr;
        if (FAILED(args->get_RequestUri(&uri)) || !uri) return S_OK;
        const std::string address = WideToUtf8(uri);
        CoTaskMemFree(uri);
        bool accepted = false;
        Guarded("Checking a web console's certificate", [&] { accepted = accept_(address); });
        if (accepted) args->put_Action(kCertificateActionAlwaysAllow);
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    Counted counted_;
    std::shared_ptr<std::atomic<bool>> alive_;
    std::function<bool(const std::string&)> accept_;
};

// Favicons, added in ICoreWebView2_15 (WebView2 Runtime 1.0.1185 and later), called through their slots for the
// same reason: 3 from IUnknown and 106 from ICoreWebView2 to _14, then _15's four.
constexpr GUID kIidCoreWebView2_15 = {
    0x517b2d1d, 0x7dae, 0x4a66, {0xa4, 0xf4, 0x10, 0x35, 0x2f, 0xfb, 0x95, 0x18}};
constexpr size_t kSlotAddFaviconChanged = 3 + 58 + 45 + 3;
constexpr size_t kSlotRemoveFaviconChanged = kSlotAddFaviconChanged + 1;
constexpr size_t kSlotGetFavicon = kSlotAddFaviconChanged + 3;
constexpr int kFaviconFormatPng = 0;  // COREWEBVIEW2_FAVICON_IMAGE_FORMAT_PNG
constexpr ULONGLONG kMaxFaviconBytes = 1024 * 1024;

struct ICoreWebView2FaviconChangedEventHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, IUnknown* args) = 0;
};
struct ICoreWebView2GetFaviconCompletedHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, IStream* result) = 0;
};
constexpr GUID kIidFaviconChangedHandler = {
    0x2913da94, 0x833d, 0x4de0, {0x8d, 0xca, 0x90, 0x0f, 0xc5, 0x24, 0xa1, 0xa4}};
constexpr GUID kIidGetFaviconHandler = {
    0xa2508329, 0x7da8, 0x49d7, {0x8c, 0x05, 0xfa, 0x12, 0x5e, 0x4a, 0xee, 0x8d}};

using AddFaviconHandlerFn = HRESULT(STDMETHODCALLTYPE*)(IUnknown* self, ICoreWebView2FaviconChangedEventHandler*,
                                                         int64_t* token);
using RemoveFaviconHandlerFn = HRESULT(STDMETHODCALLTYPE*)(IUnknown* self, int64_t token);
using GetFaviconFn = HRESULT(STDMETHODCALLTYPE*)(IUnknown* self, int format, ICoreWebView2GetFaviconCompletedHandler*);

// A COM handler around a callback; `Interface` declares Invoke(Args...).
template <typename Interface, typename... Args>
class Callback final : public Interface {
public:
    Callback(const GUID& iid, std::shared_ptr<std::atomic<bool>> alive, std::function<void(Args...)> cb)
        : iid_(iid), alive_(std::move(alive)), cb_(std::move(cb)) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == iid_) {
            *ppv = static_cast<Interface*>(this);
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
    STDMETHODIMP Invoke(Args... args) override {
        if (alive_ && alive_->load() && cb_) Guarded("A web console", [&] { cb_(args...); });
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    Counted counted_;
    GUID iid_;
    std::shared_ptr<std::atomic<bool>> alive_;
    std::function<void(Args...)> cb_;
};

struct ICoreWebView2NavigationCompletedEventArgs : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_IsSuccess(BOOL* isSuccess) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_WebErrorStatus(int* status) = 0;
};
struct ICoreWebView2NavigationCompletedEventHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2NavigationCompletedEventArgs* args) = 0;
};
constexpr GUID kIidNavigationCompletedHandler = {
    0xd33a35bf, 0x1c49, 0x4f98, {0x93, 0xab, 0x00, 0x6e, 0x05, 0x33, 0xfe, 0x1c}};

struct ICoreWebView2ProcessFailedEventArgs : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE get_ProcessFailedKind(int* kind) = 0;
};
struct ICoreWebView2ProcessFailedEventHandler : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2ProcessFailedEventArgs* args) = 0;
};
constexpr GUID kIidProcessFailedHandler = {
    0x79e0aea4, 0x990b, 0x42d9, {0xaa, 0x1d, 0x0f, 0xcc, 0x2e, 0x5b, 0xc7, 0xf1}};
constexpr UINT kMsgWebViewGone = WM_APP + 1;

// What a COREWEBVIEW2_WEB_ERROR_STATUS means; null for one that isn't a failure to reach the page.
const char* NavigationProblem(int status) {
    switch (status) {
        case 1: return "its certificate is for another address.";
        case 2: return "its certificate has expired.";
        case 3: return "it didn't accept this computer's certificate.";
        case 4: return "its certificate has been withdrawn.";
        case 5: return "its certificate isn't trusted.";
        case 6: return "the server can't be reached.";
        case 7: return "the server didn't answer in time.";
        case 8: return "the server's answer wasn't a web page. Check http or https, and the port.";
        case 9:
        case 10:
        case 11: return "the connection was refused or cut off. Check the port, and that the server is running.";
        case 12: return "nothing accepts connections there. Check the port, and that the server is running.";
        case 13: return "the server's name wasn't found. Check its spelling.";
        case 15: return "the server sent the browser round in circles.";
        default: return nullptr;
    }
}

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
        if (alive_ && alive_->load() && cb_) Guarded("A web console", [&] { cb_(errorCode, env); });
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    Counted counted_;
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
        if (alive_ && alive_->load() && cb_) Guarded("A web console", [&] { cb_(errorCode, ctrl); });
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    Counted counted_;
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
        std::wstring dir = std::wstring(localApp) + L"\\Termi-nous\\WebView2\\WebConsoles";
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

struct WebConsoleView::WebViewState {
    bool comOwned = false;
    HMODULE dll = nullptr;
    ICoreWebView2Environment* env = nullptr;
    ICoreWebView2Controller* controller = nullptr;
    ICoreWebView2* webview = nullptr;
    IUnknown* webview14 = nullptr;  // ICoreWebView2_14, while the certificate-error handler is registered
    int64_t certificateToken = 0;
    IUnknown* webview15 = nullptr;  // ICoreWebView2_15, while the favicon handler is registered
    int64_t faviconToken = 0;

    ~WebViewState() { ReleaseAll(); }

    void ReleaseAll() {
        if (webview15) {
            Slot<RemoveFaviconHandlerFn>(webview15, kSlotRemoveFaviconChanged)(webview15, faviconToken);
            webview15->Release();
            webview15 = nullptr;
        }
        if (webview14) {
            Slot<RemoveCertificateHandlerFn>(webview14, kSlotRemoveServerCertificateErrorDetected)(webview14,
                                                                                                certificateToken);
            webview14->Release();
            webview14 = nullptr;
        }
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
            // As Microsoft's own loader does: only once nothing of it is at work, such as a start still under way.
            const auto done = reinterpret_cast<HRESULT(STDAPICALLTYPE*)()>(GetProcAddress(dll, "DllCanUnloadNow"));
            if (done && done() == S_OK) FreeLibrary(dll);
            dll = nullptr;
        }
        if (comOwned) {
            CoUninitialize();
            comOwned = false;
        }
    }
};

WebConsoleView::WebConsoleView(WebConsole page, OnStatus onStatus, AcceptLocalNetwork acceptLocalNetwork,
                               OnFavicon onFavicon)
    : page_(std::move(page)),
      homeUrl_(NormalizeUrl(page_.url)),
      onStatus_(std::move(onStatus)),
      acceptLocalNetwork_(std::move(acceptLocalNetwork)),
      onFavicon_(std::move(onFavicon)),
      alive_(std::make_shared<std::atomic<bool>>(true)),
      wv_(std::make_unique<WebViewState>()) {}

WebConsoleView::~WebConsoleView() { Close(); }

void WebConsoleView::UnregisterWindowClass() {
    HINSTANCE mod = ThisModule();
    UnregisterClassW(kClass, mod);
    UnregisterClassW(kHostClass, mod);
    // The plugin's code stays while WebView2 can still call it.
    if (g_handlers)
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           reinterpret_cast<LPCWSTR>(&ThisModule), &mod);
}

bool WebConsoleView::Start(HWND owner, std::string& error) {
    HINSTANCE mod = ThisModule();
    WNDCLASSEXW wc{sizeof(wc)};
    if (!GetClassInfoExW(mod, kClass, &wc)) {
        wc = WNDCLASSEXW{sizeof(wc)};
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = GuardedWindowProc<Proc>;
        wc.hInstance = mod;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kClass;
        if (!RegisterClassExW(&wc)) {
            error = "Could not register the web console window class.";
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
    const std::wstring title = Utf8ToWide("Web Console - " + page_.name);
    RECT around{100, 100, 960, 720};
    if (owner) GetWindowRect(owner, &around);
    hwnd_ = CreateWindowExW(0, kClass, title.c_str(), WS_OVERLAPPEDWINDOW, around.left + 40, around.top + 40, 860, 620,
                            owner, nullptr, mod, this);
    if (!hwnd_) {
        error = "Could not create the web console window.";
        return false;
    }

    StartWebView();
    return true;
}

void WebConsoleView::Close() {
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

void WebConsoleView::GoBack() {
    if (wv_ && wv_->webview) {
        BOOL can = FALSE;
        if (SUCCEEDED(wv_->webview->get_CanGoBack(&can)) && can) wv_->webview->GoBack();
    }
}

void WebConsoleView::Reload() {
    if (wv_ && wv_->webview) {
        wv_->webview->Reload();
    } else if (webViewFailed_) {
        webViewFailed_ = false;
        wv_->ReleaseAll();  // what the start that failed had got
        StartWebView();
    }
}

void WebConsoleView::GoHome() {
    if (wv_ && wv_->webview) wv_->webview->Navigate(Utf8ToWide(homeUrl_).c_str());
}

void WebConsoleView::OpenInBrowser() {
    if (!homeUrl_.empty())
        ShellExecuteW(hwnd_, L"open", Utf8ToWide(homeUrl_).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void WebConsoleView::WatchCertificateErrors() {
    void* v14 = nullptr;
    if (FAILED(wv_->webview->QueryInterface(kIidCoreWebView2_14, &v14)) || !v14) {
        SetStatusText("This WebView2 Runtime is too old to accept an untrusted certificate, even on the local "
                      "network; update it from https://go.microsoft.com/fwlink/p/?LinkId=2124703.");
        return;
    }
    auto* webview14 = static_cast<IUnknown*>(v14);
    auto* handler = new CertificateErrorHandler(alive_, [this](const std::string& address) {
        const CertificateDecision decision =
            DecideUntrustedCertificate(page_, address, !acceptLocalNetwork_ || acceptLocalNetwork_());
        if (decision == CertificateDecision::AllowedByPage && !certificateAccepted_) {
            certificateAccepted_ = true;
            SetStatusText("Accepted the untrusted certificate of " + address);
        }
        if (decision == CertificateDecision::LocalNetwork && !localCertificate_) {
            localCertificate_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return decision != CertificateDecision::Refuse;
    });
    const HRESULT hr = Slot<AddCertificateHandlerFn>(webview14, kSlotAddServerCertificateErrorDetected)(
        webview14, handler, &wv_->certificateToken);
    handler->Release();
    if (FAILED(hr)) {
        webview14->Release();
        SetStatusText("Couldn't watch for certificate errors, so an untrusted certificate will be refused.");
        return;
    }
    wv_->webview14 = webview14;
}

void WebConsoleView::WatchFavicon() {
    if (!onFavicon_) return;
    void* v15 = nullptr;
    if (FAILED(wv_->webview->QueryInterface(kIidCoreWebView2_15, &v15)) || !v15) return;  // too old: no favicons
    auto* webview15 = static_cast<IUnknown*>(v15);
    auto* handler = new Callback<ICoreWebView2FaviconChangedEventHandler, ICoreWebView2*, IUnknown*>(
        kIidFaviconChangedHandler, alive_, [this](ICoreWebView2*, IUnknown*) { FetchFavicon(); });
    const HRESULT hr =
        Slot<AddFaviconHandlerFn>(webview15, kSlotAddFaviconChanged)(webview15, handler, &wv_->faviconToken);
    handler->Release();
    if (FAILED(hr)) {
        webview15->Release();
        return;
    }
    wv_->webview15 = webview15;
}

// Says whether the page came, and why if it didn't.
void WebConsoleView::WatchNavigation() {
    auto* handler = new Callback<ICoreWebView2NavigationCompletedEventHandler, ICoreWebView2*,
                                 ICoreWebView2NavigationCompletedEventArgs*>(
        kIidNavigationCompletedHandler, alive_,
        [this, opened = false](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) mutable {
            BOOL ok = FALSE;
            int status = 0;
            if (LPWSTR at = nullptr; SUCCEEDED(wv_->webview->get_Source(&at)) && at) {
                shownUrl_ = WideToUtf8(at);
                CoTaskMemFree(at);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            if (!args || FAILED(args->get_IsSuccess(&ok))) return;
            if (!ok && SUCCEEDED(args->get_WebErrorStatus(&status))) {
                if (const char* why = NavigationProblem(status)) {
                    opened = false;
                    const std::string text = "The page couldn't be opened: " + std::string(why);
                    LogError("Web console " + page_.name + " (" + homeUrl_ + ")", text);
                    SetStatusText(text);
                    return;
                }
            }
            // Anything else came from the server, such as its own "not found" page.
            if (!opened) SetStatusText("Connected to " + homeUrl_);
            opened = true;
        });
    int64_t token = 0;  // the handler does nothing once `alive_` is off
    wv_->webview->add_NavigationCompleted(handler, &token);
    handler->Release();
    auto* failed = new Callback<ICoreWebView2ProcessFailedEventHandler, ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*>(
        kIidProcessFailedHandler, alive_, [this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) {
            int kind = -1;
            if (!args || FAILED(args->get_ProcessFailedKind(&kind))) return;
            // 0: all of WebView2, let go of once this call from it is over. 1: the page, for which it shows a page of its
            // own. The rest it starts again by itself.
            if (kind == 0) PostMessageW(hwnd_, kMsgWebViewGone, 0, 0);
            else if (kind == 1) LogError("Web console " + page_.name, "the page's process ended unexpectedly");
        });
    wv_->webview->add_ProcessFailed(failed, &token);
    failed->Release();
}

void WebConsoleView::FetchFavicon() {
    if (!wv_ || !wv_->webview15) return;
    auto* done = new Callback<ICoreWebView2GetFaviconCompletedHandler, HRESULT, IStream*>(
        kIidGetFaviconHandler, alive_, [this](HRESULT hr, IStream* stream) {
            if (FAILED(hr) || !stream || !onFavicon_) return;
            // Read to the end in pieces: the stream's size isn't always given.
            std::string png;
            char buffer[16384];
            for (;;) {
                ULONG read = 0;
                const HRESULT r = stream->Read(buffer, sizeof(buffer), &read);
                if (FAILED(r)) return;
                png.append(buffer, read);
                if (png.size() > kMaxFaviconBytes) return;  // far too big for an icon
                if (r == S_FALSE || read == 0) break;
            }
            if (png.size() < 8 || png.compare(0, 8, "\x89PNG\r\n\x1a\n", 8) != 0) return;  // none, or not a PNG
            onFavicon_(png);
        });
    Slot<GetFaviconFn>(wv_->webview15, kSlotGetFavicon)(wv_->webview15, kFaviconFormatPng, done);
    done->Release();
}

void WebConsoleView::SetStatusText(const std::string& text) {
    statusText_ = text;
    if (onStatus_) onStatus_(text);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void WebConsoleView::WebViewFailed(const std::string& text, long code) {
    webViewFailed_ = true;
    char number[32] = "";
    if (code) std::snprintf(number, sizeof(number), " (error 0x%08lX)", static_cast<unsigned long>(code));
    LogError("Web console " + page_.name, text + number);
    SetStatusText(text);
}

void WebConsoleView::StartWebView() {
    SetStatusText("Loading " + homeUrl_ + "...");
    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (coHr == S_OK || coHr == S_FALSE) wv_->comOwned = true;

    const std::wstring dllPath = FindEmbeddedWebViewDll();
    if (dllPath.empty()) {
        WebViewFailed("Microsoft Edge WebView2 Runtime not found. Install WebView2 or click 'Open in Browser'.");
        return;
    }

    wv_->dll = LoadLibraryW(dllPath.c_str());
    if (!wv_->dll) {
        WebViewFailed("Could not load Edge WebView2 Runtime. Click 'Open in Browser' to view the page.");
        return;
    }

    auto createEnv = reinterpret_cast<CreateEnvInternalFn>(
        GetProcAddress(wv_->dll, "CreateWebViewEnvironmentWithOptionsInternal"));
    if (!createEnv) {
        WebViewFailed("Installed WebView2 Runtime is missing expected entry point. Click 'Open in Browser'.");
        return;
    }

    const std::wstring userData = WebViewUserDataDir();
    auto* envHandler = new EnvHandler(alive_, [this](HRESULT hr, ICoreWebView2Environment* env) {
        if (FAILED(hr) || !env || !hwnd_ || !hostPanel_) {
            WebViewFailed("WebView2 environment failed to start. Click 'Open in Browser' to open " + homeUrl_, hr);
            return;
        }
        wv_->env = env;
        wv_->env->AddRef();
        auto* ctrlHandler = new CtrlHandler(alive_, [this](HRESULT chr, ICoreWebView2Controller* ctrl) {
            if (FAILED(chr) || !ctrl || !hwnd_ || !hostPanel_) {
                WebViewFailed("WebView2 controller failed to start. Click 'Open in Browser' to open " + homeUrl_, chr);
                return;
            }
            wv_->controller = ctrl;
            wv_->controller->AddRef();
            if (SUCCEEDED(ctrl->get_CoreWebView2(&wv_->webview)) && wv_->webview) {
                // The pane is not a browser: keep Ctrl+Shift+J/I/C, F12 and "Inspect" from opening DevTools.
                IUnknown* settings = nullptr;
                if (SUCCEEDED(wv_->webview->get_Settings(&settings)) && settings) {
                    static_cast<ICoreWebView2Settings*>(settings)->put_AreDevToolsEnabled(FALSE);
                    settings->Release();
                }
                WatchCertificateErrors();
                WatchFavicon();
                WatchNavigation();
                webViewReady_ = true;
                ShowWindow(hostPanel_, SW_SHOW);
                Layout();
                wv_->controller->put_IsVisible(TRUE);
                wv_->webview->Navigate(Utf8ToWide(homeUrl_).c_str());
            } else {
                WebViewFailed("WebView2 core failed to initialize. Click 'Open in Browser'.");
            }
        });
        const HRESULT cHr = wv_->env->CreateCoreWebView2Controller(hostPanel_, ctrlHandler);
        ctrlHandler->Release();
        if (FAILED(cHr)) {
            WebViewFailed("Could not create WebView2 controller. Click 'Open in Browser'.", cHr);
        }
    });

    const HRESULT hr = createEnv(true, 0, userData.empty() ? nullptr : userData.c_str(), nullptr, envHandler);
    envHandler->Release();
    if (FAILED(hr)) {
        WebViewFailed("Could not initialize Edge WebView2. Click 'Open in Browser' to open " + homeUrl_, hr);
    }
}

LRESULT CALLBACK WebConsoleView::Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* self = static_cast<WebConsoleView*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
        return TRUE;
    }
    auto* self = reinterpret_cast<WebConsoleView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->Handle(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT WebConsoleView::Handle(UINT msg, WPARAM wParam, LPARAM lParam) {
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
            btnBrowser_ = makeBtn(L"Open in Browser", kIdBrowser);
            btnHelp_ = makeBtn(L"Help", IDHELP);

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
                case kIdBrowser: OpenInBrowser(); return 0;
                case IDHELP: OpenHelp(kHelpTrouble); return 0;
            }
            break;
        case kMsgWebViewGone:
            wv_->ReleaseAll();
            webViewReady_ = false;
            ShowWindow(hostPanel_, SW_HIDE);
            WebViewFailed("The web page stopped: Microsoft Edge WebView2 ended unexpectedly. Click Reload to open it again.");
            return 0;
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

void WebConsoleView::Layout() {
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
    place(btnBrowser_, 106);
    place(btnHelp_, 44);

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

void WebConsoleView::Paint(HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int barH = ToolbarHeight(hwnd_);

    RECT barRc{rc.left, rc.top, rc.right, std::min(rc.bottom, static_cast<LONG>(barH))};
    HBRUSH barBrush = CreateSolidBrush(kToolbarBg);
    FillRect(hdc, &barRc, barBrush);
    DeleteObject(barBrush);

    // Draw URL / status text on the right side of the toolbar.
    const UINT dpi = GetDpiForWindow(hwnd_);
    const int textLeft = MulDiv(338, static_cast<int>(dpi), 96);
    if (rc.right > textLeft + 40) {
        RECT txtRc{textLeft, barRc.top, rc.right - 8, barRc.bottom};
        HGDIOBJ oldFont = font_ ? SelectObject(hdc, font_) : nullptr;
        SetBkMode(hdc, TRANSPARENT);
        if (certificateAccepted_) {
            // Said for as long as the pane is open: the page is no longer protected by a trusted certificate.
            const wchar_t warning[] = L"\u26A0 Untrusted certificate accepted";
            SetTextColor(hdc, kWarningColor);
            RECT measure = txtRc;
            DrawTextW(hdc, warning, -1, &measure, DT_SINGLELINE | DT_CALCRECT | DT_NOPREFIX);
            DrawTextW(hdc, warning, -1, &txtRc, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
            txtRc.left = std::min(txtRc.right, measure.right + MulDiv(12, static_cast<int>(dpi), 96));
        }
        SetTextColor(hdc, kMutedColor);
        const std::wstring urlText = (localCertificate_ && !certificateAccepted_ ? L"Certificate not checked (local network)   " : L"") +
                                     Utf8ToWide(shownUrl_.empty() ? homeUrl_ : shownUrl_);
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

}  // namespace tn::wc
