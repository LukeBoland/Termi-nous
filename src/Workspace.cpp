#include "Workspace.h"

#include <algorithm>
#include <cmath>

namespace tn {

std::string Tab::EffectiveTitle() const {
    if (!title.empty()) return title;
    if (activePane) return activePane->DisplayTitle();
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

Json SerializeNode(const SplitNode* node) {
    Json j = Json::MakeObject();
    if (!node) return j;
    if (node->isLeaf()) {
        j.set("type", "pane");
        j.set("profile", node->pane->profile().name);
        j.set("cwd", node->pane->terminal().workingDirectory());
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

Json SerializeWorkspace(const std::vector<std::unique_ptr<Tab>>& tabs, size_t activeTab) {
    Json root = Json::MakeObject();
    root.set("activeTab", static_cast<int>(activeTab));
    Json arr = Json::MakeArray();
    for (const auto& t : tabs) {
        Json tj = Json::MakeObject();
        tj.set("title", t->title);
        tj.set("category", t->sessionCategory);
        tj.set("broadcast", t->broadcastInput);
        tj.set("tree", SerializeNode(t->root.get()));
        arr.push(tj);
    }
    root.set("tabs", arr);
    return root;
}

}  // namespace tn
