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
#include "layout/subtree_bounds.h"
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


// The z-index, when it is a number and the box takes one: positioned boxes do,
// and the items of a flex or grid container.
bool takesZIndex(const LayoutNode* node, int& out) {
    const std::string& z = styleVal(node, Prop::ZIndex);
    if (z.empty() || z == "auto") return false;
    if (!isPositionedNode(node)) {
        const LayoutNode* parent = node->parent();
        if (!parent) return false;
        const std::string& d = styleVal(parent, Prop::Display);
        if (!d.ends_with("flex") && !d.ends_with("grid")) return false;
    }
    try { out = std::stoi(z); } catch (...) { return false; }
    return true;
}

// The same with auto as 0, for ordering.
int getZIndex(const LayoutNode* node) {
    int z = 0;
    return takesZIndex(node, z) ? z : 0;
}

// Check if an element creates a stacking context
bool createsStackingContext(const LayoutNode* node) {
    const std::string& pos = styleVal(node, Prop::Position);
    // position:fixed and position:sticky always create a stacking context
    if (pos == "fixed" || pos == "sticky") return true;
    // Others with a z-index of their own
    if (int z = 0; takesZIndex(node, z)) return true;
    // What fixed boxes are placed against, and what keeps depth
    if (establishesFixedContainingBlock(node) || holds3D(node)) return true;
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
    const auto& style = node->computedStyle();
    for (const char* name : {"backdrop-filter", "clip-path", "mask-image"})
        if (auto it = style.find(name); it != style.end() && !it->second.empty() && it->second != "none") return true;
    auto blend = style.find("mix-blend-mode");
    return blend != style.end() && !blend->second.empty() && blend->second != "normal";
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
    const HitFilter* accept = nullptr;  // null: as pointer-events says

    bool takes(const LayoutNode* node) const {
        return accept ? (*accept)(node) : styleVal(node, Prop::PointerEvents) != "none";
    }
};

// `placed`: the offsets are the node's own already, and the point is one of its
// own plane (hitDepth).
LayoutNode* hitTestRecursive(LayoutNode* node, float x, float y,
                              float offsetX, float offsetY,
                              const HitViewport& viewport, bool underFixedCB,
                              ClipEscape escape = {}, bool placed = false);

// The topmost of what is hit in a stacking context so far, and how high up in
// the context's painting order it lies (CSS 2.1 Appendix E): below what is in
// the flow for a negative z-index, above it for whatever is positioned or a
// stacking context of its own, wherever in the context's flow it stands. The
// walk goes from the last painted to the first, so of two at one level the
// first found stays.
struct TopHit {
    static constexpr int64_t kFlow = 0;
    static int64_t raised(int z) { return z < 0 ? int64_t{z} : int64_t{z} + 1; }

    LayoutNode* node = nullptr;
    int64_t level = kFlow;

    void take(LayoutNode* hit, int64_t at) {
        if (!hit || (node && level >= at)) return;
        node = hit;
        level = at;
    }
};

// How a box is painted: with the flow it stands in, lifted out of it as a
// positioned box without a stacking context, or as the root of one.
enum class Painted { InFlow, Lifted, AsContext };

void hitWalk(LayoutNode* node, float x, float y, float offsetX, float offsetY, const HitViewport& viewport,
             bool underFixedCB, ClipEscape escape, bool placed, Painted how, TopHit& top);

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
        if (pw > 0.0f) {
            const float z = pz / pw;
            if (std::isfinite(z)) {
                plane.z = z;
                out.push_back(plane);
            }
        }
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
            onOwnLines(p.node, p.x, p.y, p.offsetX, p.offsetY, absX, absY) && viewport.takes(p.node))
            return p.node;
    }
    return nullptr;
}

// What is hit in `node` as a stacking context of its own.
LayoutNode* hitTestRecursive(LayoutNode* node, float x, float y,
                              float offsetX, float offsetY,
                              const HitViewport& viewport, bool underFixedCB,
                              ClipEscape escape, bool placed) {
    TopHit top;
    hitWalk(node, x, y, offsetX, offsetY, viewport, underFixedCB, escape, placed, Painted::AsContext, top);
    return top.node;
}

// Adds what is hit in `node` to what is hit in the stacking context it stands
// in, or makes itself (Painted::AsContext).
void hitWalk(LayoutNode* node, float x, float y, float offsetX, float offsetY, const HitViewport& viewport,
             bool underFixedCB, ClipEscape escape, bool placed, Painted how, TopHit& top) {
    if (!node) return;
    const float parentX = offsetX, parentY = offsetY;
    const ClipEscape handed = escape;
    if (!placed) {
        if (outOfReach(node)) return;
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
        return;

    // One that is lifted out of the flow: what is in a stacking context counts
    // as one at its level; a positioned box that makes none is painted as one,
    // but for what is lifted out of it in turn.
    if (how == Painted::InFlow && !node->isTextNode()) {
        if (createsStackingContext(node)) {
            top.take(hitTestRecursive(node, x, y, parentX, parentY, viewport, underFixedCB, handed),
                     TopHit::raised(getZIndex(node)));
            return;
        }
        if (isPositionedNode(node)) {
            TopHit own;
            hitWalk(node, x, y, parentX, parentY, viewport, underFixedCB, handed, false, Painted::Lifted, own);
            top.take(own.node, own.level == TopHit::kFlow ? TopHit::raised(0) : own.level);
            return;
        }
    }

    // The root of a 3D rendering context holds every escaping box in it.
    if (!placed && holds3D(node)) {
        if (!escape.active) top.take(hitDepth(node, x, y, offsetX, offsetY, viewport), TopHit::kFlow);
        return;
    }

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
        return;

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
        if (!couldEscape) return;
        escape.active = true;
        escape.sawPositioned = isPositionedNode(node);
        escape.sawFixedCB = establishesFixedContainingBlock(node);
    }

    // From the last painted to the first.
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
    const auto look = [&](LayoutNode* child) {
        hitWalk(child, testX, testY, childOffsetX, childOffsetY, viewport, childUnderFixedCB, escape, false, Painted::InFlow, top);
    };
    for (LayoutNode* child : under) look(child);
    if (!listed)
        for (size_t i = children.size(); i-- > 0;) look(children[i]);

    // The node itself lies under all that is in it, but for what a negative
    // z-index has put below the flow of a context further out. It is the match
    // only if the point is actually inside its bounds (overflow:visible
    // descendants may have extended us past the border box, but the node itself
    // is not hittable there). pointer-events:none keeps this node out of the
    // result even when the point is inside, though not its descendants.
    if ((how != Painted::AsContext || !top.node) && insideBounds && !escape.active &&
        onOwnLines(node, testX, testY, offsetX, offsetY, absX, absY) && viewport.takes(node))
        top.take(node, TopHit::kFlow);
}

} // anonymous namespace

LayoutNode* hitTest(LayoutNode* root, float x, float y,
                    float viewportScrollX, float viewportScrollY, const HitFilter& accept) {
    return hitTestRecursive(root, x, y, 0.0f, 0.0f,
                            HitViewport{viewportScrollX, viewportScrollY, accept ? &accept : nullptr}, false);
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
           b.naturalWidth == 0.0f && b.naturalHeight == 0.0f && b.flowExtent == 0.0f &&
           b.naturalLeft == 0.0f && b.naturalTop == 0.0f &&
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
