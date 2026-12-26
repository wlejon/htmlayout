#include <chrono>
#include "layout/box.h"
#include "css/depth.h"
#include "css/transform.h"
#include "css/zoom.h"
#include "layout/anchor.h"
#include "layout/box_rules.h"
#include "layout/containment.h"
#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/hit_3d.h"
#include "layout/hit_lines.h"
#include "layout/long_flow.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"
#include "layout/measure_cache.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <unordered_map>
#include <utility>

namespace htmlayout::layout {

using layout::styleVal;

namespace { Rect computeSubtreeHitBounds(LayoutNode* node, bool contentsKept); }

void layoutTree(LayoutNode* root, float viewportWidth, TextMetrics& metrics) {
    layoutTree(root, Viewport{viewportWidth, 0.0f}, metrics);
}

// Bumped once per layoutTree() call, so layoutNode() can tell its first visit to
// a node this pass (which clears the box) from the later ones (which must not —
// see LayoutNode::lastLayoutPass). Layout is single-threaded, one tree at a
// time, so a file-scoped counter is enough; it only ever has to be *different*
// from the value a node last recorded.
static uint32_t g_layoutPass = 0;

uint32_t currentLayoutPass() { return g_layoutPass; }

// Same single-threaded, one-tree-at-a-time reasoning as g_layoutPass.
static LayoutStats g_layoutStats;

const LayoutStats& lastLayoutStats() { return g_layoutStats; }
LayoutStats& layoutStatsMut() { return g_layoutStats; }

#ifdef HTMLAYOUT_STYLE_PROFILE
static std::unordered_map<std::string, uint64_t, css::SvHash, css::SvEq> g_styleHist;
static std::unordered_map<std::string, uint64_t, css::SvHash, css::SvEq> g_styleSiteHist;

void recordStyleLookup(std::string_view prop, const char* file, unsigned line) {
    auto it = g_styleHist.find(prop);
    if (it == g_styleHist.end()) g_styleHist.emplace(std::string(prop), 1);
    else it->second++;

    std::string_view f(file);
    if (auto slash = f.find_last_of("/\\"); slash != std::string_view::npos)
        f.remove_prefix(slash + 1);
    std::string key = std::string(f) + ":" + std::to_string(line) + " " + std::string(prop);
    auto sit = g_styleSiteHist.find(key);
    if (sit == g_styleSiteHist.end()) g_styleSiteHist.emplace(std::move(key), 1);
    else sit->second++;
}
void resetStyleLookupHistogram() { g_styleHist.clear(); g_styleSiteHist.clear(); }

static std::vector<std::pair<std::string, uint64_t>>
sorted(const std::unordered_map<std::string, uint64_t, css::SvHash, css::SvEq>& m) {
    std::vector<std::pair<std::string, uint64_t>> out(m.begin(), m.end());
    std::sort(out.begin(), out.end(),
              [](const auto& a, const auto& b) { return a.second > b.second; });
    return out;
}
std::vector<std::pair<std::string, uint64_t>> styleLookupHistogram() { return sorted(g_styleHist); }
std::vector<std::pair<std::string, uint64_t>> styleLookupSiteHistogram() { return sorted(g_styleSiteHist); }
#endif

static void markAllDirty(LayoutNode* node) {
    if (!node) return;
    dropFlowMemo(node);
    node->box.dirty = true;
    node->cachedMinContentW = -1.0f;
    node->cachedMaxContentW = node->crossContentW = -1.0f;
    node->measuredAtW = std::numeric_limits<float>::quiet_NaN();
    node->gridNaturalOuterH = std::numeric_limits<float>::quiet_NaN();
    node->gridNaturalContentH = std::numeric_limits<float>::quiet_NaN();
    node->gridNaturalContentW = std::numeric_limits<float>::quiet_NaN();
    node->flexNaturalCross = -1.0f;
    node->subtreeHasPositioned = -1;
    for (auto* child : node->children()) markAllDirty(child);
    // ::before / ::after wrappers hang off the node outside children().
    if (auto* p = node->pseudoBefore()) markAllDirty(p);
    if (auto* p = node->pseudoAfter())  markAllDirty(p);
}

void markSubtreeDirty(LayoutNode* node) {
    if (!node) return;
    noteFlowDirty(node->parent(), node);
    markAllDirty(node);
}

void layoutTree(LayoutNode* root, const Viewport& viewport, TextMetrics& consumerMetrics) {
    if (!root) return;
    ++g_layoutPass;
    g_layoutStats = {};

    // Everything below measures text through a memo that lives exactly as long as
    // this pass. Layout asks the same question ~130 times over (min-content sizing,
    // max-content sizing and line breaking each walk the same words; a third of the
    // asks are the width of one space), and shaping is the most expensive thing it
    // asks the consumer to do. See MeasureCache.
    MeasureCache cache(consumerMetrics);
    TextMetrics& metrics = cache;

    // Style is memoized per node for the length of this pass, on the same
    // reasoning: layout visits a node ~2.75 times and asks it for the same
    // properties each time, and nothing can rewrite a style while a synchronous
    // pass is running. Outside the pass the memo is not trusted at all — see
    // style_cache.h — so the window has to close even if a formatting context
    // throws its way out of here.
    struct StylePassScope {
        StylePassScope() { beginStyleCachePass(); }
        ~StylePassScope() { endStyleCachePass(); }
    } stylePass;

    setFlowsInUse(root->flowsSeen);
    setLayoutViewport(viewport.width, viewport.height);
    // rem resolves against the root element's font-size. The root's computed
    // font-size is already absolute (px/unitless) by the time it reaches layout,
    // so resolve it against the initial 16px base (em/% would compound off 16).
    // Before its zoom: every rem length is scaled by its element's own whole
    // zoom, which the root's is part of.
    float rootFontSize = resolveLength(styleVal(root, Prop::FontSize), 16.0f, 16.0f) /
                         static_cast<float>(css::totalZoom(&root->computedStyle()));
    setRootFontSize(rootFontSize);

    // The viewport and the rem base are readable from any node's lengths but
    // are not part of any node's own inputs, so a subtree with a `50vw` child
    // has no way to notice they moved. Dirty everything when they do.
    if (!(root->cachedViewportW == viewport.width) ||
        !(root->cachedViewportH == viewport.height) ||
        !(root->cachedRootFontSize == rootFontSize)) {
        markSubtreeDirty(root);
        root->cachedViewportW = viewport.width;
        root->cachedViewportH = viewport.height;
        root->cachedRootFontSize = rootFontSize;
    }

    // The boxes as their flows left them, and the page in the terms of the
    // root's flow (flow_axes.h).
    const FlowMode flow = flowOf(root);
    if (flowsInUse()) restoreFlows(root);
    setFlowPage(viewport.width, viewport.height);
    Viewport page = viewport;
    if (isVertical(flow)) page = {viewport.height > 0.0f ? viewport.height : viewport.width, viewport.width};
    root->availableHeight = page.height;
    root->viewportHeight = page.height;
    using clk = std::chrono::steady_clock;
    const auto ms = [](clk::time_point a, clk::time_point b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    auto t0 = clk::now();
    {
        FlowScope scope(flow);
        layoutNode(root, page.width, metrics);
    }
    root->box.contentRect.x = root->box.margin.left + root->box.padding.left + root->box.border.left;
    root->box.contentRect.y = root->box.margin.top + root->box.padding.top + root->box.border.top;
    if (flowsInUse()) {
        placeFlowBox(root, flow, viewport.width, page.width);
        placeFlows(root);
    }
    auto t1 = clk::now();

    // Pass 2: position all absolute/fixed elements against their correct containing blocks
    layoutAbsoluteElements(root, viewport, metrics);
    auto t2 = clk::now();

    // Pass 3: cache per-node subtree hit-bounds so hit testing can prune whole
    // branches instead of walking every element on each mouse move.
    computeSubtreeHitBounds(root, false);
    root->flowsSeen = flowsInUse();
    auto t3 = clk::now();

    g_layoutStats.treeMs = ms(t0, t1);
    g_layoutStats.absoluteMs = ms(t1, t2);
    g_layoutStats.hitBoundsMs = ms(t2, t3);
}

namespace {

bool pointInBox(const LayoutBox& box, float x, float y) {
    // Border box = content + padding + border
    float bx = box.contentRect.x - box.padding.left - box.border.left;
    float by = box.contentRect.y - box.padding.top - box.border.top;
    float bw = box.contentRect.width + box.padding.left + box.padding.right + box.border.left + box.border.right;
    float bh = box.contentRect.height + box.padding.top + box.padding.bottom + box.border.top + box.border.bottom;
    return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

bool isPositionedNode(const LayoutNode* node);

// Get z-index as integer (auto treated as 0 for ordering purposes). It is for
// positioned boxes and the items of a flex or grid container.
int getZIndex(const LayoutNode* node) {
    const std::string& z = styleVal(node, Prop::ZIndex);
    if (z.empty() || z == "auto") return 0;
    if (!isPositionedNode(node)) {
        const LayoutNode* parent = node->parent();
        if (!parent) return 0;
        const std::string& d = styleVal(parent, Prop::Display);
        if (!d.ends_with("flex") && !d.ends_with("grid")) return 0;
    }
    try { return std::stoi(z); } catch (...) { return 0; }
}

// Check if an element creates a stacking context
bool createsStackingContext(const LayoutNode* node) {
    const std::string& pos = styleVal(node, Prop::Position);
    const std::string& z = styleVal(node, Prop::ZIndex);
    // position:fixed and position:sticky always create a stacking context
    if (pos == "fixed" || pos == "sticky") return true;
    // Other positioned elements with z-index other than auto
    if ((pos == "absolute" || pos == "relative") &&
        !z.empty() && z != "auto") {
        return true;
    }
    // opacity < 1 creates a stacking context
    const std::string& op = styleVal(node, Prop::Opacity);
    if (!op.empty() && op != "1") {
        try {
            float opVal = std::stof(op);
            if (opVal < 1.0f) return true;
        } catch (...) {}
    }
    // transform other than none
    for (Prop p : {Prop::Transform, Prop::Translate, Prop::Rotate, Prop::Scale, Prop::OffsetPath}) {
        const std::string& tr = styleVal(node, p);
        if (!tr.empty() && tr != "none") return true;
    }
    // filter other than none
    const std::string& ft = styleVal(node, Prop::Filter);
    if (!ft.empty() && ft != "none") return true;
    // isolation: isolate
    if (styleVal(node, Prop::Isolation) == "isolate") return true;
    return false;
}

bool isPositionedNode(const LayoutNode* node) {
    const std::string& p = styleVal(node, Prop::Position);
    return p == "relative" || p == "absolute" || p == "fixed" || p == "sticky";
}

// Union b into a, treating width < 0 as "empty".
void unionInto(Rect& a, const Rect& b) {
    if (b.width < 0.0f) return;
    if (a.width < 0.0f) { a = b; return; }
    float minX = std::min(a.x, b.x), minY = std::min(a.y, b.y);
    float maxX = std::max(a.x + a.width, b.x + b.width);
    float maxY = std::max(a.y + a.height, b.y + b.height);
    a = {minX, minY, maxX - minX, maxY - minY};
}

Rect shifted(const Rect& r, float dx, float dy) {
    if (r.width < 0.0f) return r;
    return {r.x + dx, r.y + dy, r.width, r.height};
}

// Post-order pass computing box.hitBounds for every node: the union of the
// node's border box and all descendant boxes, folding in each descendant's own
// transform and clipping. Expressed in the SAME space as box.contentRect
// (relative to the parent's content origin), and returns that rect so the
// parent can lift and union it. The offset math mirrors hitTestRecursive
// exactly, so the cached bounds and the walk that consults them can never
// disagree. `contentsKept`: the caller knows that no positioned box in here was
// placed again (long_flow.h).
Rect computeSubtreeHitBounds(LayoutNode* node, bool contentsKept) {
    if (!node) return {0, 0, 0, 0};

    // Nothing in this subtree ran a formatting context this pass, so its shape is
    // exactly the shape it already has. The parent may still have *moved* it —
    // a reused node's position is written by its parent after layoutNode()
    // returns — and hitBounds lives in the parent's content space, so it shifts
    // with the box. But everything below is expressed relative to this box and
    // travels with it, so none of it has to be revisited.
    //
    // Without this the pass is O(document) on every layout, which quietly undoes
    // the incremental layout above it: a one-element change would still walk and
    // re-derive bounds for every node in the document. (A node that stays dirty
    // is one no pass lays out, a `display: contents`: its children may have.)
    if (node->lastLayoutPass != currentLayoutPass() && !node->box.dirty && node->box.hitBounds.width >= 0 &&
        !node->hitBounds3D && (node->subtreeHasPositioned == 0 || (contentsKept && node->subtreeHasPositioned == 2)) &&
        !holds3D(node->parent())) {
        float dx = node->box.contentRect.x - node->hitBoundsOriginX;
        float dy = node->box.contentRect.y - node->hitBoundsOriginY;
        if (dx != 0.0f || dy != 0.0f) {
            // From the box's own space, as the pass below gives them: adding the
            // move to where they were would gather a rounding with each move.
            node->box.hitBounds.x = node->box.contentRect.x + node->hitBoundsLocal[0];
            node->box.hitBounds.y = node->box.contentRect.y + node->hitBoundsLocal[1];
            node->box.scrollBounds.x = node->box.contentRect.x + node->hitBoundsLocal[2];
            node->box.scrollBounds.y = node->box.contentRect.y + node->hitBoundsLocal[3];
            node->escapeAbsBounds = shifted(node->escapeAbsBounds, dx, dy);
            node->escapeFixedBounds = shifted(node->escapeFixedBounds, dx, dy);
            node->hitBoundsOriginX = node->box.contentRect.x;
            node->hitBoundsOriginY = node->box.contentRect.y;
        }
        return node->box.hitBounds;
    }

    node->escapeAbsBounds = {0.0f, 0.0f, -1.0f, -1.0f};
    node->escapeFixedBounds = {0.0f, 0.0f, -1.0f, -1.0f};
    if (styleVal(node, Prop::Display) == "none") {
        node->box.hitBounds = {0, 0, 0, 0};
        node->box.scrollBounds = {0, 0, 0, 0};
        node->hitBoundsOriginX = node->box.contentRect.x;
        node->hitBoundsOriginY = node->box.contentRect.y;
        node->hitBoundsLocal = {-node->box.contentRect.x, -node->box.contentRect.y, -node->box.contentRect.x, -node->box.contentRect.y};
        return {0, 0, 0, 0};
    }
    node->changedPass = currentLayoutPass();

    // This node's own border box in its own content space (origin at contentRect.x/y),
    // so union widths/heights are translation-invariant across incremental shifts.
    const float offX = node->box.contentRect.x;
    const float offY = node->box.contentRect.y;
    const float lbx = -(node->box.padding.left + node->box.border.left);
    const float lby = -(node->box.padding.top + node->box.border.top);
    const float bw = node->box.fullWidth();
    const float bh = node->box.fullHeight();
    float lMinX = lbx, lMinY = lby, lMaxX = lbx + bw, lMaxY = lby + bh;
    // The same union for scrollBounds, less the unabsorbed fixed boxes.
    float sMinX = lMinX, sMinY = lMinY, sMaxX = lMaxX, sMaxY = lMaxY;

    // Its children are planes of a 3D rendering context: the context's root
    // takes them all in (reach3D), each before its own transform.
    const bool depth = holds3D(node);
    const bool plane = holds3D(node->parent());
    const bool clips = clipsHitTesting(node) || depth;
    // Which escaping descendants stop here: this node is the containing block
    // an absolutely positioned box was looking for if it is positioned at all
    // (or carries a transform), and the one a fixed box was looking for only
    // with a transform-like property.
    const bool absorbsFixed = establishesFixedContainingBlock(node);
    const bool absorbsAbs = absorbsFixed || isPositionedNode(node);

    // Everything the children contribute is gathered in this node's own content
    // space first (unscrolled), and lifted into the parent's space once at the
    // end. Lifting is a pure translation, so the union is the same either way —
    // but this node's own scrollable extent (naturalWidth) has to be known
    // before its scroll offset can be clamped against it, and scrollLeftPx()
    // clamps against naturalWidth.
    FlowReach reach;                            // hitBounds and scrollBounds contributions
    const auto addTo = [](FlowExtents& to, const Rect& r) {
        if (r.width >= 0.0f) to.add(r.x, r.y, r.x + r.width, r.y + r.height);
    };
    Rect escAbs{0.0f, 0.0f, -1.0f, -1.0f};      // still travelling up
    Rect escFixed{0.0f, 0.0f, -1.0f, -1.0f};
    // This node's own scrollable overflow: how far right its content reaches.
    // A long run of block children that did not all change folds itself.
    if (depth && node->flowMemo) node->flowMemo->hitsKnown = false;
    const FlowFold fold = depth ? FlowFold::None : foldFlowHitBounds(node, computeSubtreeHitBounds, reach);
    // The flow has the end padding after it; what only sticks out of the flow
    // (a negative margin, a positioned box, a child's own overflow) reaches into
    // that padding first, and is overflow from the padding's edge on
    // (css-overflow-3 §2.2).
    float contentRight = reach.right;
    float spillRight = reach.spill;
    if (clips) reach = FlowReach{};
    const auto children = fold == FlowFold::Folded ? std::span<LayoutNode* const>{} : node->children();
    auto reachRight = [](float& to, const Rect& r) {
        if (r.width >= 0.0f) to = std::max(to, r.x + r.width);
    };
    auto nonEmpty = [](const Rect& r) { return r.width > 0 || r.height > 0; };

    for (auto* child : children) {
        if (!child) continue;
        const Rect cb = fold == FlowFold::Visited ? child->box.hitBounds
                                                  : computeSubtreeHitBounds(child, false);   // in our content space

        // What the child hands up, plus the child's own box when the child is
        // itself the out-of-flow box doing the escaping.
        Rect childAbs = child->escapeAbsBounds;
        Rect childFixed = child->escapeFixedBounds;
        const std::string& cpos = styleVal(child, Prop::Position);
        if (cpos == "absolute")   unionInto(childAbs, cb);
        else if (cpos == "fixed") unionInto(childFixed, cb);

        // Absorbed escapers have found their containing block: from here they
        // are ordinary content of this node, and this node's clip applies.
        Rect absorbed{0.0f, 0.0f, -1.0f, -1.0f};
        if (absorbsAbs)   { unionInto(absorbed, childAbs);   childAbs = {0, 0, -1, -1}; }
        if (absorbsFixed) { unionInto(absorbed, childFixed); childFixed = {0, 0, -1, -1}; }

        // A fixed child still looking for its containing block is not
        // document content; anything else scrolls with the document.
        const Rect& cs = child->box.scrollBounds;
        const bool fixedEscaping = cpos == "fixed" && !absorbsFixed;
        const bool outOfFlow = cpos == "absolute" || cpos == "fixed";

        // Whatever this node clips never enlarges it (descendants still carry
        // their own hitBounds for pruning once the point is known to be inside).
        if (!clips) {
            if (nonEmpty(cb)) addTo(reach.grow, cb);
            addTo(reach.grow, absorbed);
            if (!fixedEscaping && nonEmpty(cs)) addTo(reach.scroll, cs);
            addTo(reach.scroll, absorbed);
        }
        // What escapes does enlarge it, clip or no clip — that is the whole
        // point, and the prune above consults exactly this rect.
        addTo(reach.grow, childAbs);
        addTo(reach.grow, childFixed);
        addTo(reach.scroll, childAbs);
        unionInto(escAbs, childAbs);
        unionInto(escFixed, childFixed);

        // Scrollable overflow of this node, clip or no clip (it is what a clip
        // scrolls through): the child's own scrollable overflow and anything
        // positioned against this node, plus an in-flow child's margin box.
        // (A display:none child's bounds come back empty; only its stale
        // margin box needs keeping out.)
        const std::string& display = styleVal(child, Prop::Display);
        const bool inLine = !outOfFlow && (child->isTextNode() || display.starts_with("inline") || display == "contents");
        if (!fixedEscaping && nonEmpty(cs)) reachRight(inLine ? contentRight : spillRight, cs);
        reachRight(spillRight, absorbed);
        if (!outOfFlow && !child->isTextNode() && display != "none")
            reachRight(contentRight, child->box.marginBox());
    }
    contentRight = std::max(contentRight, spillRight - node->box.padding.right);

    // Text an ellipsis cut short reached further before the cut.
    contentRight = std::max(contentRight, node->textOverflowReach);
    node->box.naturalWidth = std::max(node->box.contentRect.width, contentRight);

    // Children live in this node's content space, shifted by its scroll offset —
    // union in local content space first (translation-invariant width/height),
    // then lift into parent content space by (offX, offY).
    const float scrX = -node->scrollLeftPx();
    const float scrY = -node->scrollTopPx();
    if (const FlowExtents& g = reach.grow; !g.empty()) {
        lMinX = std::min(lMinX, g.minX + scrX); lMinY = std::min(lMinY, g.minY + scrY);
        lMaxX = std::max(lMaxX, g.maxX + scrX); lMaxY = std::max(lMaxY, g.maxY + scrY);
    }
    if (const FlowExtents& s = reach.scroll; !s.empty()) {
        sMinX = std::min(sMinX, s.minX + scrX); sMinY = std::min(sMinY, s.minY + scrY);
        sMaxX = std::max(sMaxX, s.maxX + scrX); sMaxY = std::max(sMaxY, s.maxY + scrY);
    }

    const float childOffX = offX + scrX;
    const float childOffY = offY + scrY;
    auto lift = [&](const Rect& r) { return shifted(r, childOffX, childOffY); };
    node->escapeAbsBounds = lift(escAbs);
    node->escapeFixedBounds = lift(escFixed);

    // In this node's own content space until the end.
    Rect bounds{lMinX, lMinY, lMaxX - lMinX, lMaxY - lMinY};
    Rect scrollBounds{sMinX, sMinY, sMaxX - sMinX, sMaxY - sMinY};

    // Fold in this node's own transform — its whole box + subtree move together,
    // mirroring hitTestRecursive's. What comes behind the eye has no bounds: it
    // may be hit anywhere, and scrolls as far as it did without the transform.
    css::Matrix3D seen;
    node->hitBounds3D = depth || plane;
    const Rect everywhere{-1e7f, -1e7f, 2e7f, 2e7f};
    if (!plane && seenThrough(node, lbx, lby, bw, bh, -offX, -offY, seen)) {
        node->hitBounds3D = depth || !seen.is2D();
        float r[4];
        if (seen.projectRect(bounds.x, bounds.y, bounds.width, bounds.height, r)) bounds = {r[0], r[1], r[2], r[3]};
        else bounds = everywhere;
        if (seen.projectRect(scrollBounds.x, scrollBounds.y, scrollBounds.width, scrollBounds.height, r))
            scrollBounds = {r[0], r[1], r[2], r[3]};
    }
    if (depth && !plane) {
        FlowExtents grow, scroll;
        if (!reach3D(node, seen, grow, scroll)) bounds = everywhere;
        else if (!grow.empty())
            unionInto(bounds, {grow.minX, grow.minY, grow.maxX - grow.minX, grow.maxY - grow.minY});
        if (!scroll.empty())
            unionInto(scrollBounds, {scroll.minX, scroll.minY, scroll.maxX - scroll.minX, scroll.maxY - scroll.minY});
    }

    node->hitBoundsLocal = {bounds.x, bounds.y, scrollBounds.x, scrollBounds.y};
    bounds.x += offX;
    bounds.y += offY;
    scrollBounds.x += offX;
    scrollBounds.y += offY;
    node->box.hitBounds = bounds;
    node->box.scrollBounds = scrollBounds;
    // The box position these bounds were derived against, so a later pass that
    // skips this subtree can tell how far its parent has since moved it.
    node->hitBoundsOriginX = node->box.contentRect.x;
    node->hitBoundsOriginY = node->box.contentRect.y;
    return bounds;
}

// Hit test with offset accumulation: positions are relative to parent content area,
// so we track the accumulated offset from the root.
// State carried down past a clipping ancestor the point fell outside of. While
// `active`, only boxes that escape that clip may be hit; `sawPositioned` and
// `sawFixedCB` record whether anything on the way down has since become the
// containing block the escapers were looking for, which would put them back
// inside the clip after all.
struct ClipEscape {
    bool active = false;
    bool sawPositioned = false;
    bool sawFixedCB = false;
};

// The viewport's scroll offset, already in the point: where a fixed box whose
// containing block is the viewport paints, relative to document space.
struct HitViewport {
    float scrollX = 0.0f;
    float scrollY = 0.0f;
};

// `placed`: the offsets are the node's own already, and the point is one of its
// own plane (hitDepth).
LayoutNode* hitTestRecursive(LayoutNode* node, float x, float y,
                              float offsetX, float offsetY,
                              const HitViewport& viewport, bool underFixedCB,
                              ClipEscape escape = {}, bool placed = false);

// Neither the node nor anything in it is painted.
bool outOfReach(const LayoutNode* node) {
    // display:none (no layout, no descendants to test).
    if (styleVal(node, Prop::Display) == "none") return true;
    // visibility:hidden still occupies space but is not hit-testable
    if (styleVal(node, Prop::Visibility) == "hidden") return true;
    // Flow-collapsed content (closed <details> body) has real geometry but
    // is never rendered or interactive — see -x-flow-collapse in block.cpp.
    if (styleVal(node, Prop::XFlowCollapse) == "collapse") return true;
    // Content past a line-clamp container's clamp point: likewise laid out
    // but neither painted nor interactive.
    if (node->box.clampHidden) return true;
    const AnchorPlacement* a = node->box.anchor.get();
    return a && a->hidden;
}

// From its parent's content origin to the one the node is painted against.
void settleOffset(const LayoutNode* node, const HitViewport& viewport, bool underFixedCB, float& offsetX,
                  float& offsetY) {
    const std::string& position = styleVal(node, Prop::Position);
    // A fixed box against the viewport stays put while the document and its
    // scrolling ancestors move: it sits at its ancestors' content origins
    // summed (where layout placed it) plus the viewport scroll, not at the
    // scroll-shifted offset the walk carried down.
    if (!underFixedCB && position == "fixed") {
        offsetX = viewport.scrollX;
        offsetY = viewport.scrollY;
        for (const LayoutNode* p = node->parent(); p; p = p->parent()) {
            offsetX += p->box.contentRect.x;
            offsetY += p->box.contentRect.y;
        }
    }
    // A sticky box, and all in it, is hit where the host's clamp paints it.
    if (position == "sticky") {
        float sdx = 0.0f, sdy = 0.0f;
        node->stickyOffsetPx(sdx, sdy);
        offsetX += sdx;
        offsetY += sdy;
    }
    // So is one its anchor has drawn along since it was laid out.
    if (const AnchorPlacement* a = node->box.anchor.get()) {
        offsetX += a->dx;
        offsetY += a->dy;
    }
}

// The planes of the node's 3D rendering context the point (x, y) is on, in
// paint order: the node's own, and those of its children. `above` takes the
// space the offsets are in to where the context's root is seen.
void collectPlanes(LayoutNode* node, float x, float y, float offsetX, float offsetY, const css::Matrix3D& above,
                   const HitViewport& viewport, std::vector<HitPlane>& out) {
    const LayoutBox& box = node->box;
    const float absX = box.contentRect.x + offsetX, absY = box.contentRect.y + offsetY;
    css::Matrix3D m;
    m = seenThrough(node, absX - box.padding.left - box.border.left, absY - box.padding.top - box.border.top,
                    box.fullWidth(), box.fullHeight(), offsetX, offsetY, m) ? above * m : above;
    HitPlane plane;
    plane.node = node;
    plane.offsetX = offsetX;
    plane.offsetY = offsetY;
    plane.own = holds3D(node);
    if (!(css::hidesBackface(node->computedStyle()) && css::facesAway(m)) &&
        m.unprojectToPlane(x, y, plane.x, plane.y)) {
        float px, py, pz, pw;
        m.mapPoint4(plane.x, plane.y, 0.0f, 1.0f, px, py, pz, pw);
        plane.z = pz / pw;
        out.push_back(plane);
    }
    if (!plane.own) return;

    struct Child { int z; bool stacked; LayoutNode* node; };
    std::vector<Child> children;
    for (LayoutNode* child : node->children())
        if (child && !outOfReach(child))
            children.push_back({getZIndex(child), isPositionedNode(child) || createsStackingContext(child), child});
    std::stable_sort(children.begin(), children.end(), [](const Child& a, const Child& b) {
        return a.z != b.z ? a.z < b.z : a.stacked < b.stacked;
    });
    for (const Child& c : children) {
        float ox = absX - node->scrollLeftPx(), oy = absY - node->scrollTopPx();
        settleOffset(c.node, viewport, true, ox, oy);
        collectPlanes(c.node, x, y, ox, oy, m, viewport, out);
    }
}

// hitTestRecursive of the root of a 3D rendering context: the nearest of its
// planes that is hit.
LayoutNode* hitDepth(LayoutNode* root, float x, float y, float offsetX, float offsetY, const HitViewport& viewport) {
    std::vector<HitPlane> planes;
    collectPlanes(root, x, y, offsetX, offsetY, css::Matrix3D{}, viewport, planes);
    sortNearestFirst(planes);
    for (const HitPlane& p : planes) {
        if (!p.own) {
            if (LayoutNode* hit = hitTestRecursive(p.node, p.x, p.y, p.offsetX, p.offsetY, viewport, true, {}, true))
                return hit;
            continue;
        }
        const LayoutBox& box = p.node->box;
        const float absX = box.contentRect.x + p.offsetX, absY = box.contentRect.y + p.offsetY;
        const float bx = absX - box.padding.left - box.border.left, by = absY - box.padding.top - box.border.top;
        if (p.x >= bx && p.x < bx + box.fullWidth() && p.y >= by && p.y < by + box.fullHeight() &&
            styleVal(p.node, Prop::PointerEvents) != "none" &&
            onOwnLines(p.node, p.x, p.y, p.offsetX, p.offsetY, absX, absY))
            return p.node;
    }
    return nullptr;
}

LayoutNode* hitTestRecursive(LayoutNode* node, float x, float y,
                              float offsetX, float offsetY,
                              const HitViewport& viewport, bool underFixedCB,
                              ClipEscape escape, bool placed) {
    if (!node) return nullptr;
    if (!placed) {
        if (outOfReach(node)) return nullptr;
        settleOffset(node, viewport, underFixedCB, offsetX, offsetY);
    }

    // Descending past a clip the point is outside of: this box is reachable
    // only if it is the out-of-flow box that escaped it.
    if (escape.active) {
        const std::string& pos = styleVal(node, Prop::Position);
        if ((pos == "fixed" && !escape.sawFixedCB) ||
            (pos == "absolute" && !escape.sawPositioned))
            escape = {};                       // escaped — hittable from here down
        else {
            escape.sawPositioned |= isPositionedNode(node);
            escape.sawFixedCB |= establishesFixedContainingBlock(node);
        }
    }

    // pointer-events:none makes *this node* non-hittable, but descendants
    // with pointer-events:auto must still be reachable. Track it and skip
    // returning `node` below — children are still traversed normally.
    bool pointerEventsNone = (styleVal(node, Prop::PointerEvents) == "none");

    // Subtree prune: box.hitBounds (cached at layout time) is the union of this
    // node and every descendant, in the same space as the incoming point + the
    // accumulated offset. If the point is outside it, nothing here can be hit —
    // skip the whole branch without the per-node alloc/sort/recursion below.
    // width < 0 is the "not computed" sentinel (e.g. hitTest without a layout
    // pass); pruning is skipped then and the full walk runs as before. So it
    // is above a fixed box still looking for its containing block: that box
    // is in hitBounds where layout put it, but it paints wherever the scroll
    // offsets have since left it, so only its own bounds can rule it out.
    const Rect& hb = node->box.hitBounds;
    if (hb.width >= 0.0f && node->escapeFixedBounds.width < 0.0f && !node->hitBounds3D && !placed &&
        (x < hb.x + offsetX || x >= hb.x + offsetX + hb.width ||
         y < hb.y + offsetY || y >= hb.y + offsetY + hb.height))
        return nullptr;

    // The root of a 3D rendering context holds every escaping box in it.
    if (!placed && holds3D(node)) return escape.active ? nullptr : hitDepth(node, x, y, offsetX, offsetY, viewport);

    // Compute this node's absolute content position
    float absX = node->box.contentRect.x + offsetX;
    float absY = node->box.contentRect.y + offsetY;

    // Border box bounds
    float bx = absX - node->box.padding.left - node->box.border.left;
    float by = absY - node->box.padding.top - node->box.border.top;
    float bw = node->box.fullWidth();
    float bh = node->box.fullHeight();

    // The point of the box's own plane that is seen at (x, y). Through scale(0)
    // or edge on, nothing of it is, nor from behind when it hides its back.
    float testX = x, testY = y;
    if (css::Matrix3D seen; !placed && seenThrough(node, bx, by, bw, bh, offsetX, offsetY, seen) &&
                            (!seen.unprojectToPlane(x, y, testX, testY) ||
                             (css::facesAway(seen) && css::hidesBackface(node->computedStyle()))))
        return nullptr;

    bool insideBounds =
        (testX >= bx && testX < bx + bw && testY >= by && testY < by + bh);

    // If this element clips descendants and the point is outside its border
    // box, its own content is out of reach. Out-of-flow descendants whose
    // containing block is above this node are NOT clipped by it, though — a
    // `position: fixed` submenu hanging outside its `overflow: auto` panel is
    // the everyday case — so descend for those and nothing else. With
    // overflow:visible, we still descend in case positioned children extend
    // past our bounds.
    if (!insideBounds && clipsHitTesting(node)) {
        const bool couldEscape = node->escapeAbsBounds.width >= 0.0f ||
                                 node->escapeFixedBounds.width >= 0.0f;
        if (!couldEscape) return nullptr;
        escape.active = true;
        escape.sawPositioned = isPositionedNode(node);
        escape.sawFixedCB = establishesFixedContainingBlock(node);
    }

    // Sort children by CSS stacking order for hit testing (topmost first).
    // Per CSS: positioned elements paint above non-positioned; within the same
    // category, higher z-index paints above lower; equal z-index uses source order
    // (later paints on top). Hit testing reverses paint order so the topmost
    // (last-painted) element is tested first.
    auto children = node->children();

    // Children's positions are relative to this node's content area, offset
    // by this element's scroll position (scrollLeft/scrollTop shift the
    // visible content in the opposite direction).
    float childOffsetX = absX - node->scrollLeftPx();
    float childOffsetY = absY - node->scrollTopPx();
    const bool childUnderFixedCB = underFixedCB || establishesFixedContainingBlock(node);

    // Of a long run of block children, those the point can be on.
    std::vector<LayoutNode*> under;
    const bool listed = flowChildrenAt(node, testX - childOffsetX, testY - childOffsetY, under);
    for (LayoutNode* child : under)
        if (LayoutNode* hit = hitTestRecursive(child, testX, testY, childOffsetX, childOffsetY, viewport,
                                               childUnderFixedCB, escape))
            return hit;
    if (listed) children = {};

    // Fast path: when no child is positioned and every child's z-index is
    // auto/0 (the overwhelmingly common case), paint order == source order, so
    // hit order is simply reverse source order — no per-hit vector alloc + sort
    // needed. Only fall back to the full stacking sort when some child is
    // positioned or z-ordered.
    bool needsSort = false;
    for (auto* child : children) {
        if (!child) continue;
        if (isPositionedNode(child) || getZIndex(child) != 0) { needsSort = true; break; }
    }

    if (!needsSort) {
        for (size_t i = children.size(); i-- > 0; ) {
            LayoutNode* hit = hitTestRecursive(children[i], testX, testY,
                                                childOffsetX, childOffsetY,
                                                viewport, childUnderFixedCB, escape);
            if (hit) return hit;
        }
        // No child hit — fall through to the self-test below.
    } else {

    struct ZChild { int z; bool positioned; size_t srcIdx; LayoutNode* node; };
    std::vector<ZChild> zChildren;
    zChildren.reserve(children.size());
    for (size_t i = 0; i < children.size(); ++i) {
        auto* child = children[i];
        int z = 0;
        bool pos = false;
        if (child) {
            z = getZIndex(child);
            pos = isPositionedNode(child);
        }
        zChildren.push_back({z, pos, i, child});
    }

    std::stable_sort(zChildren.begin(), zChildren.end(),
        [](const ZChild& a, const ZChild& b) {
            if (a.z != b.z) return a.z > b.z;           // higher z-index first
            if (a.positioned != b.positioned) return a.positioned; // positioned above non-positioned
            return a.srcIdx > b.srcIdx;                  // later source order first
        });

    for (auto& zc : zChildren) {
        LayoutNode* hit = hitTestRecursive(zc.node, testX, testY,
                                            childOffsetX, childOffsetY,
                                            viewport, childUnderFixedCB, escape);
        if (hit) return hit;
    }

    } // end stacking-sort path

    // No child hit — this node is the deepest match only if the point is
    // actually inside its bounds (overflow:visible descendants may have
    // extended us past the border box, but the node itself is not hittable
    // there). pointer-events:none keeps this node out of the result even
    // when the point is inside.
    if (insideBounds && !pointerEventsNone && !escape.active &&
        onOwnLines(node, testX, testY, offsetX, offsetY, absX, absY)) return node;
    return nullptr;
}

} // anonymous namespace

LayoutNode* hitTest(LayoutNode* root, float x, float y,
                    float viewportScrollX, float viewportScrollY) {
    return hitTestRecursive(root, x, y, 0.0f, 0.0f,
                            HitViewport{viewportScrollX, viewportScrollY}, false);
}

LayoutNode* hitTestSubtree(LayoutNode* node, float x, float y) {
    if (!node) return nullptr;
    // The parent's content origin as layout placed it: the plain sum of
    // contentRect origins, no ancestor scroll and no ancestor clip — the same
    // space layoutAbsoluteElements positions a fixed box in.
    float offX = 0.0f, offY = 0.0f;
    for (LayoutNode* p = node->parent(); p; p = p->parent()) {
        offX += p->box.contentRect.x;
        offY += p->box.contentRect.y;
    }
    return hitTestRecursive(node, x, y, offX, offY, HitViewport{}, false);
}

void markDirty(LayoutNode* node) {
    if (!node) return;
    node->box.dirty = true;
    node->cachedMinContentW = -1.0f;
    node->cachedMaxContentW = node->crossContentW = -1.0f;
    node->measuredAtW = std::numeric_limits<float>::quiet_NaN();
    node->gridNaturalOuterH = std::numeric_limits<float>::quiet_NaN();
    node->gridNaturalContentH = std::numeric_limits<float>::quiet_NaN();
    node->gridNaturalContentW = std::numeric_limits<float>::quiet_NaN();
    node->flexNaturalCross = -1.0f;
    node->subtreeHasPositioned = -1;
    // Walk all the way to the root. Stopping at the first already-dirty
    // ancestor would assume every dirty node eventually reaches layoutNode()
    // and has its flag cleared — which is false for the structural nodes some
    // formatting contexts position by hand (table rows and row groups get
    // their boxes written directly by layoutTable, never via layoutNode). Such
    // a node stays dirty forever and would swallow the walk, leaving the
    // container above it clean and its whole subtree skipped as unchanged.
    // Intrinsic widths are content-based, so the same walk is what keeps the
    // ancestors' cachedMin/MaxContentW honest.
    noteFlowSelfDirty(node);
    const LayoutNode* below = node;
    for (LayoutNode* p = node->parent(); p; below = p, p = p->parent()) {
        noteFlowDirty(p, below);
        p->box.dirty = true;
        p->cachedMinContentW = -1.0f;
        p->cachedMaxContentW = p->crossContentW = -1.0f;
        p->measuredAtW = std::numeric_limits<float>::quiet_NaN();
        p->gridNaturalOuterH = std::numeric_limits<float>::quiet_NaN();
        p->gridNaturalContentH = std::numeric_limits<float>::quiet_NaN();
        p->gridNaturalContentW = std::numeric_limits<float>::quiet_NaN();
        p->flexNaturalCross = -1.0f;
        p->subtreeHasPositioned = -1;
    }
}

void layoutTreeIncremental(LayoutNode* root, float viewportWidth, TextMetrics& metrics) {
    layoutTree(root, viewportWidth, metrics);
}

// Layout-affecting properties: if any of these change, relayout is needed.
// Properties not in this set only need repaint.
static const std::vector<std::string_view>& layoutProperties() {
    static const std::vector<std::string_view> props = {
        "display", "position", "float", "clear",
        "width", "height", "min-width", "min-height", "max-width", "max-height",
        "margin-top", "margin-right", "margin-bottom", "margin-left",
        "padding-top", "padding-right", "padding-bottom", "padding-left",
        "border-top-width", "border-right-width", "border-bottom-width", "border-left-width",
        "border-top-style", "border-right-style", "border-bottom-style", "border-left-style",
        "box-sizing", "overflow",
        "flex-direction", "flex-wrap", "justify-content", "align-items", "align-content",
        "align-self", "justify-items", "justify-self", "flex-grow", "flex-shrink", "flex-basis", "order",
        "gap", "row-gap", "column-gap",
        "grid-template-columns", "grid-template-rows", "grid-auto-columns", "grid-auto-rows", "grid-auto-flow", "grid-area",
        "grid-row-start", "grid-row-end", "grid-column-start", "grid-column-end",
        "aspect-ratio", "line-clamp", "-webkit-line-clamp",
        "contain", "container-type", "content-visibility", "contain-intrinsic-width", "contain-intrinsic-height",
        "font-size", "font-family", "font-weight", "line-height",
        "font-feature-settings", "font-kerning", "font-variant-numeric", "font-variant-ligatures", "font-variant-caps",
        "font-variant-east-asian", "font-variant-position", "font-variant-alternates",
        "font-synthesis-weight", "font-synthesis-style", "font-synthesis-small-caps",
        "font-stretch", "font-optical-sizing", "font-variation-settings", "font-size-adjust",
        "white-space", "text-wrap-style", "text-align", "vertical-align",
        "top", "right", "bottom", "left",
        "anchor-name", "anchor-scope", "position-anchor", "position-area",
        "position-try-fallbacks", "position-try-order", "position-visibility",
        "column-count", "column-width",
        "table-layout", "border-collapse", "border-spacing",
        "writing-mode", "direction",
        "word-break", "overflow-wrap", "text-overflow",
        "hyphens", "hyphenate-character", "hyphenate-limit-chars", "hyphenate-limit-lines", "line-break",
        "text-align-last", "text-justify", "text-autospace", "text-spacing-trim",
        "text-transform", "letter-spacing", "word-spacing", "text-indent", "tab-size",
        "hanging-punctuation", "text-emphasis-style", "text-emphasis-position",
        "initial-letter", "text-box-trim", "text-box-edge", "baseline-source", "ruby-position", "ruby-align",
        "ruby-merge", "ruby-overhang",
        "math-style", "math-shift", "math-depth",
    };
    return props;
}

namespace {
bool boxIsCleared(const LayoutBox& b);

void collectLayoutChildren(LayoutNode* node, std::vector<LayoutNode*>& result, int depth) {
    if (!node || depth > 64) return;
    if (auto* before = node->pseudoBefore()) {
        result.push_back(before);
    }
    for (auto* child : node->children()) {
        if (!child) continue;
        if (!child->isTextNode()) {
            if (styleVal(child, Prop::Display) == "contents") {
                // It has no box; one from before it became contents is gone.
                if (!boxIsCleared(child->box)) {
                    child->box = LayoutBox{};
                    child->flowMemo.reset();
                    child->clearedPass = currentLayoutPass();
                }
                collectLayoutChildren(child, result, depth + 1);
                continue;
            }
        }
        result.push_back(child);
    }
    if (auto* after = node->pseudoAfter()) {
        result.push_back(after);
    }
}
}  // namespace

std::vector<LayoutNode*> getLayoutChildren(LayoutNode* node) {
    std::vector<LayoutNode*> result;
    if (node && skipsContents(node)) return result;
    collectLayoutChildren(node, result, 0);
    return result;
}

namespace {
// A box that holds nothing from a previous layout: cleared (dirty, empty) and
// never laid out since. Its descendants were cleared along with it.
bool boxIsCleared(const LayoutBox& b) {
    return b.dirty && b.contentRect.x == 0.0f && b.contentRect.y == 0.0f &&
           b.contentRect.width == 0.0f && b.contentRect.height == 0.0f &&
           b.margin.top == 0.0f && b.margin.right == 0.0f &&
           b.margin.bottom == 0.0f && b.margin.left == 0.0f &&
           b.padding.top == 0.0f && b.padding.right == 0.0f &&
           b.padding.bottom == 0.0f && b.padding.left == 0.0f &&
           b.border.top == 0.0f && b.border.right == 0.0f &&
           b.border.bottom == 0.0f && b.border.left == 0.0f &&
           b.naturalWidth == 0.0f && b.naturalHeight == 0.0f &&
           b.flowHeight < 0.0f && !b.textTruncated && !b.clampHidden &&
           !hasBaseline(b.baselineOffset) && !hasBaseline(b.firstBaselineOffset) &&
           b.inlineExtentAbove < 0.0f && b.inlineExtentBelow < 0.0f &&
           b.hitBounds.width < 0.0f && b.hitBounds.height < 0.0f &&
           b.scrollBounds.width < 0.0f && b.scrollBounds.height < 0.0f &&
           b.textRuns.empty() && b.lineBoxes.empty() && b.escapedFloats.empty() &&
           b.partBoxes.empty() && b.fragments.empty();
}

// Whether there was anything to clear.
bool clearDescendants(LayoutNode* node) {
    bool any = false;
    auto clearOne = [&any](LayoutNode* c) {
        if (!c || boxIsCleared(c->box)) return;
        any = true;
        c->box = LayoutBox{};
        c->flowMemo.reset();
        clearDescendants(c);
    };
    clearOne(node->pseudoBefore());
    for (auto* child : node->children()) clearOne(child);
    clearOne(node->pseudoAfter());
    return any;
}
} // namespace

void clearHiddenBox(LayoutNode* node) {
    if (!node) return;
    node->box = LayoutBox{};
    node->flowMemo.reset();
    if (clearDescendants(node)) node->clearedPass = currentLayoutPass();
}

bool needsRelayout(std::initializer_list<std::string_view> changedProperties) {
    auto& lp = layoutProperties();
    for (auto prop : changedProperties) {
        for (auto lProp : lp) {
            if (prop == lProp) return true;
        }
    }
    return false;
}

} // namespace htmlayout::layout
