#include "KeyHook.h"

#include <future>
#include <utility>

namespace tn {

KeyHook* KeyHook::instance_ = nullptr;

namespace {

uint8_t HeldModifiers() {
    auto held = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    uint8_t m = 0;
    if (held(VK_CONTROL)) m |= kModCtrl;
    if (held(VK_MENU)) m |= kModAlt;
    if (held(VK_SHIFT)) m |= kModShift;
    if (held(VK_LWIN) || held(VK_RWIN)) m |= kModWin;
    return m;
}

// Windows opens Start when the Windows key is released with no other key seen in between. We consume the real key,
// so send an unassigned one in its place.
void SuppressStartMenu() {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = 0xFF;
    in.ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(1, &in, sizeof(in));
}

}  // namespace

bool KeyHook::Start(HWND hwnd, const KeyChord& toggle, uint8_t tabMods) {
    Stop();
    if (!toggle.valid() && tabMods == 0) return true;
    hwnd_ = hwnd;
    toggle_ = toggle;
    tabMods_ = tabMods;
    for (bool& s : swallowed_) s = false;
    instance_ = this;

    // The hook runs on its own thread: every keystroke in the system waits for it, so a busy UI must not delay it.
    std::promise<bool> ready;
    std::future<bool> installed = ready.get_future();
    thread_ = std::thread([this, ready = std::move(ready)]() mutable {
        threadId_ = GetCurrentThreadId();
        MSG msg{};
        PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);  // Creates the queue that Stop() posts to.
        HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, HookProc, GetModuleHandleW(nullptr), 0);
        ready.set_value(hook != nullptr);
        if (!hook) return;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        }
        UnhookWindowsHookEx(hook);
    });
    bool ok = installed.get();
    if (!ok) Stop();
    return ok;
}

void KeyHook::Stop() {
    if (thread_.joinable()) {
        PostThreadMessageW(threadId_, WM_QUIT, 0, 0);
        thread_.join();
    }
    if (instance_ == this) instance_ = nullptr;
}

LRESULT CALLBACK KeyHook::HookProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && instance_) {
        bool down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
        if (instance_->OnKey(*reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam), down)) return 1;
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

bool KeyHook::OnKey(const KBDLLHOOKSTRUCT& key, bool down) {
    if (key.vkCode >= 256) return false;
    bool& swallowed = swallowed_[key.vkCode];
    if (!down) {
        bool was = swallowed;
        swallowed = false;
        return was;
    }
    if (swallowed) return true;  // Auto-repeat.

    bool isToggle = toggle_.valid() && key.vkCode == toggle_.vk;
    bool isTabKey = tabMods_ != 0 && key.vkCode >= VK_F1 && key.vkCode <= VK_F12;
    if (!isToggle && !isTabKey) return false;

    uint8_t mods = HeldModifiers();
    WPARAM command = 0;
    if (isToggle && mods == toggle_.mods) {
        command = 0;
    } else if (isTabKey && mods == tabMods_ && GetForegroundWindow() == hwnd_) {
        command = key.vkCode - VK_F1 + 1;
    } else {
        return false;
    }
    swallowed = true;
    if (mods & kModWin) SuppressStartMenu();
    PostMessageW(hwnd_, WM_APP_HOTKEY, command, 0);
    return true;
}

}  // namespace tn
