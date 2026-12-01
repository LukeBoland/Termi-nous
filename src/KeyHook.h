// Low-level keyboard hook for shortcuts that RegisterHotKey cannot claim because Windows or another program already
// holds them (for example Win+F1 and Win+`).
#pragma once

#include <thread>
#include <vector>

#include "Config.h"
#include "Win32Common.h"

namespace tn {

struct HookedHotkey {
    KeyChord chord;
    int id = 0;
};

class KeyHook {
public:
    ~KeyHook() { Stop(); }

    // Posts WM_APP_HOTKEY with the hotkey's id in wParam to hwnd. Replaces any earlier hotkeys; with none, no hook is
    // installed. Returns false if the hook could not be installed.
    bool Start(HWND hwnd, const std::vector<HookedHotkey>& hotkeys);
    void Stop();

private:
    static LRESULT CALLBACK HookProc(int code, WPARAM wParam, LPARAM lParam);
    bool OnKey(const KBDLLHOOKSTRUCT& key, bool down);

    static KeyHook* instance_;  // The hook callback has no user data; one window per process uses this.

    HWND hwnd_ = nullptr;
    std::vector<HookedHotkey> hotkeys_;
    bool swallowed_[256] = {};  // Keys whose press we consumed, so that repeats and the release are consumed too.
    std::thread thread_;
    DWORD threadId_ = 0;
};

}  // namespace tn
