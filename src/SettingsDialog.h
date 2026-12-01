// Modeless settings dialog: the tab bar (section order, auto-hide, monitor) and the SSH and telnet hosts.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "Config.h"
#include "Win32Common.h"

namespace tn {

struct DialogSettings {
    std::vector<std::string> order;  // section names, first to last
    bool autoHide = true;
    BarMonitor monitor = BarMonitor::Focused;
    std::vector<Host> hosts;
};

class SettingsDialog {
public:
    enum Page { kGeneral, kHosts, kPageCount };

    ~SettingsDialog() { Close(); }

    // Opens centered on `monitor`, or brings the open dialog forward, at the given page. `describe` gives a row's text
    // for its position and section name. `onSave` returns false to keep the dialog open.
    void Show(HMONITOR monitor, Page page, const DialogSettings& initial,
              std::function<std::wstring(size_t, const std::string&)> describe,
              std::function<bool(HWND, const DialogSettings&)> onSave);
    void Close();
    HWND hwnd() const { return hwnd_; }

private:
    static INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    INT_PTR OnMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void OnInit();
    void OnCommand(WORD id, WORD code);
    void ShowPage(int page);
    HWND Item(int id) const;  // a control on any page
    void FillOrder(int selected);
    void MoveSection(int delta);
    void FillHosts(int selected);
    int SelectedHost() const;
    void EditHost(int index);  // -1 adds one
    void RemoveHost();
    void UpdateButtons();

    HWND hwnd_ = nullptr;
    HWND pages_[kPageCount] = {};
    HMONITOR monitor_ = nullptr;
    int firstPage_ = kGeneral;
    DialogSettings values_;
    std::function<std::wstring(size_t, const std::string&)> describe_;
    std::function<bool(HWND, const DialogSettings&)> onSave_;
};

}  // namespace tn
