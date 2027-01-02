// Standalone resizable Windows 11 top-level window hosting a detached Tab (single pane or split pane tree).
// Supports native title bar, Snap Layouts, per-monitor DPI, keyboard/mouse/selection/clipboard/split/zoom,
// and merging back into the main drop-down panel as a tab or split pane.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Accessibility.h"
#include "Config.h"
#include "Renderer.h"
#include "Win32Common.h"
#include "Workspace.h"

namespace tn {

struct DetachedHost {
    HWND mainHwnd = nullptr;
    const Settings* settings = nullptr;
    std::function<std::shared_ptr<PaneSession>(const Profile&, const std::string&)> createPane;
    std::function<void(const std::shared_ptr<PaneSession>&)> closingPane;  // told of one before it goes
    std::function<std::string(UINT, uint8_t, bool)> translateKey;
    std::function<void(const std::wstring&)> setClipboard;
    std::function<bool(const std::wstring&)> checkPasteSafety;
};

class DetachedWindow {
public:
    static constexpr UINT kSysCmdMergeTab = 0x0010;
    static constexpr UINT kSysCmdMergePane = 0x0020;

    DetachedWindow() = default;
    ~DetachedWindow();

    DetachedWindow(const DetachedWindow&) = delete;
    DetachedWindow& operator=(const DetachedWindow&) = delete;

    bool Create(HINSTANCE hInstance, const DetachedHost& host, std::unique_ptr<Tab> tab, int width = 960,
                int height = 620);

    // Destroys the HWND without posting kDetachedActionClosed to the main window (used when merging or exiting).
    void DestroySilently();

    // Moves ownership of the hosted tab out (for merging back into AppWindow).
    std::unique_ptr<Tab> TakeTab();

    HWND hwnd() const { return hwnd_; }
    Tab* tab() { return tabs_.empty() ? nullptr : tabs_[0].get(); }
    const Tab* tab() const { return tabs_.empty() ? nullptr : tabs_[0].get(); }
    PaneSession* activePane() { return tab() ? tab()->activePane : nullptr; }

    bool OwnsPane(uint64_t id) const;
    PaneSession* FindPane(uint64_t id);
    void CollectAllPanes(std::vector<PaneSession*>& out) const;

    void Repaint();
    void UpdateTitle();
    void ApplySettings();
    void SetCursorBlink(bool on);
    // Redraws the hosts' clocks when the minute has changed since they were drawn.
    void TickClocks();
    void ResizePanesToLayout();

private:
    void ForgetLayout();
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void ApplyBackdrop();
    void UpdateSystemMenuState();
    AccessibleSnapshot BuildAccessibilitySnapshot();

    bool HandleKeyDown(UINT vk, LPARAM lParam);
    bool HandleChar(wchar_t ch);
    wchar_t highSurrogate_ = 0;  // the first half of a character WM_CHAR brings in two
    void SendToActiveOrBroadcast(const std::string& bytes);
    void CopySelectionToClipboard();
    void PasteFromClipboard();
    void SplitActive(SplitAxis axis);
    void CloseActivePane();
    void FocusNextPane();
    void HandleFileDrop(HDROP hDrop);

    void OnMouseDown(float x, float y, bool rightButton);
    void OnMouseMove(float x, float y);
    // The mouse's place for the hosts' clocks to hide near it (negative x when it has left the window).
    void TrackClockHover(float x, float y);
    bool mouseTracked_ = false;
    // Whether the mouse is over a link that Ctrl+Click follows (for the hand cursor and the hint).
    bool LinkHoverAt(float x, float y);
    void OnMouseUp(float x, float y);
    bool ScreenToCell(PaneSession* pane, const RectF& paneBounds, float x, float y, int64_t& absLineOut,
                      int& colOut) const;
    void ScreenToBoundary(PaneSession* pane, const RectF& paneBounds, float x, float y, int64_t& absLineOut,
                          int& colOut) const;
    int64_t FoldAt(PaneSession* pane, const RectF& paneBounds, float y) const;

    HWND hwnd_ = nullptr;
    DetachedHost host_;
    Renderer renderer_;
    TerminalAccessibility accessibility_;
    RenderState renderState_;
    std::vector<std::unique_ptr<Tab>> tabs_;

    bool silentDestroy_ = false;
    bool actionPosted_ = false;
    bool selecting_ = false;
    PaneSession* selectingPane_ = nullptr;
    RectF selectingBounds_{};
    SplitNode* draggingDivider_ = nullptr;
    PaneSession* draggingPane_ = nullptr;
    float draggingPaneStartX_ = 0.0f;
    float draggingPaneStartY_ = 0.0f;
    bool draggingPaneMoved_ = false;
    std::wstring lastTitle_;
};

}  // namespace tn
