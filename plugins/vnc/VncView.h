// A VNC session in a window of the plugin's own, shown in a pane: the remote screen scaled to fit, the keyboard, mouse
// and clipboard sent to it. The connection runs on a thread of its own; the window, its painting and the password box
// on the window's thread.
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include "Rfb.h"
#include "Win32Common.h"

#include <winsock2.h>

namespace tn {

struct VncConnection {
    std::string host;  // IPv6 in brackets
    int port = 5900;
    bool viewOnly = false;
    std::wstring title;  // the window's, when it is a window of its own
    std::string passwordFrom;  // a saved password to try first ("vault:<name>", "cred:<target>", "bw:<id>"...), or none
    // What it named, read through the host on the window's thread before the view starts (wiped once used), or why not.
    std::string fromSecret, fromProblem;
};

class VncView {
public:
    // Asks for the server's password, on the window's thread: false if cancelled. `remember` starts as whether to
    // offer saving it ticked, and comes back as the choice.
    using AskPassword = std::function<bool(HWND owner, const std::string& address, bool retry, std::string& password,
                                           bool& remember)>;
    // `status` gets lines for the pane (connecting, connected, why it ended); `ended` is called once, after the session
    // has ended by itself, with 0 for an ordinary end.
    VncView(VncConnection connection, std::function<void(const std::string&)> status, std::function<void(int)> ended,
            AskPassword askPassword);
    ~VncView();
    VncView(const VncView&) = delete;
    VncView& operator=(const VncView&) = delete;

    bool Start(HWND over, std::string& error);
    HWND window() const { return hwnd_; }
    void SendCtrlAltDel();

    // Where a server's password is kept in Windows Credential Manager, when it is remembered.
    static std::wstring CredentialTarget(const std::string& host, int port);

private:
    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT OnMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void Run();  // the connection's thread
    bool Connect(std::string& error);
    void CloseSocket();  // on the connection's thread, or after it
    void Disconnect();   // from other threads
    bool Send(const std::string& bytes);
    void Post(UINT msg);
    void Status(const std::string& text);
    bool RequestPassword(bool retry, std::string& password, bool& remember);  // from the connection's thread
    void Paint();
    RECT Placement() const;  // where the screen is drawn in the window
    bool ToScreen(int x, int y, int& sx, int& sy) const;
    void Pointer(int x, int y, int extraButtons = 0);
    void Key(UINT msg, WPARAM vk, LPARAM lParam);
    void ReleaseKeys();
    void SendClipboard();
    void TakeServerClipboard(const std::string& latin1);
    void Shutdown();

    VncConnection connection_;
    std::function<void(const std::string&)> status_;
    std::function<void(int)> ended_;
    AskPassword askPassword_;
    HWND hwnd_ = nullptr;
    HWND owner_ = nullptr;  // Termi-nous's window, which owns the password box
    HCURSOR cursor_ = nullptr;
    std::thread thread_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> live_{false};  // signed in, and the screen known
    bool wsaStarted_ = false;
    std::mutex sendLock_;
    SOCKET socket_ = INVALID_SOCKET;

    // Shared between the threads, under lock_.
    mutable std::mutex lock_;
    RfbScreen screen_;
    Inflater zlib_;  // ZRLE's stream, for the connection
    std::deque<std::string> statusLines_;
    std::deque<std::string> serverClipboard_;
    int endCode_ = -1;
    // The password asked for by the connection's thread.
    std::condition_variable answered_;
    bool passwordWanted_ = false, passwordRetry_ = false, passwordAnswered_ = false, passwordGiven_ = false;
    bool passwordRemember_ = false;
    std::string password_;
    std::atomic<bool> repaintPosted_{false};

    // The window's thread only.
    int buttons_ = 0;
    std::map<WPARAM, uint32_t> keysDown_;  // virtual key to the keysym sent for it
    bool listening_ = false;               // to the clipboard
    bool deadKey_ = false;                 // a dead key was pressed: the next character comes composed, as WM_CHAR
    WPARAM afterDead_ = 0;                 // the key pressed after it, whose characters come as WM_CHAR
};

}  // namespace tn
