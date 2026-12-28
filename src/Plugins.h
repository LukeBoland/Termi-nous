// Loading and unloading plugin DLLs, and gathering what they add: sections, profiles, menu rows, commands, tab bar
// marks, a side panel and sessions of their own. See include/TermiNousPlugin.h.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "../include/TermiNousPlugin.h"
#include "Config.h"
#include "HostLookup.h"
#include "Session.h"
#include "Win32Common.h"

namespace tn {

// What the plugins need from the program around them; AppWindow provides it.
class PluginHost {
public:
    virtual ~PluginHost() = default;
    virtual HWND MainWindow() = 0;
    virtual HMONITOR ActiveMonitorForPlugins() = 0;
    virtual std::string Theme() = 0;
    virtual void ShowBanner(const std::string& text, int milliseconds) = 0;
    virtual void ShowErrorBannerFor(const std::string& text, int milliseconds, const std::string& helpFile, const std::string& section) = 0;
    virtual void ShowHelp(const std::string& helpFile, const std::string& section) = 0;
    virtual void PluginContributionsChanged() = 0;  // sections, profiles, menus or commands
    virtual void PluginMarksChanged() = 0;          // tab bar marks or the side panel
    // The active session, as plugins see it; false if there is none.
    struct ActiveSession {
        std::string pluginId, profileId, profileName, kind, commandLine, workingDirectory, title;
        void* sessionContext = nullptr;
        uint64_t sessionId = 0;
        bool production = false;
        std::string timezone;
    };
    virtual bool ActiveSessionForPlugins(ActiveSession& out) = 0;
    // Any open session, by its id (API 4): its state, typing into it alone, and its text. False if it has closed.
    struct SessionState {
        std::string profileName, kind, workingDirectory, title;
        bool alive = false, shellIntegration = false, broadcast = false;
        uint32_t prompts = 0;
        int lastExitCode = -1;
        int atPrompt = -1;
    };
    virtual bool SessionStateForPlugins(uint64_t sessionId, SessionState& out) = 0;
    virtual bool TypeIntoSession(uint64_t sessionId, const std::string& text, bool pressEnter) = 0;
    // A key (vk, TN_KEY_* mods) pressed in that session alone, or `text` typed there as keystrokes.
    virtual bool SendKeyToSession(uint64_t sessionId, unsigned vk, unsigned mods, const std::string& text) = 0;
    virtual bool SessionTextOfForPlugins(uint64_t sessionId, int what, std::string& text, int& which) = 0;
    virtual void OpenPluginProfile(const std::string& pluginId, const std::string& profileId, const std::string& variant) = 0;
    virtual void OpenPluginProfileElevated(const std::string& pluginId, const std::string& profileId) = 0;
    virtual bool TypeIntoActiveSession(const std::string& text, bool pressEnter) = 0;
    virtual void OpenShellIn(const std::string& folder) = 0;
    virtual bool TypeSecretIntoActiveSession(const char* secret, bool pressEnter, std::string& why) = 0;
    virtual void EmbeddedWindowsChanged() = 0;  // a session's embedded window came or went
    // Text of the active session (TN_TEXT_*): false if there is none; `which` says what was read.
    virtual bool SessionTextForPlugins(int what, std::string& text, int& which) = 0;
};

class PluginManager {
public:
    struct Entry {
        std::string id, name, description, version;
        std::wstring path;
        bool loaded = false;
        bool hasSettings = false;
        std::string problem;  // why it couldn't be loaded
    };
    struct Section {
        std::string pluginId, name, emptyHint;
        uint32_t color = 0;
    };
    struct MenuItem {
        std::string pluginId, id, label, badge;
    };
    struct Command {
        std::string pluginId, id, label, shortcut;
        std::string action() const { return pluginId + "." + id; }
    };
    struct BarMark {
        std::string pluginId, id, label;
        uint32_t color = 0;
    };
    struct SidePanel {
        std::string pluginId;
        HWND hwnd = nullptr;
        int width = 0;
    };
    struct SettingsTab {
        std::string pluginId;
        std::string title;
        std::string subtitle;
        std::string details;
        std::vector<std::pair<std::string, std::string>> items;    // (setting/label, value)
        std::vector<std::pair<std::string, std::string>> actions;  // (actionId, button label)
    };

    explicit PluginManager(PluginHost& host);
    ~PluginManager();  // unloads them all

    // Called before each step of LoadFolder, for a loading screen: the plugin it is about to read (its file name, while
    // finding them) or load (its name), the step (from 0) and how many steps there are.
    using LoadProgress = std::function<void(const std::string& plugin, size_t step, size_t steps)>;
    // Finds the plugins in `folder` and loads those that aren't in `disabled`.
    void LoadFolder(const std::filesystem::path& folder, const std::set<std::string>& disabled,
                    const LoadProgress& progress = {});
    bool Load(const std::string& id, std::string& error);
    // Whether it may be unloaded now; `why` says why not.
    bool CanUnload(const std::string& id, std::string& why) const;
    // Asks the plugin first; `why` says why not. The caller closes the plugin's own sessions beforehand.
    bool Unload(const std::string& id, std::string& why);
    void UnloadAll();
    const std::vector<Entry>& plugins() const { return entries_; }
    const Entry* Find(const std::string& id) const;

    // What the loaded plugins add.
    std::vector<Section> Sections() const;
    std::vector<Profile> Profiles() const;
    std::vector<MenuItem> SectionMenu(const std::string& section) const;
    std::vector<MenuItem> Variants(const std::string& pluginId, const std::string& profileId) const;
    // The plugin's say on a variant chosen: false to start nothing, or true with `variant` as what to start with.
    bool VariantChosen(const std::string& pluginId, const std::string& profileId, std::string& variant);
    std::vector<Command> Commands() const;
    void MenuItemChosen(const std::string& pluginId, const std::string& itemId);
    bool RunCommand(const std::string& action);  // "plugin.command"
    bool InvokePluginAction(const std::string& pluginId, const std::string& actionId, const std::string& payload,
                            std::string& error);
    // A plugin's file search (API 6) for `query`: true with its matches (full paths, UTF-8, and whether each is a
    // folder) and its name when one answered; false to use the built-in search.
    bool SearchFiles(const std::string& query, unsigned maxResults,
                     std::vector<std::pair<std::string, bool>>& matches, std::string& provider);
    // Name of the active plugin file-search provider (e.g. "Everything"), or empty when built-in search is in charge.
    std::string SearchProvider() const;
    // Saved passwords (API 7). ListSecrets: what the plugins can read, as (reference, label). ReadSavedPassword: the
    // one `ref` names, from Credential Manager (vault:, cred:) or the plugin that has it; false with why.
    // ChooseSavedPassword: the box for choosing one; false if cancelled.
    std::vector<std::pair<std::string, std::string>> ListSecrets() const;
    bool CanListSecrets() const;  // whether a plugin that reads password managers is loaded
    std::vector<std::pair<std::string, std::string>> ListSaveTargets() const;
    bool SaveSecretToTarget(const std::string& targetId, const std::string& title, const std::string& username,
                            const std::string& secret, HWND owner, std::string& refOut, std::string& why) const;
    bool ReadSavedPassword(const std::string& ref, const std::string& purpose, HWND owner, std::string& secret,
                           std::string& why) const;
    bool ChooseSavedPassword(HWND owner, std::string& ref) const;
    void ShowSettings(const std::string& pluginId, HWND owner);
    bool GetSettingsTab(const std::string& pluginId, SettingsTab& out) const;
    std::vector<SettingsTab> SettingsTabs() const;
    bool RunSettingsAction(const std::string& pluginId, const std::string& actionId, HWND owner);
    void BarMarkClicked(const std::string& pluginId, const std::string& markId);
    void SettingsChanged();
    bool IsLoaded(const std::string& id) const { return LoadedModule(id) != nullptr; }
    // SaveHost (HostLookup.h), written to settings.json, with the plugins that see a difference told.
    bool SaveHostRecord(const HostRecord* before, const HostRecord* after, std::string& error);
    // The host lookup list (API 13): writes `changes`, then has the plugins whose hosts they change read them again, but
    // for `except`, which knows.
    bool SaveHostChanges(const Json& before, const std::vector<std::pair<std::string, Json>>& changes,
                         const std::string& except, std::string& error);

    const std::vector<BarMark>& marks() const { return marks_; }
    // The side panel shown: the latest one set. Panels set before it wait, hidden, until it goes.
    const SidePanel& sidePanel() const {
        static const SidePanel none;
        return sidePanels_.empty() ? none : sidePanels_.back();
    }
    const std::set<HWND>& dialogs() const { return dialogs_; }

    // A session of a TN_PROFILE_PLUGIN_SESSION profile, for PaneSession.
    std::unique_ptr<ISession> CreateSession(const Profile& profile, std::function<void(const char*, size_t)> onData,
                                            std::function<void(int)> onExit);

private:
    struct Module;
    Module* LoadedModule(const std::string& id) const;
    static TnHostApi MakeApi(PluginManager* self);
    void Forget(const std::string& id);  // its marks, panel and dialogs

    PluginHost& host_;
    std::vector<Entry> entries_;
    std::map<std::string, std::unique_ptr<Module>> modules_;  // loaded ones
    TnHostApi api_{};
    std::vector<BarMark> marks_;
    std::vector<SidePanel> sidePanels_;
    void SetSidePanel(const std::string& pluginId, HWND hwnd, int width);
    std::set<HWND> dialogs_;
};

}  // namespace tn
