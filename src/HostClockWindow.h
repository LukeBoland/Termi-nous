// The host's clock over a window shown in a pane in place of the terminal (Remote Desktop, VNC, a program's own
// window), which covers what the renderer draws: a small child window of its own, above that one. Like the renderer's
// clock it hides while the mouse is within 100 DIPs of it; the mouse over the other window sends this window nothing,
// so it looks where the cursor is itself, ten times a second.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

#include "Theme.h"

namespace tn {

class HostClockWindow {
public:
    HostClockWindow() = default;
    HostClockWindow(const HostClockWindow&) = delete;
    HostClockWindow& operator=(const HostClockWindow&) = delete;
    ~HostClockWindow();

    // Shows `tz`'s time at the top right of `content` (`parent`'s client pixels), above `over`, the parent's child shown
    // there. `scale` is the parent's DPI scale. Hidden if it doesn't fit there. Called many times a second: it only moves,
    // raises or redraws what has changed.
    void Show(HWND parent, HWND over, const RECT& content, const std::string& tz, bool production, const UiPalette& ui, float scale);
    void Hide();

    HWND hwnd() const { return hwnd_; }
    bool hiddenForMouse() const { return nearMouse_; }

private:
    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void Tick();
    void Paint();
    void MakeFont(float scale);

    HWND hwnd_ = nullptr;
    HWND parent_ = nullptr;
    HFONT font_ = nullptr;
    float fontScale_ = 0.0f;
    std::string tz_;
    std::wstring text_;
    bool production_ = false;
    UiPalette ui_{};
    float scale_ = 1.0f;
    RECT box_{};          // where it goes, in the parent's client pixels
    bool placed_ = false;  // it fits, and is to be shown unless the mouse is near
    bool nearMouse_ = false;
    int64_t minute_ = -1;
};

}  // namespace tn
