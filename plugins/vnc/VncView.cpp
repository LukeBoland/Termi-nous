#include "VncView.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include <wincred.h>
#include <windowsx.h>
#include <ws2tcpip.h>

#include "SecretVault.h"
#include "Utf.h"
#include "GuardedProc.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "advapi32.lib")

namespace tn {

namespace {

constexpr wchar_t kClass[] = L"TermiNousVncSession";
constexpr UINT kMsgWake = WM_APP + 50;  // the connection's thread has something for the window
constexpr UINT kMsgPassword = WM_APP + 51;
constexpr int kTries = 3;  // passwords asked for before giving up

// A small dot: the remote computer draws its own pointer into the screen.
HCURSOR DotCursor(HINSTANCE module) {
    const int w = GetSystemMetrics(SM_CXCURSOR), h = GetSystemMetrics(SM_CYCURSOR);
    const int stride = ((w + 15) / 16) * 2;
    std::vector<BYTE> andMask(static_cast<size_t>(stride) * h, 0xFF), xorMask(static_cast<size_t>(stride) * h, 0);
    const int cx = w / 2, cy = h / 2;
    for (int y = cy - 2; y <= cy + 1; ++y) {
        for (int x = cx - 2; x <= cx + 1; ++x) {
            const size_t at = static_cast<size_t>(y) * stride + x / 8;
            const BYTE bit = static_cast<BYTE>(0x80 >> (x % 8));
            andMask[at] = static_cast<BYTE>(andMask[at] & ~bit);  // drawn
            const bool inner = y >= cy - 1 && y <= cy && x >= cx - 1 && x <= cx;
            if (inner) xorMask[at] = static_cast<BYTE>(xorMask[at] | bit);  // white, with a black edge
        }
    }
    return CreateCursor(module, cx, cy, w, h, andMask.data(), xorMask.data());
}

class SocketReader : public RfbReader {
public:
    explicit SocketReader(SOCKET s) : s_(s) {}
    // A lock to let go of while waiting for the server, so that one stalling in the middle of a message doesn't stop
    // the window, which takes it to paint. Null for none.
    void LetGo(std::unique_lock<std::mutex>* held) { held_ = held; }
    // Waits for more from the server, unless some is already here. False if the connection ended.
    bool Wait() {
        if (have_ > used_) return true;
        char peek = 0;
        return recv(s_, &peek, 1, MSG_PEEK) > 0;
    }
    bool Read(void* data, size_t size) override {
        auto* p = static_cast<char*>(data);
        while (size > 0) {
            if (have_ == used_) {
                if (held_) held_->unlock();
                const int got = recv(s_, buffer_, sizeof(buffer_), 0);
                if (held_) held_->lock();
                if (got <= 0) return false;
                have_ = static_cast<size_t>(got);
                used_ = 0;
            }
            const size_t n = std::min(size, have_ - used_);
            std::memcpy(p, buffer_ + used_, n);
            used_ += n;
            p += n;
            size -= n;
        }
        return true;
    }

private:
    SOCKET s_;
    char buffer_[65536];
    size_t have_ = 0, used_ = 0;
    std::unique_lock<std::mutex>* held_ = nullptr;
};

class ViewWriter : public RfbWriter {
public:
    explicit ViewWriter(std::function<bool(const std::string&)> send) : send_(std::move(send)) {}
    bool Write(const void* data, size_t size) override { return send_(std::string(static_cast<const char*>(data), size)); }

private:
    std::function<bool(const std::string&)> send_;
};

bool SavedPassword(const std::wstring& target, std::string& password) {
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &cred)) return false;
    password.assign(reinterpret_cast<const char*>(cred->CredentialBlob), cred->CredentialBlobSize);
    SecureZeroMemory(cred->CredentialBlob, cred->CredentialBlobSize);
    CredFree(cred);
    return true;
}

void SavePassword(const std::wstring& target, const std::string& password) {
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<wchar_t*>(target.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(password.size());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(password.data()));
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    cred.UserName = const_cast<wchar_t*>(L"VNC");
    CredWriteW(&cred, 0);
}

}  // namespace

std::wstring VncView::CredentialTarget(const std::string& host, int port) {
    return Utf8ToWide("Termi-nous VNC " + host + ":" + std::to_string(port));
}

VncView::VncView(VncConnection connection, std::function<void(const std::string&)> status,
                 std::function<void(int)> ended, AskPassword askPassword)
    : connection_(std::move(connection)), status_(std::move(status)), ended_(std::move(ended)),
      askPassword_(std::move(askPassword)) {}

VncView::~VncView() {
    Shutdown();
    SecureZeroMemory(connection_.fromSecret.data(), connection_.fromSecret.size());
}

bool VncView::Start(HWND over, std::string& error) {
    HINSTANCE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&VncView::Proc), &module);
    WNDCLASSEXW wc{sizeof(wc)};
    if (!GetClassInfoExW(module, kClass, &wc)) {
        wc = WNDCLASSEXW{sizeof(wc)};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = GuardedWindowProc<Proc>;
        wc.hInstance = module;
        wc.hbrBackground = nullptr;  // painted whole
        wc.lpszClassName = kClass;
        RegisterClassExW(&wc);
    }
    owner_ = over;
    cursor_ = DotCursor(module);
    RECT around{};
    GetWindowRect(over, &around);
    hwnd_ = CreateWindowExW(0, kClass, connection_.title.c_str(), WS_OVERLAPPEDWINDOW, around.left + 40, around.top + 40,
                            std::max(640L, around.right - around.left - 80), std::max(400L, around.bottom - around.top - 80),
                            nullptr, nullptr, module, this);
    if (!hwnd_) {
        error = "Its window couldn't be made.";
        return false;
    }
    WSADATA wsa;
    wsaStarted_ = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    thread_ = std::thread([this] {
        std::string why;
        if (Guarded("A VNC session", [&] { Run(); }, &why) || stopping_) return;
        live_ = false;
        CloseSocket();
        Guarded("Telling about an error", [&] { Status("Disconnected because of an unexpected error: " + why); });
        {
            std::lock_guard<std::mutex> hold(lock_);
            endCode_ = 1;
        }
        Post(kMsgWake);
    });
    return true;
}

// --- The connection's thread

void VncView::Post(UINT msg) {
    if (hwnd_) PostMessageW(hwnd_, msg, 0, 0);
}

void VncView::Status(const std::string& text) {
    {
        std::lock_guard<std::mutex> hold(lock_);
        statusLines_.push_back(text);
    }
    Post(kMsgWake);
}

bool VncView::Send(const std::string& bytes) {
    std::lock_guard<std::mutex> hold(sendLock_);
    if (socket_ == INVALID_SOCKET) return false;
    size_t sent = 0;
    while (sent < bytes.size()) {
        const int n = send(socket_, bytes.data() + sent, static_cast<int>(bytes.size() - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

// On the connection's thread, or once it has ended: its reader holds the socket's value, which, closed under it, could
// be another socket's by its next recv.
void VncView::CloseSocket() {
    std::lock_guard<std::mutex> hold(sendLock_);
    if (socket_ != INVALID_SOCKET) {
        shutdown(socket_, SD_BOTH);
        closesocket(socket_);
        socket_ = INVALID_SOCKET;
    }
}

// From other threads: ends the connection without closing the socket. A recv under way is cancelled and later ones
// fail, so the connection's thread finishes and closes it.
void VncView::Disconnect() {
    std::lock_guard<std::mutex> hold(sendLock_);
    if (socket_ != INVALID_SOCKET) {
        shutdown(socket_, SD_BOTH);
        CancelIoEx(reinterpret_cast<HANDLE>(socket_), nullptr);
    }
}

bool VncView::Connect(std::string& error) {
    std::string host = connection_.host;
    if (!host.empty() && host.front() == '[') host = host.substr(1, host.size() - 2);
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* found = nullptr;
    if (getaddrinfo(host.c_str(), std::to_string(connection_.port).c_str(), &hints, &found) != 0 || !found) {
        error = "The computer " + connection_.host + " wasn't found.";
        return false;
    }
    int lastError = 0;
    for (addrinfo* a = found; a && !stopping_; a = a->ai_next) {
        SOCKET s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        {
            std::lock_guard<std::mutex> hold(sendLock_);
            socket_ = s;
        }
        if (connect(s, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0) {
            const BOOL on = TRUE;
            setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
            freeaddrinfo(found);
            return true;
        }
        lastError = WSAGetLastError();
        CloseSocket();
    }
    freeaddrinfo(found);
    error = lastError == WSAECONNREFUSED ? "Nothing is listening on " + connection_.host + " port " +
                                               std::to_string(connection_.port) + " (is the VNC server running?)."
            : lastError == WSAETIMEDOUT  ? "The computer didn't answer."
                                         : "The connection couldn't be made.";
    return false;
}

bool VncView::RequestPassword(bool retry, std::string& password, bool& remember) {
    std::unique_lock<std::mutex> hold(lock_);
    passwordWanted_ = true;
    passwordRetry_ = retry;
    passwordAnswered_ = false;
    hold.unlock();
    Post(kMsgPassword);
    hold.lock();
    answered_.wait(hold, [this] { return passwordAnswered_ || stopping_; });
    passwordWanted_ = false;
    if (stopping_ || !passwordGiven_) {
        SecureZeroMemory(password_.data(), password_.size());
        password_.clear();
        return false;
    }
    password = std::move(password_);
    password_.clear();
    remember = passwordRemember_;
    return true;
}

void VncView::Run() {
    const std::string address = connection_.host + ":" + std::to_string(connection_.port);
    const std::wstring target = CredentialTarget(connection_.host, connection_.port);
    std::string error;
    int code = 1;  // 0 for an ordinary end: the server closing a session, or the password box cancelled
    bool useSaved = true, useFrom = !connection_.passwordFrom.empty(), finished = false;
    for (int attempt = 0; attempt < kTries && !stopping_ && !finished; ++attempt) {
        Status("Connecting to " + address + "...");
        if (!Connect(error)) break;
        SocketReader reader(socket_);
        ViewWriter writer([this](const std::string& bytes) { return Send(bytes); });
        std::string password;
        bool remember = false, fromSaved = false, fromRef = false;
        RfbServerInfo info;
        const auto result = RfbHandshake(
            reader, writer,
            [&](std::string& secret) {
                // The host's own saved password first, then one remembered here, then the box.
                if (useFrom) {
                    if (!connection_.fromSecret.empty()) {
                        secret = connection_.fromSecret;
                        fromRef = true;
                        return true;
                    }
                    Status(connection_.fromProblem.empty() ? "There is no saved password " + connection_.passwordFrom + "."
                                                           : connection_.fromProblem);
                    useFrom = false;
                }
                if (useSaved && SavedPassword(target, secret)) {
                    fromSaved = true;
                    return true;
                }
                if (!RequestPassword(attempt > 0, secret, remember)) return false;
                password = secret;
                return true;
            },
            info, error);
        if (result == RfbHandshakeResult::WrongPassword) {
            SecureZeroMemory(password.data(), password.size());
            CloseSocket();
            if (fromRef) {
                Status("The password from " + connection_.passwordFrom + " was refused.");
                useFrom = false;
                --attempt;  // that one wasn't asked for
            } else if (fromSaved) {
                CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0);
                Status("The saved password was refused, so it has been forgotten.");
                useSaved = false;
                --attempt;  // that one wasn't asked for
            } else {
                Status(error);
            }
            error.clear();
            continue;
        }
        if (result != RfbHandshakeResult::Ok) {
            SecureZeroMemory(password.data(), password.size());
            if (result == RfbHandshakeResult::Cancelled) code = 0;
            finished = true;
            break;
        }
        if (remember && !password.empty()) SavePassword(target, password);
        SecureZeroMemory(password.data(), password.size());
        {
            std::lock_guard<std::mutex> hold(lock_);
            screen_.Resize(info.width, info.height);
            zlib_.Reset();
        }
        live_ = true;
        Status("Connected to " + (info.name.empty() ? address : info.name) + " (" + std::to_string(info.width) + " x " +
               std::to_string(info.height) + ")." + (connection_.viewOnly ? " View only." : ""));
        Post(kMsgWake);

        // Screen updates, until the connection ends: each message waited for without the lock, then read and applied
        // to the screen with it (the window takes it only to paint).
        RfbServerEvent event;
        error.clear();
        while (!stopping_) {
            if (!reader.Wait()) break;  // the server closed the connection
            bool ok;
            {
                std::unique_lock<std::mutex> hold(lock_);
                reader.LetGo(&hold);  // only this thread changes the screen, so it is as it was afterwards
                ok = RfbReadServerMessage(reader, screen_, event, error, &zlib_);
                if (ok && event.type == RfbServerEvent::CutText) serverClipboard_.push_back(event.cutText);
                reader.LetGo(nullptr);
            }
            if (!ok) break;
            if (event.type == RfbServerEvent::Update) {
                int w, h;
                {
                    std::lock_guard<std::mutex> hold(lock_);
                    w = screen_.width;
                    h = screen_.height;
                }
                if (!Send(RfbUpdateRequest(true, 0, 0, w, h))) break;
                if (!repaintPosted_.exchange(true)) Post(kMsgWake);
            } else if (event.type == RfbServerEvent::CutText) {
                Post(kMsgWake);
            } else if (event.type == RfbServerEvent::Bell) {
                MessageBeep(MB_OK);
            }
        }
        live_ = false;
        if (error == "The connection ended.") error.clear();  // in the middle of a message: still just closed
        code = error.empty() ? 0 : 1;
        finished = true;
    }
    if (!finished && !stopping_ && error.empty()) error = "The password was refused " + std::to_string(kTries) + " times.";
    CloseSocket();
    if (!stopping_) {
        if (code != 0 && !error.empty()) LogError("VNC to " + address, error);
        Status(error.empty() ? "Disconnected." : "Disconnected: " + error);
        std::lock_guard<std::mutex> hold(lock_);
        endCode_ = code;
    }
    Post(kMsgWake);
}

// --- The window's thread

RECT VncView::Placement() const {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    if (screen_.width <= 0 || screen_.height <= 0 || rc.right <= 0 || rc.bottom <= 0) return RECT{};
    // Fitted, keeping its shape, and never drawn bigger than it is unless the pane is.
    const double scale = std::min(static_cast<double>(rc.right) / screen_.width, static_cast<double>(rc.bottom) / screen_.height);
    const int w = std::max(1, static_cast<int>(screen_.width * scale)), h = std::max(1, static_cast<int>(screen_.height * scale));
    const int x = (rc.right - w) / 2, y = (rc.bottom - h) / 2;
    return RECT{x, y, x + w, y + h};
}

bool VncView::ToScreen(int x, int y, int& sx, int& sy) const {
    std::lock_guard<std::mutex> hold(lock_);
    const RECT r = Placement();
    if (r.right <= r.left || r.bottom <= r.top) return false;
    sx = std::clamp(static_cast<int>((static_cast<long long>(x) - r.left) * screen_.width / (r.right - r.left)), 0, screen_.width - 1);
    sy = std::clamp(static_cast<int>((static_cast<long long>(y) - r.top) * screen_.height / (r.bottom - r.top)), 0, screen_.height - 1);
    return true;
}

void VncView::Paint() {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd_, &ps);
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    {
        std::lock_guard<std::mutex> hold(lock_);
        const RECT r = Placement();
        if (r.right > r.left) {
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
            bi.bmiHeader.biWidth = screen_.width;
            bi.bmiHeader.biHeight = -screen_.height;  // top row first
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            const int w = r.right - r.left, h = r.bottom - r.top;
            if (w == screen_.width && h == screen_.height) {
                SetDIBitsToDevice(dc, r.left, r.top, static_cast<DWORD>(w), static_cast<DWORD>(h), 0, 0, 0,
                                  static_cast<UINT>(screen_.height), screen_.pixels.data(), &bi, DIB_RGB_COLORS);
            } else {
                SetStretchBltMode(dc, HALFTONE);
                SetBrushOrgEx(dc, 0, 0, nullptr);
                StretchDIBits(dc, r.left, r.top, w, h, 0, 0, screen_.width, screen_.height, screen_.pixels.data(), &bi,
                              DIB_RGB_COLORS, SRCCOPY);
            }
            // The bands around it.
            HBRUSH black = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
            const RECT bands[] = {{0, 0, rc.right, r.top}, {0, r.bottom, rc.right, rc.bottom}, {0, r.top, r.left, r.bottom},
                                  {r.right, r.top, rc.right, r.bottom}};
            for (const RECT& b : bands)
                if (b.right > b.left && b.bottom > b.top) FillRect(dc, &b, black);
        } else {
            FillRect(dc, &rc, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        }
    }
    EndPaint(hwnd_, &ps);
}

void VncView::Pointer(int x, int y, int extraButtons) {
    if (connection_.viewOnly || !live_) return;
    int sx = 0, sy = 0;
    if (!ToScreen(x, y, sx, sy)) return;
    Send(RfbPointerEvent(buttons_ | extraButtons, sx, sy));
    if (extraButtons) Send(RfbPointerEvent(buttons_, sx, sy));  // the wheel: pressed and let go
}

void VncView::Key(UINT msg, WPARAM vk, LPARAM lParam) {
    if (connection_.viewOnly || !live_) return;
    const bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
    const bool extended = (lParam & (1 << 24)) != 0;
    const UINT scan = (lParam >> 16) & 0xFF;
    WPARAM key = vk;
    if (vk == VK_SHIFT) key = MapVirtualKeyW(scan, MAPVK_VSC_TO_VK_EX);
    else if (vk == VK_CONTROL) key = extended ? VK_RCONTROL : VK_LCONTROL;
    else if (vk == VK_MENU) key = extended ? VK_RMENU : VK_LMENU;
    if (!down) {
        if (afterDead_ && key == afterDead_) {  // its characters have come
            afterDead_ = 0;
            deadKey_ = false;
            return;
        }
        const auto it = keysDown_.find(key);
        if (it == keysDown_.end()) return;
        Send(RfbKeyEvent(false, it->second));
        keysDown_.erase(it);
        return;
    }
    uint32_t keysym = KeysymForVirtualKey(static_cast<unsigned>(key), extended);
    if (keysym == 0 && deadKey_) {
        // After a dead key (such as ´ on many European layouts), Windows composes the character (é) and sends it as
        // WM_CHAR, or both characters (´x) when they don't combine: those go. Nothing for this key, down or up.
        afterDead_ = key;
        return;
    }
    if (keysym == 0) {
        // A character key: the character it makes with Shift (and Caps Lock) as they are, Ctrl and Alt left out, so
        // that Ctrl+C is Control and "c". With Ctrl and Alt both down (AltGr), the character AltGr makes, if any.
        BYTE state[256] = {};
        GetKeyboardState(state);
        const HKL layout = GetKeyboardLayout(0);
        wchar_t chars[4] = {};
        const bool altGr = (state[VK_CONTROL] & 0x80) && (state[VK_MENU] & 0x80);
        int n = 0;
        if (altGr) {
            n = ToUnicodeEx(static_cast<UINT>(key), scan, state, chars, 4, 0x4, layout);
            if (n == 1 && chars[0] >= 0x20) {
                // Ctrl and Alt let go there first, or the remote computer would take it for a shortcut.
                for (auto it = keysDown_.begin(); it != keysDown_.end();) {
                    if (it->first == VK_LCONTROL || it->first == VK_RCONTROL || it->first == VK_LMENU || it->first == VK_RMENU) {
                        Send(RfbKeyEvent(false, it->second));
                        it = keysDown_.erase(it);
                    } else {
                        ++it;
                    }
                }
            } else {
                n = 0;
            }
        }
        if (n != 1) {
            for (int k : {VK_CONTROL, VK_LCONTROL, VK_RCONTROL, VK_MENU, VK_LMENU, VK_RMENU}) state[k] = 0;
            n = ToUnicodeEx(static_cast<UINT>(key), scan, state, chars, 4, 0x4, layout);
        }
        if (n != 1) return;  // dead keys and the like
        keysym = KeysymForChar(chars[0]);
        if (keysym == 0) return;
    }
    if (const auto it = keysDown_.find(key); it != keysDown_.end()) {
        Send(RfbKeyEvent(true, it->second));  // held down: repeats
        return;
    }
    keysDown_[key] = keysym;
    Send(RfbKeyEvent(true, keysym));
}

void VncView::ReleaseKeys() {
    for (const auto& [vk, keysym] : keysDown_) Send(RfbKeyEvent(false, keysym));
    keysDown_.clear();
    if (buttons_) {
        buttons_ = 0;
        POINT p{};
        GetCursorPos(&p);
        ScreenToClient(hwnd_, &p);
        Pointer(p.x, p.y);
    }
}

void VncView::SendClipboard() {
    if (connection_.viewOnly || !live_ || GetClipboardOwner() == hwnd_) return;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(hwnd_)) return;
    std::wstring text;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* p = static_cast<const wchar_t*>(GlobalLock(data))) {
            text = p;
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    if (!text.empty() && text.size() < (1u << 20)) Send(RfbClientCutText(Utf16ToRfbText(text)));
}

void VncView::TakeServerClipboard(const std::string& latin1) {
    // View only means nothing passes between the computers either way: what the other computer copies doesn't land on
    // this one's clipboard, where it could be pasted into a terminal unseen.
    if (connection_.viewOnly) return;
    const std::wstring text = RfbTextToUtf16(latin1);
    if (!OpenClipboard(hwnd_)) return;
    EmptyClipboard();
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t))) {
        if (auto* p = static_cast<wchar_t*>(GlobalLock(mem))) {
            std::copy(text.begin(), text.end(), p);
            p[text.size()] = 0;
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

void VncView::SendCtrlAltDel() {
    if (connection_.viewOnly || !live_) return;
    Send(RfbKeyEvent(true, 0xFFE3) + RfbKeyEvent(true, 0xFFE9) + RfbKeyEvent(true, 0xFFFF) + RfbKeyEvent(false, 0xFFFF) +
         RfbKeyEvent(false, 0xFFE9) + RfbKeyEvent(false, 0xFFE3));
}

LRESULT CALLBACK VncView::Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<VncView*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    }
    auto* self = reinterpret_cast<VncView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_ == hwnd) return self->OnMessage(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT VncView::OnMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: Paint(); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_SIZE: InvalidateRect(hwnd_, nullptr, FALSE); return 0;
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                SetCursor(live_ && cursor_ ? cursor_ : LoadCursorW(nullptr, IDC_ARROW));
                return TRUE;
            }
            break;
        case kMsgWake: {
            repaintPosted_ = false;
            std::deque<std::string> lines, clips;
            int ended = -1;
            {
                std::lock_guard<std::mutex> hold(lock_);
                lines.swap(statusLines_);
                clips.swap(serverClipboard_);
                ended = endCode_;
                endCode_ = -1;
            }
            for (const std::string& line : lines) status_(line);
            for (const std::string& clip : clips) TakeServerClipboard(clip);
            if (live_ && !listening_ && !connection_.viewOnly) listening_ = AddClipboardFormatListener(hwnd_) != FALSE;
            InvalidateRect(hwnd_, nullptr, FALSE);
            if (ended >= 0 && ended_) {
                auto done = std::move(ended_);
                ended_ = nullptr;
                done(ended);
            }
            return 0;
        }
        case kMsgPassword: {
            bool retry;
            {
                std::lock_guard<std::mutex> hold(lock_);
                if (!passwordWanted_) return 0;
                retry = passwordRetry_;
            }
            std::string password;
            bool remember = false;
            // Owned by Termi-nous's window, not this one's top level: until the pane has taken this window in, that
            // is this (hidden) window itself, and closing the box would then leave nothing active.
            const HWND me = hwnd_;
            HWND owner = owner_ && IsWindow(owner_) ? owner_ : GetAncestor(hwnd_, GA_ROOT);
            const bool given = askPassword_ && askPassword_(owner, connection_.host + ":" + std::to_string(connection_.port),
                                                            retry, password, remember);
            if (!IsWindow(me)) {  // the pane was closed while it asked, and this went with it
                SecureZeroMemory(password.data(), password.size());
                return 0;
            }
            {
                std::lock_guard<std::mutex> hold(lock_);
                passwordGiven_ = given;
                passwordRemember_ = remember;
                password_ = std::move(password);
                passwordAnswered_ = true;
            }
            SecureZeroMemory(password.data(), password.size());
            if (owner && IsWindowVisible(owner)) SetForegroundWindow(owner);
            answered_.notify_all();
            return 0;
        }
        case WM_CLIPBOARDUPDATE: SendClipboard(); return 0;
        case WM_MOUSEMOVE: Pointer(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)); return 0;
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
        case WM_LBUTTONUP: case WM_MBUTTONUP: case WM_RBUTTONUP: {
            if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_MBUTTONDOWN || msg == WM_MBUTTONDBLCLK ||
                msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK) {
                SetFocus(hwnd_);
                SetCapture(hwnd_);
            }
            buttons_ = ((wParam & MK_LBUTTON) ? 1 : 0) | ((wParam & MK_MBUTTON) ? 2 : 0) | ((wParam & MK_RBUTTON) ? 4 : 0);
            if (!buttons_ && GetCapture() == hwnd_) ReleaseCapture();
            Pointer(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd_, &p);
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            for (int steps = std::max(1, std::abs(delta) / WHEEL_DELTA); steps > 0; --steps)
                Pointer(p.x, p.y, delta > 0 ? 8 : 16);
            return 0;
        }
        case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP:
            Key(msg, wParam, lParam);
            return 0;
        case WM_DEADCHAR: case WM_SYSDEADCHAR:
            deadKey_ = true;
            return 0;
        case WM_CHAR: case WM_SYSCHAR:
            // The character a dead key and the key after it made (or the dead key's own, after a space or a key it
            // doesn't combine with), pressed and let go at once.
            if (deadKey_ && afterDead_) {
                if (!connection_.viewOnly && live_) {
                    if (const uint32_t keysym = KeysymForChar(static_cast<char32_t>(wParam)))
                        Send(RfbKeyEvent(true, keysym) + RfbKeyEvent(false, keysym));
                }
            }
            return 0;
        case WM_KILLFOCUS:
            deadKey_ = false;
            afterDead_ = 0;
            ReleaseKeys();
            return 0;
        case WM_CLOSE:
            // Popped out and closed: disconnect, as the tab closing would.
            stopping_ = true;
            Disconnect();
            {
                std::lock_guard<std::mutex> hold(lock_);
                endCode_ = 0;
                statusLines_.push_back("Disconnected.");
            }
            answered_.notify_all();
            PostMessageW(hwnd_, kMsgWake, 0, 0);
            return 0;
        default: break;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

void VncView::Shutdown() {
    stopping_ = true;
    status_ = [](const std::string&) {};
    ended_ = nullptr;
    answered_.notify_all();
    if (thread_.joinable()) {
        // Again until the thread has ended: a cancel can come just before a recv starts.
        do {
            Disconnect();
            answered_.notify_all();
        } while (WaitForSingleObject(thread_.native_handle(), 20) == WAIT_TIMEOUT);
        thread_.join();
    }
    CloseSocket();
    if (hwnd_) {
        if (listening_) RemoveClipboardFormatListener(hwnd_);
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (cursor_) {
        DestroyCursor(cursor_);
        cursor_ = nullptr;
    }
    if (wsaStarted_) WSACleanup();
    wsaStarted_ = false;
}

}  // namespace tn
