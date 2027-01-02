// Main Win32 application window hosting the multi-tab, split-pane terminal workspace.
#pragma once

#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "AiServers.h"
#include "Accessibility.h"
#include "AgentAccess.h"
#include "Config.h"
#include "DetachedWindow.h"
#include "Help.h"
#include "HelpWindow.h"
#include "HostClockWindow.h"
#include "KeyHook.h"
#include "Renderer.h"
#include "Plugins.h"
#include "SettingsDialog.h"
#include "ShellIntegration.h"
#include "Updater.h"
#include "Win32Common.h"
#include "Workspace.h"

namespace tn {

// A task dialog with command links; the button pressed, or IDCANCEL (AppUpdate.cpp).
int AskWithLinks(HWND owner, const wchar_t* title, const std::wstring& instruction, const std::wstring& content,
                 const std::vector<std::pair<int, std::wstring>>& links, DWORD commonButtons);

class AppWindow : public PluginHost {
public:
    AppWindow() = default;
    ~AppWindow() override;

    // atLogin: started by Windows at sign-in, so it waits in the notification area (a pinned bar shows, the terminal
    // tucked away) instead of coming down.
    // request: a new session asked for on the command line (see ShellIntegration.h), opened after the others.
    bool Create(HINSTANCE hInstance, int nCmdShow, bool atLogin = false, const LaunchRequest& request = {});
    // A new session in a folder or of a profile, asked for on the command line here or of another copy; the panel
    // comes down to show it.
    void OpenLaunchRequest(const LaunchRequest& request);
    int MessageLoop();

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    // Tab and pane lifecycle.
    Tab* ActiveTab();
    PaneSession* ActivePane();
    std::shared_ptr<PaneSession> CreatePaneSession(const Profile& profile, const std::string& overrideCwd = {});
    void CreateNewTab(const Profile& profile, const std::string& contextTitle = {});
    void CreateElevatedTab(ElevatedShell shell, const std::string& target = {});
    void CloseTab(size_t index);
    void CloseActivePane();
    void ClosePane(size_t tabIndex, PaneSession* closing);
    void SplitActivePane(SplitAxis axis, const Profile* profileOverride = nullptr);
    void DuplicateActivePane();
    void FocusDirection(int dx, int dy);
    void FocusNextPane();
    void SwapActivePaneNext();
    void ResizeAllPanesToLayout();
    void ForgetLayout();

    // Detached standalone windows (tabs and panes torn out into resizable top-level windows and merged back).
    DetachedHost MakeDetachedHost();
    void DetachActiveTab();
    void DetachActivePane();
    void ReattachWindow(DetachedWindow* win, bool asPane);
    void ReattachAllWindows();
    void OnDetachedWindowClosed(DetachedWindow* win);

    // Actions & overlays.
    bool ExecuteAction(const std::string& action);
    void OpenOverlay(OverlayMode mode);
    void CloseOverlay();
    void RebuildOverlayItems();
    void ActivateOverlaySelection();

    // Input & clipboard.
    bool HandleKeyDown(UINT vk, LPARAM lParam);
    bool RunShortcut(UINT vk, uint8_t mods);
    bool PluginPaneShortcut(const MSG& msg);
    bool HandleChar(wchar_t ch);
    wchar_t highSurrogate_ = 0;  // the first half of a character WM_CHAR brings in two
    std::string TranslateKeyToVt(UINT vk, uint8_t mods, bool appCursor) const;
    // What a key sends to `pane`'s program: the Kitty protocol's way where it asked for that, else VT (empty for keys
    // typed as characters).
    std::string KeyBytesFor(PaneSession& pane, UINT vk, uint8_t mods) const;
    void SendToActiveOrBroadcast(const std::string& bytes);
    void CopySelectionToClipboard();
    void SetClipboardText(const std::wstring& text);
    void PasteFromClipboard();
    void PasteText(std::wstring text);
    bool CheckPasteSafety(const std::wstring& text) const;

    // Mouse & smart links.
    void OnMouseDown(float x, float y, bool rightButton);
    void OnMouseMove(float x, float y);
    void OnMouseUp(float x, float y);
    bool TryOpenSmartLink(PaneSession* pane, int64_t absLine, int col);
    // Whether the mouse is over a link that Ctrl+Click follows (for the hand cursor and the hint).
    bool LinkHoverAt(float x, float y);
    bool ScreenToCell(PaneSession* pane, const RectF& paneBounds, float x, float y, int64_t& absLineOut,
                      int& colOut) const;
    // The command whose folded output is shown on the row at y, or -1.
    int64_t FoldAt(PaneSession* pane, const RectF& paneBounds, float y) const;
    // For selecting: the nearest boundary between characters, keeping points outside the pane at its edges.
    void ScreenToBoundary(PaneSession* pane, const RectF& paneBounds, float x, float y, int64_t& absLineOut,
                          int& colOut) const;

    // Export, persistence & OS integration.
    // Each pane's text (wrapped lines joined) to a .txt file; with `redact`, what looks like a secret is replaced by
    // [REDACTED] (Secrets.h). Panes without text (remote desktops) are left out.
    void ExportSessionText(bool allSessions, bool redact = false);
    void ToggleSessionRecording();
    void OpenLogsFolder();
    void ExportConnectionBook();
    void ImportConnectionBook();
    void SyncConnectionBooks();
    void ImportIconPack();
    AccessibleSnapshot BuildAccessibilitySnapshot();
    void SaveWorkspaceState() const;
    bool RestoreWorkspaceState();
    // The monitor the saved workspace was on ("monitor" in workspace.json), or empty.
    static std::string SavedWorkspaceMonitor();
    // Adds the tabs of a layout from SerializeWorkspace, after those open, and switches to the layout's active one;
    // how many.
    size_t AddTabsFromLayout(const Json& layout);
    // Named workspaces (workspaces.json).
    Json LoadWorkspaceBook() const;
    bool WriteWorkspaceBook(const Json& book) const;
    void SaveNamedWorkspace(const std::string& typed);
    bool OpenNamedWorkspace(const std::string& name);
    void DeleteNamedWorkspace(const std::string& name);
    // The Jump List's tasks, from the profiles and the workspaces as they are now.
    void RefreshJumpList();
    // A new tab with a line diff of two panes' text (the first's lines red, the second's green).
    void ComparePanes(PaneSession* first, PaneSession* second);
    void CopySelections();
    void CompareSelections();
    std::vector<PaneSession*> PanesWithSelections();
    // A tab with no program behind it, holding a diff of two texts' lines; `what` names them for the message after
    // ("panes", "selections").
    void OpenCompareTab(const std::string& nameA, const std::vector<std::u32string>& linesA, const std::string& nameB,
                        const std::vector<std::u32string>& linesB, const Profile& from, const char* what);
    // Looks (Theme.h): a background picture chosen or taken away, and colour schemes to and from files.
    void ChooseBackgroundImage();
    void ExportColorScheme();
    void ImportColorSchemes();
    std::shared_ptr<PaneSession> RestorePane(const Json& saved);
    bool AgreeToBookCommand(const QuickCommand& task);  // asks before a command from a shared book first runs
    void ApplyWindowBackdrop();
    void ToggleFullscreen();
    void EnsureTrayIcon();
    void ShowTrayMenu();
    void RestorePanelMonitor(const std::string& device);
    void SwitchToTab(size_t index);
    void CycleTab(int direction);
    bool OnKeyMessage(HWND hwnd, WPARAM wParam, LPARAM lParam);

    // Drop-down panel: the screen-level tab bar with the terminal attached, section submenus, hotkeys and settings
    // (TabBar.cpp).
    static LRESULT CALLBACK StaticBarProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT BarProc(UINT msg, WPARAM wParam, LPARAM lParam);
    bool CreateBar(HINSTANCE hInstance);
    void InvalidateBar();
    HMONITOR ActiveMonitor() const;
    bool IsPanelFocused() const;
    bool FollowMonitor();
    void TickPanel();
    void PlacePanel();
    void PlaceBar(int panelWidth, int stripHeight, int hidden);
    void OnPanelSizing(WPARAM edge, RECT* rect) const;
    void OnPanelSized();
    LRESULT HitTestPanel(LPARAM lParam) const;
    void SummonPanel();
    void TakeOutput(PaneSession* pane);
    void DismissPanel();
    void TogglePanel();
    void TogglePanelFromTray();
    void OnBarMouseDown(float x, float y, bool rightButton);
    bool OpenSectionMenu(size_t sectionIndex);
    bool PressSectionKey(size_t key);  // the section F key `key` (0 for F1) was pressed
    void ScrollBar(int direction, bool openMenu);
    void OpenPortMenu(const Profile& profile);
    void ScrollSectionMenu(int rows);
    void CancelSectionMenu();
    void CloseMenuItem(int itemIndex);
    void ApplyHotkeys();
    void ReleaseHotkeys();
    void OnHotkey(int id);
    void OpenSettingsDialog(SettingsDialog::Page page = SettingsDialog::kGeneral);
    void RefreshSections() {
        NumberTabs(tabs_);
        renderState_.sections =
            BuildSections(settings_.profiles, tabs_, settings_.sectionOrder, settings_.hiddenSections, PluginSections());
    }
    // onClick: what a click on it does, as well as closing it (a message offering something: "Click here to ...").
    void ShowStatusBanner(const std::string& msg, UINT durationMs = 3500, std::function<void()> onClick = nullptr);
    // Something that went wrong: a banner with a Help button, and a line in the error log.
    void ShowErrorBanner(const std::string& msg, UINT durationMs, const HelpAt& help);
    void OfferHelp(const std::string& file, const std::string& section);  // the Help button on the banner shown now
    std::pair<std::string, std::string> bannerHelp_;                      // the last one's file and section
    void TellOfFailedSession(const PaneSession& pane, int code);
    std::function<void()> bannerAction_;
    void DismissStatusBanner();
    void TrackBannerHover(float x, float y);
    bool mouseTracked_ = false;  // TrackMouseEvent asked for WM_MOUSELEAVE
    void ShowToastNotification(const std::string& title, const std::string& body, std::function<void()> onClick = nullptr);
    std::function<void()> toastAction_;  // what a click on the last notification does, until it goes
    void HandleFileDrop(HDROP hDrop);
    // Updates from the GitHub releases (AppUpdate.cpp). `asked`: by the user, who is told the outcome whatever it
    // is; otherwise (the check once a day) only a newer version is told of: "Click here to update".
    static constexpr UINT kFirstUpdateCheckMs = 10 * 1000;  // after starting, so as not to slow it
    static constexpr UINT kNextUpdateCheckMs = 60 * 60 * 1000;  // then whether a day has passed, or a check that failed is to be tried again
    void CheckForUpdates(bool asked);
    void RecordUpdateCheck();  // "lastUpdateCheck" in settings.json
    update::Release updateFound_;  // what the check once a day found, for its banner and notification
    void OnUpdateMessage(WPARAM what, LPARAM result);
    void OfferUpdate(const update::Release& release);
    void DownloadUpdate(const update::Release& release);
    void OfferInstall(const update::Release& release, const std::wstring& file);
    void InstallUpdate(const update::Release& release, const std::wstring& file);
    HWND UpdateDialogOwner() const;
    bool updateBusy_ = false;          // checking or downloading
    std::string updateAnnounced_;      // the version the automatic check last told of
    std::shared_ptr<std::atomic<bool>> updateCancel_;  // the download's
    // AI agents controlling Termi-nous (AgentHost.cpp; see AgentAccess.h). `agents_` is there while access is on.
    struct AgentState;
    std::shared_ptr<AgentState> agents_;
    void ApplyAgentAccess();  // on or off, as the settings say
    void StopAgents();
    // Before Termi-nous exits: Ctrl+C to each session with an AI server in it, then `then` once they have all ended (any
    // left after 20 seconds are ended). False if there are none: `then` isn't kept, and the caller goes on itself.
    bool StopServersFirst(std::function<void()> then);
    bool InterruptServers();  // the first part: Ctrl+C sent, and stopping_ filled in; false if there are none
    // Before a pane goes: if it has an AI server in it, Ctrl+C to it, and the pane kept, out of sight, until it has ended.
    void StopServersIn(const std::shared_ptr<PaneSession>& pane);
    void StopServersIn(const SplitNode* node);  // every pane of a tab
    void TickStoppingServers();
    void ShowAgentAccess();   // what is connected, turning it on and off, and disconnecting
    void ShowAgentMarks();    // the marks in the tab bar and the notification area, if who is connected has changed
    void AddAgentMarks();
    void RunAgentTasks();
    agent::Outcome DoForAgent(const agent::Agent& by, const agent::Op& op, const std::string& allowed);
    agent::Outcome AgentSessions(const agent::Agent& by);
    agent::Outcome AgentOpen(const agent::Agent& by, const agent::Op& op, const std::string& allowed);
    agent::Outcome AgentClose(const agent::Agent& by, const agent::Op& op, const std::string& allowed);
    agent::Outcome AgentType(const agent::Agent& by, const agent::Op& op, const std::string& allowed);
    agent::Outcome AgentWait(const agent::Agent& by, const agent::Op& op);
    agent::Outcome AgentAction(const agent::Agent& by, const agent::Op& op, const std::string& allowed);
    agent::Outcome AgentSettings(const agent::Op& op, const std::string& allowed);
    agent::Outcome AgentHosts(const agent::Op& op, const std::string& allowed);
    agent::Outcome AgentPlugins(const agent::Op& op, const std::string& allowed);
    void WithPaneInFront(uint64_t pane, bool putBack, const std::function<void()>& work);
    void PutTabInFront(uint64_t tab);
    struct PaletteAction {
        const char* label;
        const char* action;
    };
    static const std::vector<PaletteAction>& PaletteActions();

    // Plugins (Plugins.cpp does the loading).
    std::vector<SessionSection> PluginSections() const;
    void ApplyPluginContributions();  // profiles, sections and shortcuts from the loaded plugins
    bool SetPluginLoaded(const std::string& id, bool loaded, std::string& error);
    void LayoutSidePanel();
    HWND MainWindow() override { return hwnd_; }
    HMONITOR ActiveMonitorForPlugins() override;
    std::string Theme() override { return settings_.theme; }
    void ShowBanner(const std::string& text, int milliseconds) override { ShowStatusBanner(text, static_cast<UINT>(milliseconds)); }
    void ShowErrorBannerFor(const std::string& text, int milliseconds, const std::string& helpFile, const std::string& section) override;
    void ShowHelp(const std::string& helpFile, const std::string& section) override;
    void PluginContributionsChanged() override;
    void PluginMarksChanged() override;
    bool ActiveSessionForPlugins(ActiveSession& out) override;
    // Find Files (Ctrl+Shift+J): built in, with a plugin's search taking over when one answers.
    void ShowFindFilesWindow();
    bool SessionTextForPlugins(int what, std::string& text, int& which) override;
    bool SessionStateForPlugins(uint64_t sessionId, SessionState& out) override;
    bool TypeIntoSession(uint64_t sessionId, const std::string& text, bool pressEnter) override;
    bool SendKeyToSession(uint64_t sessionId, unsigned vk, unsigned mods, const std::string& text) override;
    bool SessionTextOfForPlugins(uint64_t sessionId, int what, std::string& text, int& which) override;
    PaneSession* FindPaneById(uint64_t sessionId, Tab** tab = nullptr);
    bool PaneTextForPlugins(PaneSession* pane, int what, std::string& text, int& which);
    void OpenPluginProfile(const std::string& pluginId, const std::string& profileId, const std::string& variant) override;
    void OpenPluginProfileElevated(const std::string& pluginId, const std::string& profileId) override;
    bool TypeIntoActiveSession(const std::string& text, bool pressEnter) override;
    void OpenShellIn(const std::string& folder) override;
    bool TypeSecretIntoActiveSession(const char* secret, bool pressEnter, std::string& why) override;
    void EmbeddedWindowsChanged() override;

    // Other programs' windows shown in panes in place of terminals, such as DOSBox (PluginHost.cpp).
    struct Embedded {
        LONG_PTR style = 0, exStyle = 0;  // as it had them, to give back
        bool adopted = false;             // a child of this window now
        bool poppedOut = false;           // given back as a window of its own, until put back
        bool shown = false;
        RECT placed{};
    };
    void LayoutEmbedded();
    void HideEmbedded(HWND window);
    void UpdateFocusReports();
    uint64_t focusReportedPane_ = 0;
    unsigned progressTicks_ = 0;  // the pane last told it has the focus (mode 1004), or 0
    void Adopt(HWND window, Embedded& e);
    void Release(HWND window, Embedded& e);
    void TogglePopOut();  // the active pane's

    HWND hwnd_ = nullptr;
    HINSTANCE hInstance_ = nullptr;
    Settings settings_;
    Renderer renderer_;
    KeyHook keyHook_;
    TerminalAccessibility accessibility_;
    SettingsDialog settingsDialog_;
    std::unique_ptr<PluginManager> plugins_;
    std::map<HWND, Embedded> embedded_;
    HWND overlayFrom_ = nullptr;  // the popped-out window whose shortcut opened the overlay: Esc goes back to it
    // The hosts' clocks over embedded windows (which cover what the renderer draws), by pane id.
    std::map<uint64_t, std::unique_ptr<HostClockWindow>> embeddedClocks_;
    std::vector<Profile> baseProfiles_;  // from settings and discovery, before plugins add theirs
    bool applyingPlugins_ = false;
    struct StoppingServer {
        AiServer server;
        ULONGLONG deadline = 0;  // ended if it is still running then
    };
    struct ClosedPane {
        std::shared_ptr<PaneSession> pane;
        std::vector<StoppingServer> servers;
    };
    std::vector<ClosedPane> closedPanes_;  // closed, and kept until the AI servers in them have ended
    static bool ServersStopped(std::vector<StoppingServer>& servers);  // whether all have ended, after ending the late ones
    struct StoppingServers {
        std::vector<StoppingServer> servers;
        std::function<void()> then;
        bool finishing = false;  // `then` is running: what is left, if anything, couldn't be stopped
    };
    std::unique_ptr<StoppingServers> stopping_;  // while AI servers are being stopped
    bool keepWorkspaceFile_ = false;  // workspace.json was restored for the next start: not written over by this one
    std::vector<std::string> workspaceNames_;  // for the command palette, read as it opens
    std::map<std::string, KeyChord> baseKeybindings_;  // from settings, before plugins add their defaults
    RenderState renderState_;

    std::vector<std::unique_ptr<Tab>> tabs_;
    std::vector<std::unique_ptr<DetachedWindow>> detached_;
    size_t activeTab_ = 0;
    uint64_t nextPaneId_ = 1;
    uint64_t nextTabId_ = 1;
    uint64_t useCounter_ = 0;
    Profile portProfile_;        // profile that the section menu is choosing a serial port or plugin variant for
    bool choosingPort_ = false;

    HWND bar_ = nullptr;
    Renderer barRenderer_;
    HMONITOR barMonitor_ = nullptr;
    BarMonitor unpinnedMonitor_ = BarMonitor::Focused;  // which monitor to follow once unpinned
    RECT barMonitorRect_{};
    bool barDirty_ = true;          // the bar needs laying out again
    float barLaidOutWidth_ = 0.0f;
    RECT barRegion_{};              // last visible areas applied to the windows
    RECT barMenuRegion_{};
    int paneRegion_ = -1;
    float slide_ = 0.0f;            // the whole panel: 0 = up out of view, 1 = down
    int menuWheel_ = 0;  // of a turn of the mouse wheel over a submenu, what is less than a row
    float tuck_ = 0.0f;             // the terminal under a pinned bar: 0 = down, 1 = tucked away
    bool dismissed_ = false;        // hidden by the user until summoned again
    bool sizing_ = false;           // the user is resizing the panel
    bool pointerReveal_ = false;    // the pointer brought the panel down
    ULONGLONG edgeSince_ = 0;       // when the pointer reached the top edge
    ULONGLONG holdUntil_ = 0;       // stay down until then, while focus arrives
    bool lastFocused_ = false;
    bool trayMenu_ = false;         // the notification area menu is open
    HWND returnFocus_ = nullptr;    // window in use before the panel took the focus
    HWND focusOnDeactivate_ = nullptr;  // the child window that had the keyboard when another window was activated
    UINT taskbarCreated_ = 0;
    bool fullscreen_ = false;

    // Mouse interaction state.
    bool selecting_ = false;
    PaneSession* selectingPane_ = nullptr;
    RectF selectingBounds_{};
    SplitNode* draggingDivider_ = nullptr;
    PaneSession* draggingPane_ = nullptr;
    float draggingPaneStartX_ = 0.0f;
    float draggingPaneStartY_ = 0.0f;
    bool draggingPaneMoved_ = false;
    int dragSectionIndex_ = -1;
    float dragSectionStartX_ = 0.0f;
    bool dragSectionMoved_ = false;

    std::vector<std::string> clipboardHistory_;
    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
};

}  // namespace tn
