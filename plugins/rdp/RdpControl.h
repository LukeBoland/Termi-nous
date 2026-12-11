// A Remote Desktop session in a window of the plugin's own: Windows' RDP ActiveX control (mstscax.dll, what mstsc is
// built on), hosted in place, so that the window is entirely the plugin's to show in a pane. Everything runs on the
// window thread.
#pragma once

#include <functional>
#include <string>

#include "Win32Common.h"

namespace tn {

struct RdpConnection {
    std::string host;
    int port = 3389;
    std::string user;
    bool admin = false;
    bool nla = true;     // Windows' sign-in (CredSSP) before connecting
    std::wstring title;  // the window's, when it is a window of its own
    std::string password;  // a saved one to sign in with, given to Remote Desktop and wiped; empty lets Windows ask
};

class RdpControl {
public:
    // `status` gets lines for the pane (connecting, signed in, why it ended); `ended` is called once, later, after the
    // connection has ended by itself, with Remote Desktop's reason code.
    RdpControl(RdpConnection connection, std::function<void(const std::string&)> status, std::function<void(int)> ended);
    ~RdpControl();
    RdpControl(const RdpControl&) = delete;
    RdpControl& operator=(const RdpControl&) = delete;

    // Makes the window and the control, and connects shortly after (once the window has its size in the pane). False
    // with why if the control can't be made.
    bool Start(HWND over, std::string& error);
    HWND window() const { return hwnd_; }
    bool connected() const { return connected_; }

    // Controls whose tab closed while one of Remote Desktop's questions (such as the certificate's) was up are torn
    // down later, once the question has gone, as Remote Desktop carries on in them after it. Whether any are waiting
    // (the plugin isn't unloaded meanwhile), and tearing them down now (at Unload, as a last resort).
    static bool ClosingPending();
    static void FinishClosing();

private:
    class Site;
    struct Leftover;
    static void TearDown(IUnknown* control, Site* site, HWND hwnd);
    static void Leave(IUnknown* control, Site* site, HWND hwnd);
    static void CALLBACK LeftoverTimer(HWND hwnd, UINT, UINT_PTR id, DWORD);
    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT OnMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void Connect();
    void FitControl();
    void UpdateResolution();
    void OnEvent(long dispid, DISPPARAMS* params);
    void Shutdown();

    RdpConnection connection_;
    std::function<void(const std::string&)> status_;
    std::function<void(int)> ended_;
    HWND hwnd_ = nullptr;
    Site* site_ = nullptr;
    IUnknown* control_ = nullptr;  // the control's IOleObject
    IDispatch* events_ = nullptr;
    DWORD cookie_ = 0;
    bool connected_ = false, connecting_ = false, ending_ = false;
    // While Connect waits in Remote Desktop's own Connect, which can run a message loop (its certificate question) in
    // which the tab is closed and this deleted: the destructor then hands the control and its window to Connect, to
    // tear down (or leave, see ClosingPending) once Remote Desktop's Connect has returned.
    struct InConnect;
    InConnect* inConnect_ = nullptr;
    void StopEvents();
    int sentWidth_ = 0, sentHeight_ = 0;
};

}  // namespace tn
