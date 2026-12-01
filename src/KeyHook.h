// Low-level keyboard hook for Windows-key shortcuts that RegisterHotKey cannot claim because Windows or another
// program already holds them (for example Win+F1 and Win+`).
#pragma once

#include <thread>

#include "Config.h"
#include "Win32Common.h"

namespace tn {

class KeyHook {
public:
    ~KeyHook() { Stop(); }

    // Posts WM_APP_HOTKEY to hwnd: wParam 0 for the toggle chord (from anywhere), or 1..12 for F1..F12 with
    // tabMods held (only while hwnd is in the foreground). A chord without a key, or tabMods of 0, is not watched.
    // Returns false if the hook could not be installed.
    bool Start(HWND hwnd, const KeyChord& toggle, uint8_t tabMods);
    void Stop();

private:
    static LRESULT CALLBACK HookProc(int code, WPARAM wParam, LPARAM lParam);
    bool OnKey(const KBDLLHOOKSTRUCT& key, bool down);

    static KeyHook* instance_;  // The hook callback has no user data; one window per process uses this.

    HWND hwnd_ = nullptr;
    KeyChord toggle_;
    uint8_t tabMods_ = 0;
    bool swallowed_[256] = {};  // Keys whose press we consumed, so that repeats and the release are consumed too.
    std::thread thread_;
    DWORD threadId_ = 0;
};

}  // namespace tn
