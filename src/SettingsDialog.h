// Modeless settings dialog for the tab bar: section order, auto-hide and which monitor it sits on.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "Config.h"
#include "Win32Common.h"

namespace tn {

struct BarSettings {
    std::vector<std::string> order;  // section names, first to last
    bool autoHide = true;
    BarMonitor monitor = BarMonitor::Focused;
};

class SettingsDialog {
public:
    ~SettingsDialog() { Close(); }

    // Opens centered on `monitor`, or brings the open dialog forward. `describe` gives a row's text for its position
    // and section name. `onSave` returns false to keep the dialog open.
    void Show(HMONITOR monitor, const BarSettings& initial,
              std::function<std::wstring(size_t, const std::string&)> describe,
              std::function<bool(HWND, const BarSettings&)> onSave);
    void Close();
    HWND hwnd() const { return hwnd_; }

private:
    static INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    INT_PTR OnMessage(UINT msg, WPARAM wParam);
    void FillList(int selected);
    void Move(int delta);
    void UpdateButtons();

    HWND hwnd_ = nullptr;
    HMONITOR monitor_ = nullptr;
    BarSettings values_;
    std::function<std::wstring(size_t, const std::string&)> describe_;
    std::function<bool(HWND, const BarSettings&)> onSave_;
};

}  // namespace tn
