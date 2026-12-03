// Direct2D + DirectWrite hardware-accelerated renderer for the terminal grid,
// auto-sliding tab bar, split-pane chrome, and interactive overlays.
#pragma once

#include <string>
#include <vector>

#include "Config.h"
#include "Win32Common.h"
#include "Workspace.h"

namespace tn {

enum class OverlayMode {
    None,
    CommandPalette,
    NewSessionLauncher,
    SearchBar,
    ClipboardHistory,
    CommandHistory,
    RenameTab,
    SectionMenu,  // submenu of a top-level section tab
};

struct OverlayItem {
    std::string label;
    std::string detail;
    std::string badge;
    std::string actionId;
    int indexPayload = -1;
    bool elevated = false;  // marked as running as administrator
};

// One section's tab, as laid out by Renderer::LayoutBar.
struct BarItem {
    std::wstring label;
    std::wstring badge;
    float badgeWidth = 0.0f;
    uint32_t color = 0;
    bool open = false;      // has open sessions
    bool active = false;    // holds the current session
    bool bell = false;
    bool activity = false;
    RectF rect;
};

struct SectionHitRect {
    size_t sectionIndex = 0;
    RectF rect;
};

struct MenuItemHitRect {
    int itemIndex = 0;
    RectF rect;
    RectF closeRect;  // empty unless the item is an open session
};

// The remote files sidebar, as AppWindow wants it drawn.
struct SidebarRow {
    std::wstring name;
    std::wstring detail;  // size, for files
    bool folder = false;
};

struct SidebarView {
    std::wstring title;   // the host
    std::wstring folder;  // the remote folder shown
    std::vector<SidebarRow> rows;  // the first is ".." unless the folder is "/"
    int selected = -1;
    int firstRow = 0;     // scrolled to
    std::wstring footer;  // what is happening, or what went wrong
    bool error = false;
    float progress = -1.0f;  // 0 to 1 while a transfer runs
};

// A clickable part of the sidebar: one of its buttons, or a row of its list.
struct SidebarHit {
    std::string action;  // "up", "refresh", "upload", "close", "row", "cancel"
    int row = -1;
    RectF rect;
};

struct RenderState {
    const Settings* settings = nullptr;
    const std::vector<std::unique_ptr<Tab>>* tabs = nullptr;
    size_t activeTab = 0;
    std::vector<SessionSection> sections;
    size_t menuSection = 0;     // section whose submenu is open in OverlayMode::SectionMenu
    float barShift = 0.0f;      // how far the bar and the terminal are drawn up out of their windows (sliding)
    float paneShift = 0.0f;
    bool focusMode = false;
    bool privacyMode = false;
    bool cursorBlinkOn = true;
    double fontZoomDelta = 0.0;

    OverlayMode overlay = OverlayMode::None;
    std::string overlayQuery;
    std::vector<OverlayItem> overlayItems;
    int overlaySelected = 0;
    std::string launcherFilterCategory;  // "", "local", "wsl", "ssh", "serial"

    std::string statusBanner;

    // Marks at the end of the tab bar, from plugins, such as a server that is running. LayoutBar sets their rects.
    struct BarMark {
        std::string pluginId, id;
        std::wstring label;
        uint32_t color = 0;
        RectF rect;
    };
    std::vector<BarMark> barMarks;

    float sidebarWidth = 0.0f;  // 0 when the sidebar isn't shown
    float reservedRight = 0.0f;  // for a plugin's side panel, a window of its own
    SidebarView sidebar;
    std::vector<SidebarHit> sidebarHits;  // populated by Render()
    int sidebarVisibleRows = 0;

    // Populated by LayoutBar(), in tab bar coordinates.
    std::vector<BarItem> barItems;
    float barWidth = 0.0f;         // the whole bar
    float barContentWidth = 0.0f;  // just its tabs, which are centered
    std::vector<SectionHitRect> sectionHits;
    std::vector<MenuItemHitRect> menuHits;
    RectF menuRect{};

    // Populated during Render() for mouse hit-testing.
    std::vector<PaneLayout> paneLayouts;
    std::vector<DividerHit> dividerHits;
};

class Renderer {
public:
    Renderer() = default;
    ~Renderer() = default;

    bool Initialize(HWND hwnd);
    void Resize(UINT width, UINT height);
    void SetFont(const std::string& fontFace, float fontSizeDip);

    void Render(RenderState& state);

    // The screen-level tab bar, drawn in its own window by its own Renderer.
    void LayoutBar(RenderState& state, float minWidth, float maxWidth, float maxHeight);
    void RenderBar(const RenderState& state);
    // The DPI is the monitor's, which is known sooner and more reliably than the window's.
    bool SetDpi(float dpi);

    float cellWidth() const { return cellWidth_; }
    float cellHeight() const { return cellHeight_; }
    float dpiScale() const { return dpiX_ / 96.0f; }

    static constexpr float kTabBarHeight = 36.0f;
    static constexpr float kPaneHeaderHeight = 24.0f;
    static constexpr float kPaneGap = 4.0f;
    static constexpr float kSidebarRowHeight = 22.0f;

    // Compute terminal content rect inside a pane's outer bounds.
    RectF PaneContentRect(const RectF& paneBounds, float padding) const;

private:
    bool EnsureDeviceResources();
    void DiscardDeviceResources();
    void UpdateTextFormat();

    D2D1_COLOR_F ResolveColor(Color c, const ColorScheme& scheme, bool isForeground, uint16_t attrs) const;
    static D2D1_COLOR_F RgbToD2D(uint32_t rgb, float alpha = 1.0f);

    void DrawTabBar(const RenderState& state);
    void DrawPane(RenderState& state, PaneSession* pane, const RectF& bounds, bool isActive, bool isZoomed,
                  bool isBroadcast);
    float MeasureText(const std::wstring& text, IDWriteTextFormat* format) const;
    void DrawSectionMenu(const RenderState& state);
    void DrawUnderline(uint16_t attrs, float left, float right, float baseline);
    void DrawOverlay(const RenderState& state, float width, float height);
    void DrawStatusBanner(const std::string& msg, float width, float height);
    void DrawFileSidebar(RenderState& state, float width, float height);

    HWND hwnd_ = nullptr;
    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwFactory_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<ID2D1StrokeStyle> dottedStroke_, dashedStroke_;
    ComPtr<IDWriteTextFormat> termFormat_;
    ComPtr<IDWriteTextFormat> termBoldFormat_;
    ComPtr<IDWriteTextFormat> uiFormat_;
    ComPtr<IDWriteTextFormat> uiSmallFormat_;
    ComPtr<IDWriteTextFormat> iconFormat_;     // Segoe MDL2 Assets
    ComPtr<IDWriteTextFormat> trimmedFormat_;  // small UI text ending in "..." when it doesn't fit
    ComPtr<IDWriteTextFormat> rightFormat_;    // small UI text, right-aligned

    std::wstring fontFace_ = L"Cascadia Mono";
    float fontSizeDip_ = 12.0f;
    float cellWidth_ = 8.0f;
    float cellHeight_ = 16.0f;
    // Extra advance per character that makes each font's natural width match cellWidth_.
    float termSpacing_ = 0.0f;
    float termBoldSpacing_ = 0.0f;
    float dpiX_ = 96.0f, dpiY_ = 96.0f;
};

}  // namespace tn
