#include "Workspace.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace tn {

namespace {

// Lower-case program name of a command line, without its path or ".exe".
std::string ProgramName(const std::string& commandLine) {
    size_t start = commandLine.find_first_not_of(' ');
    if (start == std::string::npos) return {};
    std::string s;
    for (char c : commandLine.substr(start)) s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (s[0] == '"') {
        s = s.substr(1);
        s = s.substr(0, s.find('"'));
    } else if (size_t exe = s.find(".exe"); exe != std::string::npos) {
        s = s.substr(0, exe);  // An unquoted path may contain spaces.
    } else {
        s = s.substr(0, s.find(' '));
    }
    size_t slash = s.find_last_of("\\/");
    if (slash != std::string::npos) s = s.substr(slash + 1);
    if (s.size() > 4 && s.compare(s.size() - 4, 4, ".exe") == 0) s.resize(s.size() - 4);
    return s;
}

}  // namespace

std::string SectionNameFor(const Profile& profile) {
    if (!profile.section.empty()) return profile.section;  // a plugin's
    if (profile.kind == "wsl") return "WSL";
    if (profile.kind == "ssh") return "SSH";
    std::string program = ProgramName(profile.commandLine);
    if (program.empty() || program == "powershell" || program.rfind("pwsh", 0) == 0) return "PowerShell";  // and pwsh-preview
    if (program == "cmd") return "Command Prompt";
    if (program == "bash") return "Git Bash";
    if (program == "wsl") return "WSL";
    if (program == "ssh") return "SSH";
    return profile.name;
}

std::vector<SessionSection> BuildSections(const std::vector<Profile>& profiles,
                                          const std::vector<std::unique_ptr<Tab>>& tabs,
                                          const std::vector<std::string>& order,
                                          const std::vector<std::string>& hidden,
                                          const std::vector<SessionSection>& extra) {
    std::vector<SessionSection> out;
    auto add = [&](const char* name, uint32_t color, const char* hint) { out.push_back({name, color, hint, {}, false}); };
    add("PowerShell", 0x2D7DD2, "PowerShell was not found");
    add("Command Prompt", 0x6C7A89, "Command Prompt was not found");
    add("WSL", 0xE95420, "No WSL distributions are installed");
    for (const SessionSection& s : extra)
        if (std::none_of(out.begin(), out.end(), [&](const SessionSection& o) { return o.name == s.name; })) out.push_back(s);
    auto sectionFor = [&](const std::string& name, uint32_t color) -> SessionSection& {
        for (auto& s : out)
            if (s.name == name) return s;
        out.push_back({name, color, "No profile for this section", {}, false});
        return out.back();
    };
    for (size_t i = 0; i < profiles.size(); ++i) {
        const Profile& p = profiles[i];
        if (p.hidden) continue;
        sectionFor(SectionNameFor(p), p.hasTabColor ? p.tabColor : 0x16A085).profiles.push_back(i);
    }
    // Sessions whose profile has since been hidden or removed must stay reachable.
    for (const auto& t : tabs) sectionFor(t->section, 0x16A085);
    auto rank = [&](const SessionSection& s) { return std::find(order.begin(), order.end(), s.name) - order.begin(); };
    std::stable_sort(out.begin(), out.end(),
                     [&](const SessionSection& a, const SessionSection& b) { return rank(a) < rank(b); });

    auto isHidden = [&](const SessionSection& s) { return std::find(hidden.begin(), hidden.end(), s.name) != hidden.end(); };
    if (std::all_of(out.begin(), out.end(), isHidden)) return out;  // Something has to be there.
    for (auto& s : out) s.hidden = isHidden(s);
    out.erase(std::remove_if(out.begin(), out.end(),
                             [&](const SessionSection& s) {
                                 return s.hidden && std::none_of(tabs.begin(), tabs.end(),
                                                                 [&](const auto& t) { return t->section == s.name; });
                             }),
              out.end());
    std::stable_partition(out.begin(), out.end(), [](const SessionSection& s) { return !s.hidden; });
    return out;
}

size_t ClampBarScroll(size_t scroll, size_t sectionCount) {
    // At the far right the left arrow is on F1 and the last sections on F2..F12.
    return BarScrolls(sectionCount) ? std::min(scroll, sectionCount - (kBarFKeys - 1)) : 0;
}

BarView BarShown(size_t scroll, size_t sectionCount) {
    if (!BarScrolls(sectionCount)) return {0, sectionCount, false, false};
    BarView view;
    view.first = ClampBarScroll(scroll, sectionCount);
    view.left = view.first > 0;
    size_t room = kBarFKeys - (view.left ? 1 : 0);
    view.right = view.first + room < sectionCount;
    if (view.right) --room;
    view.last = view.first + room;
    return view;
}

size_t BarScrollStep(size_t scroll, size_t sectionCount, int direction) {
    const BarView view = BarShown(scroll, sectionCount);
    if (direction < 0) return view.left ? view.first - 1 : view.first;
    if (!view.right) return view.first;
    // Leaving the far left puts the left arrow on F1, so the first step may move two sections.
    size_t next = view.first + 1;
    while (BarShown(next, sectionCount).last <= view.last && next < ClampBarScroll(next + 1, sectionCount)) ++next;
    return next;
}

size_t BarScrollShowing(size_t scroll, size_t sectionCount, size_t section) {
    BarView view = BarShown(scroll, sectionCount);
    if (!BarScrolls(sectionCount) || section >= sectionCount) return view.first;
    if (section < view.first) return section;
    size_t next = view.first;
    while (section >= BarShown(next, sectionCount).last) ++next;
    return next;
}

MenuView MenuShown(int scroll, int items, int fit, int selected) {
    if (items <= std::max(1, fit)) return {0, items, false};
    MenuView view{0, std::max(1, fit - 2), true};
    selected = std::clamp(selected, 0, items - 1);
    view.first = std::clamp(std::clamp(scroll, selected - view.shown + 1, selected), 0, items - view.shown);
    return view;
}

BarKey BarKeyAction(size_t key, size_t sectionCount, size_t scroll) {
    if (!BarScrolls(sectionCount)) return {0, key};
    const BarView view = BarShown(scroll, sectionCount);
    if (view.left && key == 0) return {-1, 0};
    if (view.right && key == kBarFKeys - 1) return {1, 0};
    const size_t section = view.first + key - (view.left ? 1 : 0);
    return {0, section < view.last ? section : sectionCount};
}

std::string WslDistroName(const Profile& profile) {
    std::vector<std::string> args;
    std::string current;
    bool quoted = false, any = false;
    for (char c : profile.commandLine + " ") {
        if (c == '"') {
            quoted = !quoted;
            any = true;
        } else if (c == ' ' && !quoted) {
            if (any) args.push_back(current);
            current.clear();
            any = false;
        } else {
            current += c;
            any = true;
        }
    }
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string& a = args[i];
        const std::string option = "--distribution";
        if ((a == "-d" || a == option) && i + 1 < args.size()) return args[i + 1];
        if (a.rfind(option + "=", 0) == 0) return a.substr(option.size() + 1);
        if (a == "--" || a == "-e" || a == "--exec") break;  // The rest is a command to run in the distro.
    }
    const std::string suffix = " (WSL)", &name = profile.name;
    if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
        return name.substr(0, name.size() - suffix.size());
    return name;
}

std::string ConnectionName(const Profile& profile) {
    const std::string section = SectionNameFor(profile);
    if (section == "WSL") return WslDistroName(profile);
    // PowerShell's own title is just its path, which doesn't tell the versions apart.
    if (section == "PowerShell") return profile.name;
    if (!profile.sessionName.empty()) {
        if (profile.variant.empty()) return profile.sessionName;
        // A folder is named by its last part, as "Claude Code - project".
        std::string variant = profile.variant;
        if (profile.variantIsFolder) {
            while (variant.size() > 1 && (variant.back() == '\\' || variant.back() == '/')) variant.pop_back();
            const size_t slash = variant.find_last_of("\\/");
            if (slash != std::string::npos && slash + 1 < variant.size()) variant = variant.substr(slash + 1);
        }
        return profile.sessionName + " - " + variant;
    }
    if (section != "SSH") return {};
    const std::string prefix = section + ": ";
    std::string name = profile.name.rfind(prefix, 0) == 0 ? profile.name.substr(prefix.size()) : profile.name;
    return name;
}

void NumberTabs(const std::vector<std::unique_ptr<Tab>>& tabs) {
    for (const auto& t : tabs) {
        std::string name;
        if (t->title.empty() && t->activePane) {
            const Profile& p = t->activePane->profile();
            name = ConnectionName(p);
            if (!name.empty()) name = SectionNameFor(p) + ": " + name;  // Sections are numbered separately.
        }
        if (name != t->numberedName) {
            t->numberedName = name;
            t->number = 0;
        }
    }
    for (const auto& t : tabs) {
        t->showNumber = false;
        if (t->numberedName.empty()) continue;
        std::vector<int> used;
        int sharing = 0;
        for (const auto& other : tabs) {
            if (other->numberedName != t->numberedName) continue;
            ++sharing;
            if (other != t) used.push_back(other->number);
        }
        if (t->number == 0) {
            t->number = 1;
            while (std::find(used.begin(), used.end(), t->number) != used.end()) ++t->number;
        }
        t->showNumber = sharing > 1;
    }
}

std::string Tab::EffectiveTitle() const {
    if (!title.empty()) return title;
    if (activePane) {
        const Profile& p = activePane->profile();
        const std::string name = ConnectionName(p);
        if (name.empty()) return activePane->DisplayTitle();
        const bool numbered = showNumber && numberedName == SectionNameFor(p) + ": " + name;
        return numbered ? name + " (" + std::to_string(number) + ")" : name;
    }
    return "Terminal";
}

bool Tab::HasUnreadActivity() const {
    std::vector<const PaneSession*> panes;
    CollectPanesConst(root.get(), panes);
    for (const auto* p : panes)
        if (p->hasUnreadActivity()) return true;
    return false;
}

bool Tab::HasBell() const {
    std::vector<const PaneSession*> panes;
    CollectPanesConst(root.get(), panes);
    for (const auto* p : panes)
        if (p->hasBell()) return true;
    return false;
}

int ProgressRank(int state) {
    switch (state) {
        case 2: return 4;
        case 4: return 3;
        case 1: return 2;
        case 3: return 1;
        default: return 0;
    }
}

bool Tab::Progress(int& state, int& value) const {
    std::vector<const PaneSession*> panes;
    CollectPanesConst(root.get(), panes);
    state = 0;
    value = 0;
    for (const auto* p : panes) {
        const int s = p->terminal().progressState(), v = p->terminal().progressValue();
        if (ProgressRank(s) > ProgressRank(state) || (s == state && v > value)) {
            state = s;
            value = v;
        }
    }
    return state != 0;
}

void CollectPanes(SplitNode* node, std::vector<PaneSession*>& out) {
    if (!node) return;
    if (node->isLeaf()) {
        out.push_back(node->pane.get());
        return;
    }
    CollectPanes(node->first.get(), out);
    CollectPanes(node->second.get(), out);
}

void CollectPanesConst(const SplitNode* node, std::vector<const PaneSession*>& out) {
    if (!node) return;
    if (node->isLeaf()) {
        out.push_back(node->pane.get());
        return;
    }
    CollectPanesConst(node->first.get(), out);
    CollectPanesConst(node->second.get(), out);
}

namespace {

void LayoutRec(SplitNode* node, const RectF& r, float gap, std::vector<PaneLayout>& panesOut,
               std::vector<DividerHit>& dividersOut) {
    if (!node) return;
    node->bounds = r;
    if (node->isLeaf()) {
        panesOut.push_back({node->pane.get(), r});
        return;
    }
    float ratio = std::clamp(node->ratio, 0.1f, 0.9f);
    if (node->axis == SplitAxis::Horizontal) {
        float avail = std::max(0.0f, r.width() - gap);
        float w1 = std::floor(avail * ratio);
        RectF r1{r.left, r.top, r.left + w1, r.bottom};
        RectF bar{r1.right, r.top, r1.right + gap, r.bottom};
        RectF r2{bar.right, r.top, r.right, r.bottom};
        dividersOut.push_back({node, SplitAxis::Horizontal, bar});
        LayoutRec(node->first.get(), r1, gap, panesOut, dividersOut);
        LayoutRec(node->second.get(), r2, gap, panesOut, dividersOut);
    } else {
        float avail = std::max(0.0f, r.height() - gap);
        float h1 = std::floor(avail * ratio);
        RectF r1{r.left, r.top, r.right, r.top + h1};
        RectF bar{r.left, r1.bottom, r.right, r1.bottom + gap};
        RectF r2{r.left, bar.bottom, r.right, r.bottom};
        dividersOut.push_back({node, SplitAxis::Vertical, bar});
        LayoutRec(node->first.get(), r1, gap, panesOut, dividersOut);
        LayoutRec(node->second.get(), r2, gap, panesOut, dividersOut);
    }
}

bool ContainsPane(const SplitNode* node, const PaneSession* target) {
    if (!node) return false;
    if (node->isLeaf()) return node->pane.get() == target;
    return ContainsPane(node->first.get(), target) || ContainsPane(node->second.get(), target);
}

bool IsCompareLeaf(const SplitNode* node) {
    return node && node->isLeaf() && node->pane && node->pane->profile().kind == kCompareKind;
}

Json SerializeNode(const SplitNode* node) {
    Json j = Json::MakeObject();
    if (!node) return j;
    if (!node->isLeaf() && IsCompareLeaf(node->first.get())) return SerializeNode(node->second.get());
    if (!node->isLeaf() && IsCompareLeaf(node->second.get())) return SerializeNode(node->first.get());
    if (node->isLeaf()) {
        j.set("type", "pane");
        // A plugin's profile by its guid: another plugin may have one by the same name.
        const Profile& prof = node->pane->profile();
        j.set("profile", !prof.plugin.empty() && !prof.guid.empty() ? prof.guid : prof.name);
        j.set("cwd", node->pane->terminal().workingDirectory());
        if (!node->pane->profile().variant.empty()) j.set("variant", node->pane->profile().variant);
        return j;
    }
    j.set("type", "split");
    j.set("axis", node->axis == SplitAxis::Horizontal ? "horizontal" : "vertical");
    j.set("ratio", static_cast<double>(node->ratio));
    j.set("first", SerializeNode(node->first.get()));
    j.set("second", SerializeNode(node->second.get()));
    return j;
}

}  // namespace

void ComputePaneLayout(SplitNode* root, PaneSession* zoomedPane, const RectF& area, float gap,
                       std::vector<PaneLayout>& panesOut, std::vector<DividerHit>& dividersOut) {
    panesOut.clear();
    dividersOut.clear();
    if (!root) return;
    if (zoomedPane && ContainsPane(root, zoomedPane)) {
        panesOut.push_back({zoomedPane, area});
        return;
    }
    LayoutRec(root, area, gap, panesOut, dividersOut);
}

bool SplitPaneNode(SplitNode* node, PaneSession* target, SplitAxis axis, std::shared_ptr<PaneSession> newPane) {
    if (!node || !target || !newPane) return false;
    if (node->isLeaf()) {
        if (node->pane.get() != target) return false;
        auto firstChild = std::make_unique<SplitNode>();
        firstChild->pane = std::move(node->pane);
        auto secondChild = std::make_unique<SplitNode>();
        secondChild->pane = std::move(newPane);
        node->pane.reset();
        node->axis = axis;
        node->ratio = 0.5f;
        node->first = std::move(firstChild);
        node->second = std::move(secondChild);
        return true;
    }
    return SplitPaneNode(node->first.get(), target, axis, newPane) ||
           SplitPaneNode(node->second.get(), target, axis, newPane);
}

bool ClosePaneNode(std::unique_ptr<SplitNode>& node, PaneSession* target) {
    if (!node || node->isLeaf()) return false;
    if (node->first && node->first->isLeaf() && node->first->pane.get() == target) {
        node = std::move(node->second);
        return true;
    }
    if (node->second && node->second->isLeaf() && node->second->pane.get() == target) {
        node = std::move(node->first);
        return true;
    }
    return ClosePaneNode(node->first, target) || ClosePaneNode(node->second, target);
}

std::shared_ptr<PaneSession> ExtractPaneNode(std::unique_ptr<SplitNode>& node, PaneSession* target) {
    if (!node || node->isLeaf() || !target) return nullptr;
    if (node->first && node->first->isLeaf() && node->first->pane.get() == target) {
        std::shared_ptr<PaneSession> extracted = std::move(node->first->pane);
        node = std::move(node->second);
        return extracted;
    }
    if (node->second && node->second->isLeaf() && node->second->pane.get() == target) {
        std::shared_ptr<PaneSession> extracted = std::move(node->second->pane);
        node = std::move(node->first);
        return extracted;
    }
    if (auto p = ExtractPaneNode(node->first, target)) return p;
    return ExtractPaneNode(node->second, target);
}

std::unique_ptr<Tab> DetachPaneToTab(Tab& sourceTab, PaneSession* target, uint64_t newTabId) {
    if (!target || !sourceTab.root || sourceTab.root->isLeaf()) return nullptr;
    std::shared_ptr<PaneSession> pane = ExtractPaneNode(sourceTab.root, target);
    if (!pane) return nullptr;
    if (sourceTab.zoomedPane == target) sourceTab.zoomedPane = nullptr;
    if (sourceTab.activePane == target) {
        std::vector<PaneSession*> remaining;
        CollectPanes(sourceTab.root.get(), remaining);
        sourceTab.activePane = remaining.empty() ? nullptr : remaining.front();
    }
    auto tab = std::make_unique<Tab>();
    tab->id = newTabId;
    tab->sessionCategory = pane->profile().kind;
    tab->section = SectionNameFor(pane->profile());
    tab->root = std::make_unique<SplitNode>();
    tab->root->pane = std::move(pane);
    tab->activePane = tab->root->pane.get();
    return tab;
}

std::unique_ptr<Tab> DetachTabAt(std::vector<std::unique_ptr<Tab>>& tabs, size_t index, size_t& activeTab) {
    if (index >= tabs.size()) return nullptr;
    std::unique_ptr<Tab> detached = std::move(tabs[index]);
    tabs.erase(tabs.begin() + static_cast<ptrdiff_t>(index));
    if (tabs.empty()) {
        activeTab = 0;
    } else if (index < activeTab) {
        --activeTab;
    } else if (activeTab >= tabs.size()) {
        activeTab = tabs.size() - 1;
    }
    return detached;
}

size_t MergeTabInto(std::vector<std::unique_ptr<Tab>>& tabs, std::unique_ptr<Tab> tab, size_t& activeTab) {
    if (!tab) return activeTab;
    tabs.push_back(std::move(tab));
    activeTab = tabs.size() - 1;
    return activeTab;
}

bool MergePaneIntoTab(Tab& destTab, std::shared_ptr<PaneSession> pane, SplitAxis axis) {
    if (!pane) return false;
    if (!destTab.root) {
        destTab.root = std::make_unique<SplitNode>();
        destTab.root->pane = std::move(pane);
        destTab.activePane = destTab.root->pane.get();
        destTab.zoomedPane = nullptr;
        return true;
    }
    PaneSession* target = destTab.activePane;
    if (!target || !ContainsPane(destTab.root.get(), target)) {
        std::vector<PaneSession*> all;
        CollectPanes(destTab.root.get(), all);
        target = all.empty() ? nullptr : all.front();
    }
    if (!target) return false;
    PaneSession* raw = pane.get();
    if (!SplitPaneNode(destTab.root.get(), target, axis, std::move(pane))) return false;
    destTab.zoomedPane = nullptr;
    destTab.activePane = raw;
    return true;
}

namespace {

SplitNode* FindLeafNode(SplitNode* node, PaneSession* target) {
    if (!node || !target) return nullptr;
    if (node->isLeaf()) return node->pane.get() == target ? node : nullptr;
    if (SplitNode* f = FindLeafNode(node->first.get(), target)) return f;
    return FindLeafNode(node->second.get(), target);
}

}  // namespace

bool SwapPanes(SplitNode* root, PaneSession* a, PaneSession* b) {
    if (!root || !a || !b || a == b) return false;
    SplitNode* na = FindLeafNode(root, a);
    SplitNode* nb = FindLeafNode(root, b);
    if (!na || !nb) return false;
    std::swap(na->pane, nb->pane);
    return true;
}

bool MoveTab(std::vector<std::unique_ptr<Tab>>& tabs, size_t from, size_t to, size_t& activeTab) {
    if (from >= tabs.size() || to >= tabs.size() || from == to) return false;
    Tab* activePtr = activeTab < tabs.size() ? tabs[activeTab].get() : nullptr;
    std::unique_ptr<Tab> moved = std::move(tabs[from]);
    tabs.erase(tabs.begin() + static_cast<ptrdiff_t>(from));
    tabs.insert(tabs.begin() + static_cast<ptrdiff_t>(to), std::move(moved));
    if (activePtr) {
        for (size_t i = 0; i < tabs.size(); ++i) {
            if (tabs[i].get() == activePtr) {
                activeTab = i;
                break;
            }
        }
    }
    return true;
}

std::vector<std::string> ReorderSectionNames(const std::vector<SessionSection>& sections, size_t from, size_t to) {
    if (from >= sections.size() || to >= sections.size() || from == to) return {};
    if (sections[from].hidden || sections[to].hidden) return {};
    std::vector<std::string> order;
    order.reserve(sections.size());
    for (const SessionSection& s : sections) {
        if (!s.hidden) order.push_back(s.name);
    }
    if (from >= order.size() || to >= order.size()) return {};
    std::string moved = std::move(order[from]);
    order.erase(order.begin() + static_cast<ptrdiff_t>(from));
    order.insert(order.begin() + static_cast<ptrdiff_t>(to), std::move(moved));
    return order;
}

PaneSession* FindDirectionalNeighbor(SplitNode* root, PaneSession* current, int dx, int dy) {
    if (!root || !current) return nullptr;
    std::vector<PaneLayout> layouts;
    std::vector<DividerHit> divs;
    LayoutRec(root, root->bounds, 4.0f, layouts, divs);

    RectF curRect{};
    bool found = false;
    for (const auto& l : layouts) {
        if (l.pane == current) { curRect = l.bounds; found = true; break; }
    }
    if (!found) return nullptr;

    float cx = (curRect.left + curRect.right) * 0.5f;
    float cy = (curRect.top + curRect.bottom) * 0.5f;
    PaneSession* best = nullptr;
    float bestScore = 1e9f;

    for (const auto& l : layouts) {
        if (l.pane == current) continue;
        float ox = (l.bounds.left + l.bounds.right) * 0.5f - cx;
        float oy = (l.bounds.top + l.bounds.bottom) * 0.5f - cy;
        if (dx < 0 && ox >= -1.0f) continue;
        if (dx > 0 && ox <= 1.0f) continue;
        if (dy < 0 && oy >= -1.0f) continue;
        if (dy > 0 && oy <= 1.0f) continue;
        float primary = dx != 0 ? std::fabs(ox) : std::fabs(oy);
        float secondary = dx != 0 ? std::fabs(oy) : std::fabs(ox);
        float score = primary + secondary * 2.0f;
        if (score < bestScore) {
            bestScore = score;
            best = l.pane;
        }
    }
    return best;
}

bool AdjustSplitRatio(SplitNode* node, PaneSession* target, SplitAxis axis, float delta) {
    if (!node || node->isLeaf()) return false;
    // Try deeper first so the closest matching split is adjusted.
    if (AdjustSplitRatio(node->first.get(), target, axis, delta) ||
        AdjustSplitRatio(node->second.get(), target, axis, delta)) {
        return true;
    }
    if (node->axis == axis && (ContainsPane(node->first.get(), target) || ContainsPane(node->second.get(), target))) {
        node->ratio = std::clamp(node->ratio + delta, 0.1f, 0.9f);
        return true;
    }
    return false;
}

Json SerializeTab(const Tab& tab) {
    if (IsCompareLeaf(tab.root.get())) return Json();
    Json tj = Json::MakeObject();
    tj.set("title", tab.title);
    tj.set("category", tab.sessionCategory);
    tj.set("broadcast", tab.broadcastInput);
    tj.set("tree", SerializeNode(tab.root.get()));
    return tj;
}

Json SerializeWorkspace(const std::vector<std::unique_ptr<Tab>>& tabs, size_t activeTab) {
    Json root = Json::MakeObject();
    Json arr = Json::MakeArray();
    int active = 0;
    for (size_t i = 0; i < tabs.size(); ++i) {
        const auto& t = tabs[i];
        Json tj = SerializeTab(*t);
        if (tj.isNull()) continue;
        if (i <= activeTab) active = static_cast<int>(arr.size());
        arr.push(std::move(tj));
    }
    root.set("activeTab", active);
    root.set("tabs", arr);
    return root;
}

namespace {

std::string LowerName(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

std::unique_ptr<SplitNode> BuildPaneTree(const Json& saved, const std::function<std::shared_ptr<PaneSession>(const Json&)>& makePane) {
    if (!saved.isObject()) return nullptr;
    auto node = std::make_unique<SplitNode>();
    if (saved["type"].asString("pane") == "split") {
        node->axis = saved["axis"].asString() == "vertical" ? SplitAxis::Vertical : SplitAxis::Horizontal;
        node->ratio = std::clamp(static_cast<float>(saved["ratio"].asNumber(0.5)), 0.1f, 0.9f);
        node->first = BuildPaneTree(saved["first"], makePane);
        node->second = BuildPaneTree(saved["second"], makePane);
        if (node->first && node->second) return node;
        // Half of it is missing, as in a file edited by hand: the other half takes its place.
        if (node->first) return std::move(node->first);
        if (node->second) return std::move(node->second);
    }
    node->pane = makePane(saved);
    return node->pane ? std::move(node) : nullptr;
}

std::string CleanWorkspaceName(const std::string& name) {
    size_t start = name.find_first_not_of(" \t");
    if (start == std::string::npos) return {};
    std::string s = name.substr(start, name.find_last_not_of(" \t") + 1 - start);
    while (!s.empty() && (s.back() == '\\' || s.back() == ' ')) s.pop_back();  // "x\" would eat its quote
    if (s.empty() || s.size() > 80) return {};
    for (char c : s)
        if (c == '"' || static_cast<unsigned char>(c) < 0x20 || c == 0x7f) return {};
    return s;
}

std::vector<std::string> WorkspaceNames(const Json& book) {
    std::vector<std::string> names;
    const Json& list = book["workspaces"];
    for (size_t i = 0; list.isArray() && i < list.size(); ++i) {
        const std::string name = list.at(i)["name"].asString();
        if (!name.empty()) names.push_back(name);
    }
    return names;
}

const Json* FindWorkspace(const Json& book, const std::string& name) {
    const Json& list = book["workspaces"];
    const std::string want = LowerName(name);
    for (size_t i = 0; list.isArray() && i < list.size(); ++i)
        if (LowerName(list.at(i)["name"].asString()) == want) return &list.at(i);
    return nullptr;
}

Json PutWorkspace(const Json& book, const std::string& name, const Json& layout) {
    Json entry = Json::MakeObject();
    entry.set("name", name);
    entry.set("activeTab", layout["activeTab"].asInt(0));
    entry.set("tabs", layout["tabs"].isArray() ? layout["tabs"] : Json::MakeArray());
    Json list = Json::MakeArray();
    bool placed = false;
    const Json& old = book["workspaces"];
    for (size_t i = 0; old.isArray() && i < old.size(); ++i) {
        if (!placed && LowerName(old.at(i)["name"].asString()) == LowerName(name)) {
            list.push(entry);
            placed = true;
        } else {
            list.push(old.at(i));
        }
    }
    if (!placed) list.push(entry);
    Json out = Json::MakeObject();
    out.set("workspaces", list);
    return out;
}

Json RemoveWorkspace(const Json& book, const std::string& name) {
    Json list = Json::MakeArray();
    const Json& old = book["workspaces"];
    for (size_t i = 0; old.isArray() && i < old.size(); ++i)
        if (LowerName(old.at(i)["name"].asString()) != LowerName(name)) list.push(old.at(i));
    Json out = Json::MakeObject();
    out.set("workspaces", list);
    return out;
}

}  // namespace tn
