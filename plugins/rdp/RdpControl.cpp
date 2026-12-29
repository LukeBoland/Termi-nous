#include "RdpControl.h"

#include <algorithm>
#include <vector>

#include <ole2.h>
#include <olectl.h>

#include "Utf.h"
#include "GuardedProc.h"

// The control's interfaces, from its own type library (MSTSCLib, in mstscax.dll).
#import "libid:8C11EFA1-92C3-11D1-BC1E-00C04FA31489" raw_interfaces_only no_smart_pointers named_guids rename_namespace("Rdp") exclude("wireHWND", "_RemotableHandle", "__MIDL_IWinTypes_0009")

namespace tn {

namespace {

constexpr wchar_t kClass[] = L"TermiNousRdpSession";
constexpr UINT_PTR kConnectTimer = 1, kResizeTimer = 2;
constexpr UINT kMsgEnded = WM_APP + 40;
int g_alive = 0;  // RdpControls in being

// The control's events (IMsTscAxEvents).
enum : long {
    kOnConnecting = 1, kOnConnected = 2, kOnLoginComplete = 3, kOnDisconnected = 4, kOnFatalError = 10,
    kOnWarning = 11, kOnRemoteDesktopSizeChange = 12
};

std::string Narrow(BSTR b) { return b ? WideToUtf8(std::wstring(b, SysStringLen(b))) : std::string(); }

struct Bstr {
    BSTR b;
    explicit Bstr(const std::wstring& s) : b(SysAllocStringLen(s.data(), static_cast<UINT>(s.size()))) {}
    ~Bstr() { SysFreeString(b); }
};

template <class T>
void Release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

}  // namespace

// The container the control lives in: just enough of OLE's in-place activation, and its events.
class RdpControl::Site : public IOleClientSite, public IOleInPlaceSite, public IOleInPlaceFrame, public IDispatch {
public:
    explicit Site(RdpControl* owner) : owner_(owner) {}
    void Detach() { owner_ = nullptr; }

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (riid == IID_IUnknown || riid == IID_IOleClientSite) *out = static_cast<IOleClientSite*>(this);
        else if (riid == IID_IOleWindow || riid == IID_IOleInPlaceSite) *out = static_cast<IOleInPlaceSite*>(this);
        else if (riid == IID_IOleInPlaceUIWindow || riid == IID_IOleInPlaceFrame) *out = static_cast<IOleInPlaceFrame*>(this);
        else if (riid == IID_IDispatch || riid == Rdp::DIID_IMsTscAxEvents) *out = static_cast<IDispatch*>(this);
        else return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG left = --refs_;
        if (left == 0) delete this;
        return left;
    }

    // IOleClientSite
    STDMETHODIMP SaveObject() override { return E_NOTIMPL; }
    STDMETHODIMP GetMoniker(DWORD, DWORD, IMoniker**) override { return E_NOTIMPL; }
    STDMETHODIMP GetContainer(IOleContainer** c) override {
        if (c) *c = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP ShowObject() override { return S_OK; }
    STDMETHODIMP OnShowWindow(BOOL) override { return S_OK; }
    STDMETHODIMP RequestNewObjectLayout() override { return E_NOTIMPL; }

    // IOleWindow (for the site and the frame both)
    STDMETHODIMP GetWindow(HWND* hwnd) override {
        if (!hwnd) return E_POINTER;
        *hwnd = owner_ ? owner_->hwnd_ : nullptr;
        return *hwnd ? S_OK : E_FAIL;
    }
    STDMETHODIMP ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }

    // IOleInPlaceSite
    STDMETHODIMP CanInPlaceActivate() override { return S_OK; }
    STDMETHODIMP OnInPlaceActivate() override { return S_OK; }
    STDMETHODIMP OnUIActivate() override { return S_OK; }
    STDMETHODIMP GetWindowContext(IOleInPlaceFrame** frame, IOleInPlaceUIWindow** doc, RECT* pos, RECT* clip,
                                  OLEINPLACEFRAMEINFO* info) override {
        if (frame) {
            *frame = this;
            AddRef();
        }
        if (doc) *doc = nullptr;
        RECT rc{};
        if (owner_) GetClientRect(owner_->hwnd_, &rc);
        if (pos) *pos = rc;
        if (clip) *clip = rc;
        if (info) {
            info->fMDIApp = FALSE;
            info->hwndFrame = owner_ ? owner_->hwnd_ : nullptr;
            info->haccel = nullptr;
            info->cAccelEntries = 0;
        }
        return S_OK;
    }
    STDMETHODIMP Scroll(SIZE) override { return E_NOTIMPL; }
    STDMETHODIMP OnUIDeactivate(BOOL) override { return S_OK; }
    STDMETHODIMP OnInPlaceDeactivate() override { return S_OK; }
    STDMETHODIMP DiscardUndoState() override { return E_NOTIMPL; }
    STDMETHODIMP DeactivateAndUndo() override { return E_NOTIMPL; }
    STDMETHODIMP OnPosRectChange(LPCRECT) override { return S_OK; }

    // IOleInPlaceUIWindow and IOleInPlaceFrame: no borders, menus or status bar of its own.
    STDMETHODIMP GetBorder(LPRECT) override { return INPLACE_E_NOTOOLSPACE; }
    STDMETHODIMP RequestBorderSpace(LPCBORDERWIDTHS) override { return INPLACE_E_NOTOOLSPACE; }
    STDMETHODIMP SetBorderSpace(LPCBORDERWIDTHS) override { return S_OK; }
    STDMETHODIMP SetActiveObject(IOleInPlaceActiveObject*, LPCOLESTR) override { return S_OK; }
    STDMETHODIMP InsertMenus(HMENU, LPOLEMENUGROUPWIDTHS) override { return E_NOTIMPL; }
    STDMETHODIMP SetMenu(HMENU, HOLEMENU, HWND) override { return S_OK; }
    STDMETHODIMP RemoveMenus(HMENU) override { return E_NOTIMPL; }
    STDMETHODIMP SetStatusText(LPCOLESTR) override { return S_OK; }
    STDMETHODIMP EnableModeless(BOOL) override { return S_OK; }
    STDMETHODIMP TranslateAccelerator(LPMSG, WORD) override { return S_FALSE; }

    // IDispatch: the control's events, and the ambient properties it asks about (none: it uses its defaults).
    STDMETHODIMP GetTypeInfoCount(UINT* n) override {
        if (n) *n = 0;
        return S_OK;
    }
    STDMETHODIMP GetTypeInfo(UINT, LCID, ITypeInfo**) override { return E_NOTIMPL; }
    STDMETHODIMP GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override { return E_NOTIMPL; }
    STDMETHODIMP Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS* params, VARIANT*, EXCEPINFO*, UINT*) override {
        if (id < 0) return DISP_E_MEMBERNOTFOUND;  // ambient properties
        if (owner_) owner_->OnEvent(id, params);
        return S_OK;
    }

private:
    RdpControl* owner_;
    ULONG refs_ = 1;
};

RdpControl::RdpControl(RdpConnection connection, std::function<void(const std::string&)> status,
                       std::function<void(int)> ended)
    : connection_(std::move(connection)), status_(std::move(status)), ended_(std::move(ended)) {
    ++g_alive;
}

// What Connect keeps while it waits in Remote Desktop's own Connect (see inConnect_).
struct RdpControl::InConnect {
    bool destroyed = false;
    IUnknown* control = nullptr;  // handed over by the destructor, for Connect to tear down or leave
    Site* site = nullptr;
    HWND hwnd = nullptr;
};

// A control left to be torn down once Remote Desktop's questions have gone (see ClosingPending).
struct RdpControl::Leftover {
    IUnknown* control;
    Site* site;
    HWND hwnd;
};

namespace {

constexpr UINT_PTR kLeftoverTimer = 3;
std::vector<void*> g_leftovers;  // RdpControl::Leftover*, waiting for the questions to go

// Remote Desktop's own questions (dialogs made by mstscax.dll, such as the certificate's) shown on this thread.
std::vector<HWND> RemoteDesktopQuestions() {
    std::vector<HWND> found;
    const HMODULE mstscax = GetModuleHandleW(L"mstscax.dll");
    if (!mstscax) return found;
    struct Search {
        HMODULE module;
        std::vector<HWND>* found;
    } search{mstscax, &found};
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND h, LPARAM p) -> BOOL {
            const auto* s = reinterpret_cast<const Search*>(p);
            wchar_t cls[16] = L"";
            GetClassNameW(h, cls, 16);
            if (wcscmp(cls, L"#32770") == 0 && IsWindowVisible(h) &&
                reinterpret_cast<HMODULE>(GetWindowLongPtrW(h, GWLP_HINSTANCE)) == s->module)
                s->found->push_back(h);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search));
    return found;
}

}  // namespace

bool RdpControl::ClosingPending() { return !g_leftovers.empty(); }

void RdpControl::FinishClosing() {
    for (void* p : std::vector<void*>(g_leftovers)) {
        auto* l = static_cast<Leftover*>(p);
        KillTimer(l->hwnd, kLeftoverTimer);
        TearDown(l->control, l->site, l->hwnd);
        delete l;
    }
    g_leftovers.clear();
}

void RdpControl::TearDown(IUnknown* control, Site* site, HWND hwnd) {
    if (control) {
        auto* ole = static_cast<IOleObject*>(control);
        Rdp::IMsRdpClient9* client = nullptr;
        if (SUCCEEDED(control->QueryInterface(Rdp::IID_IMsRdpClient9, reinterpret_cast<void**>(&client)))) {
            client->Disconnect();
            client->Release();
        }
        ole->Close(OLECLOSE_NOSAVE);
        ole->SetClientSite(nullptr);
        control->Release();
    }
    if (site) site->Release();
    if (hwnd) DestroyWindow(hwnd);
}

// Torn down now if none of Remote Desktop's questions is up (one being up means Remote Desktop is in a message loop
// of its own, and carries on in the control after it); otherwise later, by LeftoverTimer, once they have gone.
void RdpControl::Leave(IUnknown* control, Site* site, HWND hwnd) {
    if (RemoteDesktopQuestions().empty() || !hwnd) {
        TearDown(control, site, hwnd);
        return;
    }
    g_leftovers.push_back(new Leftover{control, site, hwnd});
    SetTimer(hwnd, kLeftoverTimer, 250, LeftoverTimer);
}

void CALLBACK RdpControl::LeftoverTimer(HWND hwnd, UINT, UINT_PTR id, DWORD) {
    if (id != kLeftoverTimer || !RemoteDesktopQuestions().empty()) return;  // not yet
    KillTimer(hwnd, kLeftoverTimer);
    for (auto it = g_leftovers.begin(); it != g_leftovers.end(); ++it) {
        auto* l = static_cast<Leftover*>(*it);
        if (l->hwnd != hwnd) continue;
        g_leftovers.erase(it);
        TearDown(l->control, l->site, l->hwnd);
        delete l;
        return;
    }
}

RdpControl::~RdpControl() {
    --g_alive;
    SecureZeroMemory(connection_.password.data(), connection_.password.size());  // if it never got to connect
    const std::vector<HWND> questions = RemoteDesktopQuestions();
    if (inConnect_ || !questions.empty()) {
        // Closed while one of Remote Desktop's questions is up (the computer's certificate): Remote Desktop is in a
        // message loop of its own, and carries on in the control once it is answered, so the control and its window
        // can't be torn down now. They are taken out of the pane, and torn down once the question has gone: by
        // Connect, if it is Remote Desktop's Connect that asks, or else by LeftoverTimer. The question is answered No
        // (closed) if it can only be this connection's: with other Remote Desktop sessions about, it could be theirs.
        if (g_alive == 0)
            for (HWND q : questions) PostMessageW(q, WM_CLOSE, 0, 0);  // a dialog's Cancel: here, No
        StopEvents();
        IUnknown* control = control_;
        Site* site = site_;
        HWND hwnd = hwnd_;
        control_ = nullptr;
        site_ = nullptr;
        hwnd_ = nullptr;
        if (hwnd) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);  // its messages no longer come here
            ShowWindow(hwnd, SW_HIDE);
            SetParent(hwnd, nullptr);  // out of the pane, which is going
        }
        if (inConnect_) {
            inConnect_->destroyed = true;
            inConnect_->control = control;
            inConnect_->site = site;
            inConnect_->hwnd = hwnd;
            inConnect_ = nullptr;
        } else {
            Leave(control, site, hwnd);
        }
    }
    Shutdown();
}

// Nothing more from the control comes here: its events unadvised, and the site's way back cleared.
void RdpControl::StopEvents() {
    ending_ = true;
    status_ = [](const std::string&) {};
    ended_ = nullptr;
    if (control_ && cookie_) {
        IConnectionPointContainer* points = nullptr;
        if (SUCCEEDED(control_->QueryInterface(IID_IConnectionPointContainer, reinterpret_cast<void**>(&points)))) {
            IConnectionPoint* point = nullptr;
            if (SUCCEEDED(points->FindConnectionPoint(Rdp::DIID_IMsTscAxEvents, &point))) {
                point->Unadvise(cookie_);
                point->Release();
            }
            points->Release();
        }
    }
    cookie_ = 0;
    if (site_) site_->Detach();
}

bool RdpControl::Start(HWND over, std::string& error) {
    HINSTANCE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&RdpControl::Proc), &module);
    WNDCLASSEXW wc{sizeof(wc)};
    if (!GetClassInfoExW(module, kClass, &wc)) {
        wc = WNDCLASSEXW{sizeof(wc)};
        wc.lpfnWndProc = GuardedWindowProc<Proc>;
        wc.hInstance = module;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        wc.lpszClassName = kClass;
        RegisterClassExW(&wc);
    }
    // Over the terminal and hidden: it shows in the pane (or as a window of its own, if popped out, with its frame).
    RECT around{};
    GetWindowRect(over, &around);
    hwnd_ = CreateWindowExW(0, kClass, connection_.title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, around.left + 40,
                            around.top + 40, std::max(640L, around.right - around.left - 80),
                            std::max(400L, around.bottom - around.top - 80), nullptr, nullptr, module, this);
    if (!hwnd_) {
        error = "Its window couldn't be made.";
        return false;
    }
    IOleObject* ole = nullptr;
    HRESULT hr = CoCreateInstance(Rdp::CLSID_MsRdpClient9NotSafeForScripting, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IOleObject, reinterpret_cast<void**>(&ole));
    if (FAILED(hr)) {
        error = "Windows' Remote Desktop control (mstscax.dll) couldn't be loaded.";
        return false;
    }
    control_ = ole;
    site_ = new Site(this);
    ole->SetClientSite(site_);
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    hr = ole->DoVerb(OLEIVERB_INPLACEACTIVATE, nullptr, site_, 0, hwnd_, &rc);
    if (FAILED(hr)) {
        error = "Windows' Remote Desktop control couldn't be shown.";
        return false;
    }
    // Its events.
    IConnectionPointContainer* points = nullptr;
    if (SUCCEEDED(ole->QueryInterface(IID_IConnectionPointContainer, reinterpret_cast<void**>(&points)))) {
        IConnectionPoint* point = nullptr;
        if (SUCCEEDED(points->FindConnectionPoint(Rdp::DIID_IMsTscAxEvents, &point))) {
            point->Advise(static_cast<IDispatch*>(site_), &cookie_);
            point->Release();
        }
        points->Release();
    }
    // Connected once the pane has given the window its size.
    SetTimer(hwnd_, kConnectTimer, 400, nullptr);
    return true;
}

void RdpControl::Connect() {
    if (connecting_ || !control_) return;
    connecting_ = true;
    Rdp::IMsRdpClient9* client = nullptr;
    if (FAILED(control_->QueryInterface(Rdp::IID_IMsRdpClient9, reinterpret_cast<void**>(&client)))) {
        status_("Windows' Remote Desktop control is too old for this.");
        PostMessageW(hwnd_, kMsgEnded, 0, 0);
        return;
    }
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    sentWidth_ = std::clamp<int>(rc.right & ~1, 200, 8192);
    sentHeight_ = std::clamp<int>(rc.bottom, 200, 8192);
    {
        Bstr server(Utf8ToWide(connection_.host.front() == '[' ? connection_.host.substr(1, connection_.host.size() - 2)
                                                                 : connection_.host));
        client->put_Server(server.b);
    }
    if (!connection_.user.empty()) {
        Bstr user(Utf8ToWide(connection_.user));
        client->put_UserName(user.b);
    }
    client->put_DesktopWidth(sentWidth_);
    client->put_DesktopHeight(sentHeight_);
    Rdp::IMsRdpClientAdvancedSettings8* settings = nullptr;
    if (SUCCEEDED(client->get_AdvancedSettings9(&settings)) && settings) {
        settings->put_RDPPort(connection_.port);
        settings->put_EnableCredSspSupport(connection_.nla ? VARIANT_TRUE : VARIANT_FALSE);
        settings->put_AuthenticationLevel(2);  // warn when the computer can't be verified
        settings->put_RedirectClipboard(VARIANT_TRUE);
        settings->put_ContainerHandledFullScreen(1);  // never full screen by itself: the pane decides
        settings->put_SmartSizing(VARIANT_FALSE);
        if (connection_.admin) settings->put_ConnectToAdministerServer(VARIANT_TRUE);
        settings->Release();
    }
    // Windows asks for the password where needed (and can save it), as Remote Desktop Connection does.
    Rdp::IMsRdpClientNonScriptable5* nonScriptable = nullptr;
    if (SUCCEEDED(control_->QueryInterface(Rdp::IID_IMsRdpClientNonScriptable5, reinterpret_cast<void**>(&nonScriptable)))) {
        // Asked for only when the computer needs it (Windows' network level sign-in); others, such as xrdp, show their
        // own sign-in screen in the session.
        nonScriptable->put_PromptForCredentials(VARIANT_FALSE);
        nonScriptable->put_NegotiateSecurityLayer(VARIANT_TRUE);
        nonScriptable->put_AllowCredentialSaving(VARIANT_TRUE);
        if (!connection_.password.empty()) {
            // The host's saved password (passwordFrom), so that Windows needn't ask.
            std::wstring wide = Utf8ToWide(connection_.password);
            BSTR secret = SysAllocStringLen(wide.data(), static_cast<UINT>(wide.size()));
            SecureZeroMemory(wide.data(), wide.size() * sizeof(wchar_t));
            if (secret) {
                nonScriptable->put_ClearTextPassword(secret);
                SecureZeroMemory(secret, SysStringByteLen(secret));
                SysFreeString(secret);
            }
        }
        nonScriptable->Release();
    }
    SecureZeroMemory(connection_.password.data(), connection_.password.size());
    connection_.password.clear();
    // Remote Desktop's Connect can run a message loop of its own (asking about the computer's certificate), in which
    // the tab may be closed and this deleted; `client` keeps the control itself alive until it is released here.
    InConnect waiting;
    inConnect_ = &waiting;
    const HRESULT hr = client->Connect();
    if (waiting.destroyed) {
        // Deleted meanwhile (see the destructor): only what it handed over is left, torn down now that Remote
        // Desktop's Connect has returned (or later, if another of its questions is up). Nothing of `this` is touched.
        client->Release();
        Leave(waiting.control, waiting.site, waiting.hwnd);
        return;
    }
    inConnect_ = nullptr;
    client->Release();
    if (FAILED(hr)) {
        status_("Remote Desktop couldn't start the connection.");
        PostMessageW(hwnd_, kMsgEnded, 0, 0);
    }
}

void RdpControl::FitControl() {
    if (!control_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    IOleInPlaceObject* inPlace = nullptr;
    if (SUCCEEDED(control_->QueryInterface(IID_IOleInPlaceObject, reinterpret_cast<void**>(&inPlace)))) {
        inPlace->SetObjectRects(&rc, &rc);
        inPlace->Release();
    }
}

// The remote screen follows the pane's size, where the computer allows it (dynamic resolution).
void RdpControl::UpdateResolution() {
    if (!connected_ || !control_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int width = std::clamp<int>(rc.right & ~1, 200, 8192), height = std::clamp<int>(rc.bottom, 200, 8192);
    if (width == sentWidth_ && height == sentHeight_) return;
    Rdp::IMsRdpClient9* client = nullptr;
    if (FAILED(control_->QueryInterface(Rdp::IID_IMsRdpClient9, reinterpret_cast<void**>(&client)))) return;
    if (SUCCEEDED(client->UpdateSessionDisplaySettings(width, height, width, height, 0, 100, 100))) {
        sentWidth_ = width;
        sentHeight_ = height;
    }
    client->Release();
}

void RdpControl::OnEvent(long dispid, DISPPARAMS* params) {
    switch (dispid) {
        case kOnConnecting: status_("Connecting to " + connection_.host + "..."); break;
        case kOnConnected:
            connected_ = true;
            status_("Connected.");
            break;
        case kOnLoginComplete:
            status_("Signed in.");
            SetTimer(hwnd_, kResizeTimer, 300, nullptr);  // the pane may have changed since
            break;
        case kOnDisconnected: {
            long reason = 0;
            if (params && params->cArgs >= 1) {
                VARIANT v;
                VariantInit(&v);
                if (SUCCEEDED(VariantChangeType(&v, &params->rgvarg[0], 0, VT_I4))) reason = v.lVal;
            }
            connected_ = false;
            // The ordinary ends (closed here, signed out or disconnected there): Remote Desktop's description of
            // these reads as an error ("An internal error has occurred"), so they get words of their own.
            std::string why;
            const bool ordinary = reason >= 1 && reason <= 3;
            if (reason == 2) why = "the session was ended on the remote computer (signed out or disconnected there).";
            else if (reason == 3) why = "the remote computer ended the connection.";
            Rdp::IMsRdpClient9* client = nullptr;
            if (!ordinary && control_ && SUCCEEDED(control_->QueryInterface(Rdp::IID_IMsRdpClient9, reinterpret_cast<void**>(&client)))) {
                Rdp::ExtendedDisconnectReasonCode extended{};
                client->get_ExtendedDisconnectReason(&extended);
                BSTR text = nullptr;
                if (SUCCEEDED(client->GetErrorDescription(static_cast<UINT>(reason), static_cast<UINT>(extended), &text)))
                    why = Narrow(text);
                SysFreeString(text);
                client->Release();
            }
            if (!ending_ && !ordinary) LogError("Remote Desktop to " + connection_.host + ":" + std::to_string(connection_.port), why + " (reason " + std::to_string(reason) + ")");
            std::string shown;  // Remote Desktop's own words run over lines that end in "\n" alone
            for (const char c : why) {
                if (c == '\n' && (shown.empty() || shown.back() != '\r')) shown += '\r';
                shown += c;
            }
            why = shown;
            if (!ending_) status_(why.empty() ? "Disconnected." : "Disconnected: " + why);
            PostMessageW(hwnd_, kMsgEnded, static_cast<WPARAM>(ordinary ? 0 : reason), 0);
            break;
        }
        case kOnFatalError:
            LogError("Remote Desktop to " + connection_.host + ":" + std::to_string(connection_.port), "it had an error it couldn't recover from");
            status_("Remote Desktop had an error it couldn't recover from."); break;
        default: break;
    }
}

LRESULT CALLBACK RdpControl::Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<RdpControl*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<RdpControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_ == hwnd) return self->OnMessage(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT RdpControl::OnMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_SIZE:
            FitControl();
            if (connected_) SetTimer(hwnd_, kResizeTimer, 300, nullptr);  // once it stops changing
            return 0;
        case WM_TIMER:
            KillTimer(hwnd_, wParam);
            if (wParam == kConnectTimer) Connect();
            else if (wParam == kResizeTimer) UpdateResolution();
            return 0;
        case WM_SETFOCUS: {
            // The keyboard to the control.
            IOleInPlaceObject* inPlace = nullptr;
            if (control_ && SUCCEEDED(control_->QueryInterface(IID_IOleInPlaceObject, reinterpret_cast<void**>(&inPlace)))) {
                HWND inner = nullptr;
                if (SUCCEEDED(inPlace->GetWindow(&inner)) && inner) SetFocus(inner);
                inPlace->Release();
            }
            return 0;
        }
        case WM_CLOSE:
            // Popped out and closed: disconnect, as the tab closing would.
            if (connected_) {
                Rdp::IMsRdpClient9* client = nullptr;
                if (SUCCEEDED(control_->QueryInterface(Rdp::IID_IMsRdpClient9, reinterpret_cast<void**>(&client)))) {
                    client->Disconnect();
                    client->Release();
                }
                return 0;
            }
            PostMessageW(hwnd_, kMsgEnded, 0, 0);
            return 0;
        case kMsgEnded:
            if (ended_) {
                auto ended = std::move(ended_);
                ended_ = nullptr;
                ended(static_cast<int>(wParam));
            }
            return 0;
        default: return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

void RdpControl::Shutdown() {
    StopEvents();
    if (control_) {
        IOleObject* ole = static_cast<IOleObject*>(control_);
        Rdp::IMsRdpClient9* client = nullptr;
        if (connected_ && SUCCEEDED(ole->QueryInterface(Rdp::IID_IMsRdpClient9, reinterpret_cast<void**>(&client)))) {
            client->Disconnect();
            client->Release();
        }
        ole->Close(OLECLOSE_NOSAVE);
        ole->SetClientSite(nullptr);
        Release(control_);
    }
    if (site_) {
        site_->Release();  // detached by StopEvents
        site_ = nullptr;
    }
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

}  // namespace tn
