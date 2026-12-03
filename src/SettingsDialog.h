// Modeless settings dialog: the tab bar (section order, auto-hide, monitor), the SSH and telnet hosts, SSH tunnels, the
// saved serial port configurations, and the keyboard shortcuts.
#pragma once

#include <functional>
#include <map>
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
    std::vector<SerialPreset> serialPorts;
    std::vector<Tunnel> tunnels;
    std::vector<std::string> hidden;  // section names
    std::map<std::string, KeyChord> keybindings;
    KeyChord globalHotkey, settingsHotkey;
    bool tabKeys = true;  // F1 to F12 with tabMods open the sections
    uint8_t tabMods = 0;

    // The plugins, and what to do with them; they act at once rather than on Save.
    struct PluginRow {
        std::string id, name, description, version, problem;
        bool loaded = false, hasSettings = false;
    };
    std::function<std::vector<PluginRow>()> listPlugins;
    std::function<bool(const std::string& id, bool load, std::string& error)> setPluginLoaded;
    std::function<void(const std::string& id, HWND owner)> showPluginSettings;
    std::function<void()> openPluginsFolder;
};

// Runs Termi-nous as ssh's askpass program: shows what ssh asks (a password, a passphrase, whether to trust a host
// key) and writes the answer to standard output for ssh. Returns the exit code ssh expects.
int RunAskPass(const std::wstring& prompt);

// Asks for one line of text in a small modal box, starting with `value`. False if cancelled.
bool AskForText(HWND owner, const std::wstring& title, const std::wstring& prompt, std::string& value);

class SettingsDialog {
public:
    enum Page { kGeneral, kHosts, kTunnels, kSerial, kShortcuts, kPlugins, kPageCount };

    ~SettingsDialog() { Close(); }

    // Opens centered on `monitor`, or brings the open dialog forward, at the given page. `onCapture` is told when the
    // box for pressing a new shortcut gets and loses the focus. `onSave` returns false to keep the dialog open.
    void Show(HMONITOR monitor, Page page, const DialogSettings& initial, std::function<void(bool)> onCapture,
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
    void LabelSections();
    bool IsHidden(const std::string& section) const;
    void SetHidden(int row, bool hidden);
    static LRESULT CALLBACK CaptureProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    void SetCapturing(bool on);
    void FillShortcuts();
    void LabelShortcuts();
    KeyChord ShortcutOf(const std::string& action) const;
    KeyChord DefaultOf(const std::string& action) const;
    void PutShortcut(const std::string& action, const KeyChord& chord);
    void AssignShortcut(int row, KeyChord chord);
    void ResetShortcuts();
    void FillHosts(int selected);
    void FillSerial(int selected);
    int SelectedRow(int listId) const;  // or -1
    void EditSerial(int index);         // -1 adds one
    void RemoveSerial();
    void EditHost(int index);  // -1 adds one
    void RemoveHost();
    void FillTunnels(int selected);
    void EditTunnel(int index);  // -1 adds one
    void RemoveTunnel();
    void UpdateButtons();
    void FillPlugins(int selected);
    void TogglePlugin(int row, bool load);

    HWND hwnd_ = nullptr;
    HWND pages_[kPageCount] = {};
    HMONITOR monitor_ = nullptr;
    int firstPage_ = kGeneral;
    DialogSettings values_;
    std::vector<DialogSettings::PluginRow> pluginRows_;  // behind the Plugins page's rows
    std::vector<std::pair<std::string, std::string>> shortcuts_;  // rows of the Shortcuts page: action and label
    KeyChord pressed_;
    bool capturing_ = false;
    bool filling_ = false;  // ignore notifications from a list that is being filled
    std::function<void(bool)> onCapture_;
    std::function<bool(HWND, const DialogSettings&)> onSave_;
};

}  // namespace tn
