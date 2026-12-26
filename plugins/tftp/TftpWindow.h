// The TFTP Server window: what to serve and how, starting and stopping, and the transfers so far.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "Help.h"
#include "Tftp.h"
#include "Win32Common.h"

namespace tn {

class TftpWindow {
public:
    ~TftpWindow() { Close(); }

    // Opens on `monitor`, or brings the open window forward. `save` keeps the settings that were started with.
    void Show(HMONITOR monitor, TftpServer& server, const TftpSettings& initial,
              std::function<void(const TftpSettings&)> save);
    void Close();
    void CloseByUser();  // closed by the user: what was set is saved too
    HWND hwnd() const { return hwnd_; }
    // Shows what the server is doing now.
    void Refresh();

    // Told when the window opens (true) and goes (false).
    std::function<void(HWND, bool)> onOpenClose;


private:
    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void OnInit();
    void OnCommand(WORD id, WORD code);
    void StartOrStop();
    void Browse();
    void AllowThroughFirewall();  // or, with a rule there, removes it
    bool FirewallAllows() const;  // a rule for the port in the window
    bool HasRule(const std::wstring& name) const;
    TftpSettings FromControls() const;
    void UpdateControls();

    HWND hwnd_ = nullptr;
    HMONITOR monitor_ = nullptr;
    TftpServer* server_ = nullptr;
    TftpSettings initial_;
    std::function<void(const TftpSettings&)> save_;
    std::vector<std::string> addresses_;  // behind the address list's rows
    std::string problem_;                 // why the last start failed
    HelpAt problemHelp_ = kHelpTrouble;   // and what the Help button opens
    bool firewall_ = false;               // the rule is there
};

}  // namespace tn
