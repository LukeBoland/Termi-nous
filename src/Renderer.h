// Direct2D + DirectWrite hardware-accelerated renderer for the terminal grid,
// auto-sliding tab bar, split-pane chrome, and interactive overlays.
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "Config.h"
#include "PaneGrid.h"
#include "Win32Common.h"
#include "Workspace.h"

#include <wincodec.h>

namespace tn {

enum class OverlayMode {
    None,
    CommandPalette,
    NewSessionLauncher,
    SearchBar,
    ClipboardHistory,
    CommandHistory,
    SearchAll,  // matching lines in every session
    RenameTab,
    SaveWorkspace,  // a name for the sessions open
    ComparePanes,   // which pane to compare the active one with
    IconPacks,      // choose the active icon pack
    SectionMenu,  // submenu of a top-level section tab
};

struct OverlayItem {
    std::string label;
    std::string detail;
    std::string badge;
    std::string actionId;
    int indexPayload = -1;
    bool elevated = false;    // marked as running as administrator
    bool production = false;  // marked as a production system
    std::string iconFile;     // an image drawn before the label (a plugin profile's, such as a web page's favicon)
    bool current = false;     // the session in use: marked with the section's colour
};

// One section's tab, as laid out by Renderer::LayoutBar.
struct BarItem {
    std::wstring label;
    std::wstring badge;
    float badgeWidth = 0.0f;
    unsigned iconResId = 0;  // embedded resource icon drawn before label when no text icon pack overrides it
    uint32_t color = 0;
    bool open = false;      // has open sessions
    bool active = false;    // holds the current session
    bool bell = false;
    bool activity = false;
    int progressState = 0, progressValue = 0;  // OSC 9;4, from the section's sessions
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

struct RenderState {
    const Settings* settings = nullptr;
    const std::vector<std::unique_ptr<Tab>>* tabs = nullptr;
    size_t activeTab = 0;
    std::vector<SessionSection> sections;
    size_t menuSection = 0;     // section whose submenu is open in OverlayMode::SectionMenu
    int menuScroll = 0;         // the first row of it shown, when it has more than fit on the screen (MenuShown)
    size_t sectionScroll = 0;   // the first section shown, when there are too many for the F keys (BarScrolls)
    float barShift = 0.0f;      // how far the bar and the terminal are drawn up out of their windows (sliding)
    float paneShift = 0.0f;
    bool focusMode = false;
    bool privacyMode = false;
    bool cursorBlinkOn = true;
    // Whether the terminal itself has the keyboard: if not (another program, a box of Termi-nous's own, or a remote
    // screen has it), the active pane's cursor is an outline that doesn't blink, so it doesn't look ready to type into.
    bool keyboardFocus = false;
    double fontZoomDelta = 0.0;

    OverlayMode overlay = OverlayMode::None;
    std::string overlayQuery;
    std::vector<OverlayItem> overlayItems;
    int overlaySelected = 0;
    int overlayHover = -1;  // the item under the mouse in the palette and the other lists over the terminal, or -1
    std::string launcherFilterCategory;  // "", "local", "wsl", "ssh", "serial"

    std::string statusBanner;
    bool statusBannerHelp = false;  // with a Help button
    // Where the mouse is over the terminals' window (DIPs), or -1 when it isn't: the status message fades under it.
    float mouseX = -1.0f, mouseY = -1.0f;
    // A hyperlink is under the mouse: "Ctrl+Click to follow" is drawn beside the pointer and the
    // pointer is a hand. Set by the window as the mouse moves.
    bool linkHover = false;

    // Marks at the end of the tab bar, from plugins, such as a server that is running. LayoutBar sets their rects.
    struct BarMark {
        std::string pluginId, id;
        std::wstring label;
        uint32_t color = 0;
        RectF rect;
    };
    std::vector<BarMark> barMarks;

    // Switches at the very end of the tab bar, for how the panel behaves. Choosing one runs its action. LayoutBar
    // picks the label that fits and sets the rect.
    struct BarSwitch {
        std::string action;
        std::wstring label, shortLabel, shown;
        bool on = false;
        RectF rect;
    };
    std::vector<BarSwitch> barSwitches;

    float reservedRight = 0.0f;  // for a plugin's side panel, a window of its own

    // Populated by LayoutBar(), in tab bar coordinates.
    std::vector<BarItem> barItems;  // sections scrolled out of view have an empty rect
    // The arrows either side of the tabs while the bar scrolls (empty rects otherwise). One that can't scroll further
    // is dimmed; one with a section beyond it ringing or with new output shows that section's dot.
    struct BarArrow {
        std::wstring badge;
        float badgeWidth = 0.0f;
        bool enabled = false, bell = false, activity = false;
        RectF rect;
    };
    BarArrow scrollLeft, scrollRight;
    float barWidth = 0.0f;         // the whole bar
    float barContentWidth = 0.0f;  // just its tabs, which are centered
    std::vector<SectionHitRect> sectionHits;
    std::vector<MenuItemHitRect> menuHits;
    RectF menuRect{};
    RectF menuMore[2];  // the rows above and below the submenu's that say how many more there are; empty if all fit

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
    // The font a pane is drawn in: its profile's (or else the settings'), at its size plus the zoom (Ctrl + and -).
    // Set before measuring a pane as well as before drawing it, so that its rows and columns fit the font it shows.
    void SetPaneFont(const Settings& cfg, const Profile& prof, double zoomDelta);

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
    static constexpr float kPaneHeaderHeight = kGridHeaderHeight;
    static constexpr float kPaneGap = kGridPaneGap;

    // Compute terminal content rect inside a pane's outer bounds.
    RectF PaneContentRect(const RectF& paneBounds, float padding) const;
    // What is under a point in the palette (or another list overlay) drawn as DrawOverlay draws it: the item's index,
    // kOverlayInside for the rest of the box, or kOverlayOutside.
    static constexpr int kOverlayInside = -1, kOverlayOutside = -2;
    int OverlayHit(const RenderState& state, float x, float y) const;
    // Where the floating status message was last drawn (window DIPs); empty when none is shown.
    const RectF& bannerRect() const { return bannerRect_; }
    const RectF& bannerHelpRect() const { return bannerHelpRect_; }  // its Help button; empty without one
    // Where the focus mode banner was last drawn (window DIPs); empty outside focus mode.
    const RectF& focusBannerRect() const { return focusBannerRect_; }
    // Where the hosts' clocks were last drawn or would have been (window DIPs, shown or hidden), one for each pane
    // whose host has a timezone; and the minute they showed (Unix minutes), to know when to draw them again.
    const std::vector<RectF>& hostClocks() const { return hostClocks_; }
    int64_t hostClockMinute() const { return hostClockMinute_; }

    // Background pictures are read again when next drawn (a file put right, or changed, under the same name).
    void ForgetBackgroundImages() { backgroundCache_.clear(); }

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
    // One line of a menu or list, all of it: in smaller letters if there isn't room, and only past that cut, with "...".
    void DrawWhole(const std::wstring& text, const RectF& at);
    float OverlayWidth(const RenderState& state, float width) const;
    void DrawSectionMenu(const RenderState& state);
    void DrawUnderline(uint16_t attrs, float left, float right, float baseline);
    // A thin progress bar from left to right at y, for OSC 9;4's state and value.
    void DrawProgress(int state, int value, float left, float right, float y, float height);
    // Images shown in a pane (OSC 1337, Sixel) over their cells; in privacy mode, only where they are.
    void DrawImages(const Terminal& term, const std::vector<ViewRow>& view, const RectF& content, bool privacy);
    ID2D1Bitmap* ImageBitmap(const InlineImage& image);
    struct CachedImage {
        ComPtr<ID2D1Bitmap> bitmap;
        uint64_t lastFrame = 0;
        bool failed = false;  // couldn't be decoded: not tried again
    };
    std::unordered_map<uint64_t, CachedImage> imageCache_;
    // Background pictures by path as written, decoded once (failed ones not tried again until settings change).
    ID2D1Bitmap* BackgroundBitmap(const std::string& path);
    std::unordered_map<std::string, CachedImage> backgroundCache_;
    // Embedded Win32 icon resources decoded to Direct2D bitmaps for the main tab bar.
    ID2D1Bitmap* ResourceIconBitmap(unsigned resId);
    std::unordered_map<unsigned, CachedImage> iconBitmapCache_;
    // An image file drawn as a menu row's icon, loaded again when the file is written.
    struct FileIcon {
        ComPtr<ID2D1Bitmap> bitmap;
        uint64_t written = 0;
        bool failed = false;
    };
    ID2D1Bitmap* FileIconBitmap(const std::string& path);
    std::unordered_map<std::string, FileIcon> fileIconCache_;
    ComPtr<IWICImagingFactory> wic_;
    uint64_t frame_ = 0;
    void DrawOverlay(const RenderState& state, float width, float height);
    // The status message in `area` (the terminals' part of the window), out of the way of the active cursor's line.
    void DrawStatusBanner(const RenderState& state, const RectF& area);
    RectF bannerRect_{}, bannerHelpRect_{};
    // "Ctrl+Click to follow", beside the pointer while it is over a link, in `area` (the terminals' part).
    void DrawLinkHint(const RenderState& state, const RectF& area);
    // "Click here to leave Focus Mode", at the top centre of `area`, while focus mode is on.
    void DrawFocusBanner(const RenderState& state, const RectF& area);
    RectF focusBannerRect_{};
    // The host's local time at the top right of a pane's terminal area, for a host with a timezone; hidden while the
    // mouse is near it.
    void DrawHostClock(const RenderState& state, const Profile& prof, const RectF& content, bool production);
    std::vector<RectF> hostClocks_;
    int64_t hostClockMinute_ = -1;
    RectF cursorLine_{};  // the active pane's cursor line and the one after it, in window DIPs, this frame
    bool haveCursorLine_ = false;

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
    ComPtr<IDWriteTextFormat> clockFormat_;    // the host's clock in a pane's terminal area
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
