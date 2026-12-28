// Modeless unified settings dialog: vertical tabs for General, Shortcuts, Plugins, and each loaded plugin's own
// settings tab (API 9).
#pragma once

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Config.h"
#include "MoreSettings.h"
#include "Win32Common.h"
#include <commctrl.h>

namespace tn {

struct DialogSettings {
    std::vector<std::string> order;  // section names, first to last
    bool autoHide = true;
    bool startAtLogin = false;  // Windows' Run key, not settings.json (see Autostart.h)
    bool explorerMenu = false;  // "Open in Termi-nous" in Explorer's menu, in the registry (ShellIntegration.h)
    bool updateAtStart = true;  // "checkForUpdates"
    std::string lastUpdateCheck;  // shown under it: "Updates were last looked for on ..."
    BarMonitor monitor = BarMonitor::Focused;
    std::vector<std::string> hidden;  // section names
    std::map<std::string, KeyChord> keybindings;
    struct PluginCommand {
        std::string action, label;
        KeyChord usual;  // the shortcut it has unless the user says otherwise
    };
    std::vector<PluginCommand> pluginCommands;
    KeyChord globalHotkey, settingsHotkey;
    bool tabKeys = true;  // F1 to F12 with tabMods open the sections
    uint8_t tabMods = 0;

    std::vector<MoreSetting> more;                         // the More Settings page
    std::vector<std::pair<std::string, Json>> moreChanged;  // what was changed there, on Save

    // The plugins, and what to do with them; they act at once rather than on Save.
    struct PluginRow {
        std::string id, name, description, version, problem;
        bool loaded = false, hasSettings = false;
    };
    // One loaded plugin's unified settings tab information (from API 9 GetSettingsTab).
    struct PluginTab {
        std::string pluginId;
        std::string title;
        std::string subtitle;
        std::string details;
        std::vector<std::pair<std::string, std::string>> items;    // (setting, value)
        std::vector<std::pair<std::string, std::string>> actions;  // (actionId, label)
    };
    std::function<std::vector<PluginRow>()> listPlugins;
    std::function<bool(const std::string& id, bool load, std::string& error)> setPluginLoaded;
    std::function<void(const std::string& id, HWND owner)> showPluginSettings;
    std::function<void()> openPluginsFolder;
    std::function<std::vector<PluginTab>()> listPluginTabs;
    std::function<bool(const std::string& pluginId, const std::string& actionId, HWND owner)> runPluginSettingsAction;
    std::function<std::vector<std::string>()> listSections;
    std::function<void()> checkForUpdates;  // the About page's button
};

// Runs Termi-nous as ssh's askpass program: shows what ssh asks (a password, a passphrase, whether to trust a host
// key) and writes the answer to standard output for ssh. Returns the exit code ssh expects.
int RunAskPass(const std::wstring& prompt);

// Asks for one line of text in a small modal box, starting with `value`. False if cancelled.
bool AskForText(HWND owner, const std::wstring& title, const std::wstring& prompt, std::string& value);

class SettingsDialog {
public:
    enum Page { kGeneral, kMore, kShortcuts, kPlugins, kAbout, kPageCount };

    ~SettingsDialog() { Close(); }

    // Opens centered on `monitor`, or brings the open dialog forward, at the given page. `onCapture` is told when the
    // box for pressing a new shortcut gets and loses the focus. `onSave` returns false to keep the dialog open.
    void Show(HMONITOR monitor, Page page, const DialogSettings& initial, std::function<void(bool)> onCapture,
              std::function<bool(HWND, const DialogSettings&)> onSave);
    void Close();
    HWND hwnd() const { return hwnd_; }
    // Handles Ctrl+Tab and Ctrl+Shift+Tab between pages (IsDialogMessage doesn't).
    bool TranslateKey(const MSG& msg);

private:
    static constexpr int kPluginPageIndex = kPageCount;
    static constexpr int kChildPageCount = kPageCount + 1;  // General, More Settings, Shortcuts, Plugins, About, and shared Plugin tab view
    static constexpr int kMaxPluginActions = 5;

    static INT_PTR CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK CaptureProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    static LRESULT CALLBACK FilterProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR self);
    INT_PTR OnMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void OnInit();
    void OnCommand(WORD id, WORD code);
    void OnDrawTabItem(const DRAWITEMSTRUCT* dis);
    HICON LoadIconCached(unsigned resId, bool large);
    HICON IconForTab(int tabIndex);
    void OpenLocalLicense();
    void ShowPage(int tabIndex);
    void RebuildPluginTabs(const std::string& keepPluginId = {});
    void PopulatePluginPage(size_t pluginTabIndex);
    void RunPluginAction(int actionSlot);
    void SelectPluginTabById(const std::string& pluginId);
    void FillOrder(int selected);
    void SyncSections();
    void LabelSections();
    bool IsHidden(const std::string& section) const;
    void SetHidden(int row, bool hidden);
    void MoveSection(int delta);
    void FillShortcuts(const std::string& keepAction = {});
    void LabelShortcuts();
    int SelectedShortcutIndex() const;
    void SetCapturing(bool on);
    void AssignShortcut(int row, KeyChord chord);
    void ResetShortcuts();
    KeyChord ShortcutOf(const std::string& action) const;
    KeyChord DefaultOf(const std::string& action) const;
    void PutShortcut(const std::string& action, const KeyChord& chord);
    void FillMore(const std::string& keepKey = {});
    void ShowMore();  // the setting selected, in the box for its kind
    void EditMore(const std::string& text);
    MoreSetting* SelectedMore();
    std::string MoreText(const MoreSetting& setting) const;
    bool CheckMore();
    void FillPlugins(int selected);
    void TogglePlugin(int row, bool load);
    void UpdateButtons();
    HWND Item(int id) const;
    int SelectedRow(int listId) const;
    int TotalTabCount() const { return kPageCount + static_cast<int>(pluginTabs_.size()); }

    HWND hwnd_ = nullptr;
    HWND pages_[kChildPageCount] = {};
    HFONT boldFont_ = nullptr;
    HFONT titleFont_ = nullptr;
    HIMAGELIST pluginImageList_ = nullptr;
    std::map<unsigned, HICON> iconsSmall_;
    std::map<unsigned, HICON> iconsLarge_;
    HICON appIconLarge_ = nullptr;
    HMONITOR monitor_ = nullptr;
    Page firstPage_ = kGeneral;
    int currentTab_ = 0;
    DialogSettings values_;
    std::vector<std::pair<std::string, std::string>> shortcuts_;  // action id (or @...), label
    std::vector<size_t> visibleShortcuts_;                        // filtered indices into shortcuts_
    std::string shortcutFilter_;
    std::vector<size_t> visibleMore_;          // filtered indices into values_.more
    std::map<std::string, std::string> moreEdited_;  // by key: the text now, where it was changed
    std::vector<DialogSettings::PluginRow> pluginRows_;
    std::vector<DialogSettings::PluginTab> pluginTabs_;
    bool filling_ = false;
    bool capturing_ = false;
    KeyChord pressed_;
    std::function<void(bool)> onCapture_;
    std::function<bool(HWND, const DialogSettings&)> onSave_;
};

}  // namespace tn
