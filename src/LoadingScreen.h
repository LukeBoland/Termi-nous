// The loading screen: a small window in the middle of the monitor Termi-nous opens on, saying which plugin is loading
// and how far along it is, while the panel and the tab bar stay hidden until everything is ready. It never takes the
// focus, so typing carries on in the window that had it. Painted at once on each Update (the program's message loop
// hasn't started yet), which also lets Windows see the program is still answering.
#pragma once

#include <windows.h>

#include <cstddef>
#include <string>

#include "Theme.h"

namespace tn {

class LoadingScreen {
public:
    LoadingScreen() = default;
    LoadingScreen(const LoadingScreen&) = delete;
    LoadingScreen& operator=(const LoadingScreen&) = delete;
    ~LoadingScreen();

    // Shown, without taking the focus, in the middle of `monitor`'s work area.
    void Show(HMONITOR monitor, const UiPalette& ui);
    // `text` (e.g. "Loading SSH...") and the bar at step of steps; painted before it returns.
    void Update(const std::wstring& text, size_t step, size_t steps);
    void Close();
    bool shown() const { return hwnd_ != nullptr; }
    HWND hwnd() const { return hwnd_; }

private:
    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void Paint();
    void Pump();

    HWND hwnd_ = nullptr;
    HFONT titleFont_ = nullptr;
    HFONT textFont_ = nullptr;
    UiPalette ui_{};
    float scale_ = 1.0f;
    std::wstring text_;
    size_t step_ = 0;
    size_t steps_ = 0;
};

}  // namespace tn
