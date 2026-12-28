// Workspace model: tabs, recursive split-pane binary trees, layout computation,
// directional/next-pane focus navigation, pane zoom, broadcast input, and persistence.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Config.h"
#include "Json.h"
#include "Session.h"

namespace tn {

struct RectF {
    float left = 0, top = 0, right = 0, bottom = 0;
    float width() const { return right - left; }
    float height() const { return bottom - top; }
    bool contains(float x, float y) const { return x >= left && x < right && y >= top && y < bottom; }
};

enum class SplitAxis { Horizontal, Vertical };  // Horizontal = side-by-side (left|right), Vertical = stacked (top/bottom)

struct SplitNode {
    // Leaf node when pane != nullptr; internal split node when first && second != nullptr.
    std::shared_ptr<PaneSession> pane;
    SplitAxis axis = SplitAxis::Horizontal;
    float ratio = 0.5f;  // 0.1 .. 0.9
    std::unique_ptr<SplitNode> first;
    std::unique_ptr<SplitNode> second;
    RectF bounds;        // last computed pixel bounds

    bool isLeaf() const { return pane != nullptr; }
};

struct PaneLayout {
    PaneSession* pane = nullptr;
    RectF bounds;
};

struct DividerHit {
    SplitNode* node = nullptr;
    SplitAxis axis = SplitAxis::Horizontal;
    RectF barRect;
};

struct Tab {
    uint64_t id = 0;
    std::string title;           // user-assigned context name (e.g. "Development", "Ops"); empty = follow active pane
    std::string sessionCategory; // e.g. "local", "wsl", "ssh", "serial"
    std::string section;         // top-level section it is listed under (see SectionNameFor)
    uint64_t lastUsed = 0;       // higher = activated more recently
    std::unique_ptr<SplitNode> root;
    PaneSession* activePane = nullptr;
    PaneSession* zoomedPane = nullptr;  // non-null when single-pane zoom is toggled
    bool broadcastInput = false;

    // Set by NumberTabs, to tell apart tabs named after the same distro or host.
    std::string numberedName;
    int number = 0;
    bool showNumber = false;

    std::string EffectiveTitle() const;
    bool HasUnreadActivity() const;
    bool HasBell() const;
    // The progress its sessions report (OSC 9;4) that matters most: an error, then paused, then progress, then busy
    // without a percentage. False if none reports any.
    bool Progress(int& state, int& value) const;
};

// A top-level tab: one kind of session, whose submenu lists its open sessions and the profiles that start new ones.
struct SessionSection {
    std::string name;
    uint32_t color = 0;
    std::string emptyHint;         // shown when no profile can start a session here
    std::vector<size_t> profiles;  // indices into Settings::profiles
    bool hidden = false;           // hidden in settings, and only here because it has open sessions
};

// The section a profile's sessions belong to, e.g. "PowerShell" for both Windows PowerShell and PowerShell 7.
std::string SectionNameFor(const Profile& profile);

// The distro a WSL profile starts: the one its command names, or else the profile's name without its "(WSL)" suffix.
std::string WslDistroName(const Profile& profile);

// What a tab of this profile is named after, for the sections where the title set by the other end doesn't say what it
// is connected to: the distro for WSL, the host for SSH and telnet, the saved name for serial ports, with the port
// if it was asked for, and the version for PowerShell, whose own title is its path. Empty for the others.
std::string ConnectionName(const Profile& profile);

// Numbers the tabs that are named after the same distro or host. A tab keeps its number while it is open; new ones get
// the lowest that is free. Tabs the user has named, and ones that are alone with their name, show none.
void NumberTabs(const std::vector<std::unique_ptr<Tab>>& tabs);

// All sections in display order. The built-in ones are always present, so a section's F key doesn't depend on what
// is installed or open; sections for custom profiles follow. Sections named in `order` come first, in that order.
// Those named in `hidden` are left out, unless they have open sessions to reach: then they come last, without a key.
std::vector<SessionSection> BuildSections(const std::vector<Profile>& profiles,
                                          const std::vector<std::unique_ptr<Tab>>& tabs,
                                          const std::vector<std::string>& order = {},
                                          const std::vector<std::string>& hidden = {},
                                          const std::vector<SessionSection>& extra = {});  // from plugins, after the built-in ones

// The tab bar shows every section while there are at most kBarFKeys, one on each F key. With more it scrolls, from the
// `scroll`th section, between arrows on F1 and F12 that scroll it one at a time. An arrow only takes its F key while
// it can scroll: at the far left F1 is the first section, and at the far right F12 is the last.
constexpr size_t kBarFKeys = 12;
inline bool BarScrolls(size_t sectionCount) { return sectionCount > kBarFKeys; }
size_t ClampBarScroll(size_t scroll, size_t sectionCount);
// The sections shown, [first, last), and whether each arrow can scroll (and so has its F key).
struct BarView {
    size_t first = 0, last = 0;
    bool left = false, right = false;
};
BarView BarShown(size_t scroll, size_t sectionCount);
// The scroll after one step left (direction < 0) or right: the step that brings one more section into view.
size_t BarScrollStep(size_t scroll, size_t sectionCount, int direction);
// The scroll nearest `scroll` that shows `section`.
size_t BarScrollShowing(size_t scroll, size_t sectionCount, size_t section);
// What the F key `key` (0 for F1) does: scrolls the bar (scroll -1 left, +1 right) or opens `section`. A key with
// nothing on it gives section == sectionCount.
struct BarKey {
    int scroll = 0;
    size_t section = 0;
};
BarKey BarKeyAction(size_t key, size_t sectionCount, size_t scroll);

// The rows of a submenu that are shown, [first, first + shown), where `fit` fit on the screen. With more than that it
// scrolls, nearest to `scroll` with the selected row in view, and a row at each end is kept for how many are beyond it.
struct MenuView {
    int first = 0, shown = 0;
    bool scrolls = false;
};
MenuView MenuShown(int scroll, int items, int fit, int selected);

// Collect all leaf panes in pre-order.
void CollectPanes(SplitNode* node, std::vector<PaneSession*>& out);
// Which of two OSC 9;4 progress states matters more to show: 2 error, 4 paused, 1 progress, 3 busy, 0 none.
int ProgressRank(int state);
void CollectPanesConst(const SplitNode* node, std::vector<const PaneSession*>& out);

// Compute pixel layout for a tab's pane tree inside `area`, and collect split divider bars.
void ComputePaneLayout(SplitNode* root, PaneSession* zoomedPane, const RectF& area, float gap,
                       std::vector<PaneLayout>& panesOut, std::vector<DividerHit>& dividersOut);

// Split the leaf containing `target` along `axis` and place `newPane` in the second child.
bool SplitPaneNode(SplitNode* root, PaneSession* target, SplitAxis axis, std::shared_ptr<PaneSession> newPane);

// Remove `target` leaf from the tree, promoting its sibling. Returns false if `root` itself is the leaf.
bool ClosePaneNode( std::unique_ptr<SplitNode>& root, PaneSession* target);

// Extract `target` leaf from a multi-pane tree, promoting its sibling and returning the extracted pane.
// Returns nullptr if `root` is null, a single leaf, or does not contain `target`.
std::shared_ptr<PaneSession> ExtractPaneNode(std::unique_ptr<SplitNode>& root, PaneSession* target);

// Detach `target` out of a multi-pane `sourceTab` into a new standalone Tab (with `newTabId`).
// Updates sourceTab.activePane and sourceTab.zoomedPane. Returns nullptr if sourceTab only has one pane.
std::unique_ptr<Tab> DetachPaneToTab(Tab& sourceTab, PaneSession* target, uint64_t newTabId);

// Remove and return tabs[index], updating `activeTab` to stay in range. Returns nullptr if out of range.
std::unique_ptr<Tab> DetachTabAt(std::vector<std::unique_ptr<Tab>>& tabs, size_t index, size_t& activeTab);

// Append a detached tab back into `tabs`, activating it, and return its new index.
size_t MergeTabInto(std::vector<std::unique_ptr<Tab>>& tabs, std::unique_ptr<Tab> tab, size_t& activeTab);

// Merge a detached pane into `destTab` by splitting its active pane (or making it the root if empty).
bool MergePaneIntoTab(Tab& destTab, std::shared_ptr<PaneSession> pane, SplitAxis axis = SplitAxis::Horizontal);

// Swap two leaf panes in place within a split tree.
bool SwapPanes(SplitNode* root, PaneSession* a, PaneSession* b);

// Reorder a tab from `from` to `to`, keeping `activeTab` pointing to the same tab.
bool MoveTab(std::vector<std::unique_ptr<Tab>>& tabs, size_t from, size_t to, size_t& activeTab);

// Reorder visible (non-hidden) section names by moving `from` to `to`, returning the resulting `sectionOrder`.
// Returns an empty vector if `from == to`, out of range, or either index refers to a hidden section.
std::vector<std::string> ReorderSectionNames(const std::vector<SessionSection>& sections, size_t from, size_t to);

// Find the nearest pane in a cardinal direction (dx, dy in {-1, 0, 1}) based on last computed bounds.
PaneSession* FindDirectionalNeighbor(SplitNode* root, PaneSession* current, int dx, int dy);

// Adjust the split ratio of the ancestor split matching `axis` that contains `target`.
bool AdjustSplitRatio(SplitNode* node, PaneSession* target, SplitAxis axis, float delta);

// The kind of a pane holding a comparison of two others (no program behind it): left out of saved workspaces.
constexpr const char* kCompareKind = "diff";

// Serialize/deserialize workspace layout to JSON for session persistence.
Json SerializeTab(const Tab& tab);
// The panes of a saved tab's "tree", each made by `makePane` from what was saved of it. Null if there are none.
std::unique_ptr<SplitNode> BuildPaneTree(const Json& saved, const std::function<std::shared_ptr<PaneSession>(const Json&)>& makePane);
Json SerializeWorkspace(const std::vector<std::unique_ptr<Tab>>& tabs, size_t activeTab);

// Named workspaces, a saved set of sessions each (workspaces.json: {"workspaces": [{"name", "tabs", "activeTab"}]}),
// opened alongside the sessions open, so that one is also a group of sessions started together.
// A name as typed, trimmed; empty if it can't be one (nothing left, too long, quotes or control characters, which
// would not survive a command line).
std::string CleanWorkspaceName(const std::string& name);
std::vector<std::string> WorkspaceNames(const Json& book);
// The one by that name, in any case; null if none.
const Json* FindWorkspace(const Json& book, const std::string& name);
// The book with `layout` (from SerializeWorkspace) saved as `name`: in the place of one by that name, else last.
Json PutWorkspace(const Json& book, const std::string& name, const Json& layout);
Json RemoveWorkspace(const Json& book, const std::string& name);

}  // namespace tn
