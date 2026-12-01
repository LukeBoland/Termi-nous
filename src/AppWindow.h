// Main Win32 application window hosting the multi-tab, split-pane terminal workspace.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "Config.h"
#include "KeyHook.h"
#include "Renderer.h"
#include "Win32Common.h"
#include "Workspace.h"

namespace tn {

class AppWindow {
public:
    AppWindow() = default;
    ~AppWindow();

    bool Create(HINSTANCE hInstance, int nCmdShow);
    int MessageLoop();

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    // Tab and pane lifecycle.
    Tab* ActiveTab();
    PaneSession* ActivePane();
    std::shared_ptr<PaneSession> CreatePaneSession(const Profile& profile, const std::string& overrideCwd = {});
    void CreateNewTab(const Profile& profile, const std::string& contextTitle = {});
    void CloseTab(size_t index);
    void CloseActivePane();
    void SplitActivePane(SplitAxis axis, const Profile* profileOverride = nullptr);
    void DuplicateActivePane();
    void FocusDirection(int dx, int dy);
    void FocusNextPane();
    void ResizeAllPanesToLayout();

    // Actions & overlays.
    bool ExecuteAction(const std::string& action);
    void OpenOverlay(OverlayMode mode);
    void CloseOverlay();
    void RebuildOverlayItems();
    void ActivateOverlaySelection();

    // Input & clipboard.
    bool HandleKeyDown(UINT vk, LPARAM lParam);
    bool HandleChar(wchar_t ch);
    std::string TranslateKeyToVt(UINT vk, uint8_t mods, bool appCursor) const;
    void SendToActiveOrBroadcast(const std::string& bytes);
    void CopySelectionToClipboard();
    void SetClipboardText(const std::wstring& text);
    void PasteFromClipboard();
    bool CheckPasteSafety(const std::wstring& text) const;

    // Mouse & smart links.
    void OnMouseDown(float x, float y, bool rightButton);
    void OnMouseMove(float x, float y);
    void OnMouseUp(float x, float y);
    bool TryOpenSmartLink(PaneSession* pane, int64_t absLine, int col);
    bool ScreenToCell(PaneSession* pane, const RectF& paneBounds, float x, float y, int64_t& absLineOut,
                      int& colOut) const;

    // Export, persistence & OS integration.
    void ExportSessionText(bool allSessions);
    void SaveWorkspaceState() const;
    bool RestoreWorkspaceState();
    std::unique_ptr<SplitNode> DeserializeNode(const Json& j, PaneSession** firstPaneOut);
    void ApplyWindowBackdrop();
    void ToggleFullscreen();
    void ToggleQuakeWindow();
    void ApplyHotkeys();
    void SwitchToTab(size_t index);
    bool OpenSectionMenu(size_t sectionIndex);
    void CycleTab(int direction);
    void CloseMenuItem(int itemIndex);
    void RefreshSections() { renderState_.sections = BuildSections(settings_.profiles, tabs_); }
    void ShowStatusBanner(const std::string& msg, UINT durationMs = 3500);
    void ShowToastNotification(const std::string& title, const std::string& body);
    void HandleFileDrop(HDROP hDrop);

    HWND hwnd_ = nullptr;
    Settings settings_;
    Renderer renderer_;
    KeyHook keyHook_;
    RenderState renderState_;

    std::vector<std::unique_ptr<Tab>> tabs_;
    size_t activeTab_ = 0;
    uint64_t nextPaneId_ = 1;
    uint64_t nextTabId_ = 1;
    uint64_t useCounter_ = 0;

    bool tabBarPinned_ = false;
    bool pointerNearTop_ = false;
    bool fullscreen_ = false;
    WINDOWPLACEMENT prevPlacement_{sizeof(WINDOWPLACEMENT)};

    // Mouse interaction state.
    bool selecting_ = false;
    PaneSession* selectingPane_ = nullptr;
    RectF selectingBounds_{};
    SplitNode* draggingDivider_ = nullptr;

    std::vector<std::string> clipboardHistory_;
    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
};

}  // namespace tn
