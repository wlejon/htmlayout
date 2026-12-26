// How far a box and everything in it reach: hitBounds and scrollBounds, what
// can be scrolled to (naturalWidth, naturalHeight), and what looks for its
// containing block further up. Run once at the end of every layout.
#include "layout/subtree_bounds.h"
#include "css/transform.h"
#include "layout/box_rules.h"
#include "layout/formatting_context.h"
#include "layout/hit_3d.h"
#include "layout/long_flow.h"
#include "layout/replaced_size.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"
#include <algorithm>
#include <span>
#include <string>

namespace htmlayout::layout {

namespace {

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

}  // namespace

ScrollsBack scrollsBack(const LayoutNode* node) {
    const std::string& mode = styleVal(node, Prop::WritingMode);
    const bool vertical = mode.starts_with("vertical") || mode.starts_with("sideways");
    bool lines = (styleVal(node, Prop::Direction) == "rtl") != (mode == "sideways-lr");
    bool stack = mode == "vertical-rl" || mode == "sideways-rl";
    if (isScrollContainer(node) && styleVal(node, Prop::Display).ends_with("flex")) {
        const std::string& way = styleVal(node, Prop::FlexDirection);
        const bool column = way.starts_with("column");
        if (way.ends_with("-reverse")) (column ? stack : lines) ^= true;
        if (styleVal(node, Prop::FlexWrap).find("wrap-reverse") != std::string::npos) (column ? lines : stack) ^= true;
    }
    return vertical ? ScrollsBack{stack, lines} : ScrollsBack{lines, stack};
}


void startOfMarginBox(const LayoutNode* node, ScrollsBack back, const LayoutNode* child, float& x, float& y) {
    const LayoutBox& b = child->box;
    const Rect box = b.marginBox();
    x = box.x;
    y = box.y;
    if (!(back.left && x + b.margin.left < 0.0f) && !(back.up && y + b.margin.top < 0.0f)) return;
    float fontSize = resolveLength(styleVal(child, Prop::FontSize), 16.0f, 16.0f);
    if (fontSize <= 0.0f) fontSize = 16.0f;
    const Edges set = resolveEdges(child, kMarginProps, node->box.contentRect.width, fontSize);
    if (back.left) x = std::min(x, x + b.margin.left - set.left);
    if (back.up) y = std::min(y, y + b.margin.top - set.top);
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
    // but this node's own scrollable extent (naturalWidth, naturalHeight) has to
    // be known before its scroll offset can be clamped against it.
    FlowReach reach;                            // hitBounds and scrollBounds contributions
    const auto addTo = [](FlowExtents& to, const Rect& r) {
        if (r.width >= 0.0f) to.add(r.x, r.y, r.x + r.width, r.y + r.height);
    };
    Rect escAbs{0.0f, 0.0f, -1.0f, -1.0f};      // still travelling up
    Rect escFixed{0.0f, 0.0f, -1.0f, -1.0f};
    // This node's own scrollable overflow: how far its content reaches.
    // A long run of block children that did not all change folds itself.
    if (depth && node->flowMemo) node->flowMemo->hitsKnown = false;
    const FlowFold fold = depth ? FlowFold::None : foldFlowHitBounds(node, computeSubtreeHitBounds, reach);
    // The flow has the end padding after it; what only sticks out of the flow
    // (a negative margin, a positioned box, a child's own overflow) reaches into
    // that padding first, and is overflow from the padding's edge on
    // (css-overflow-3 §2.2).
    float contentRight = reach.right;
    float spillRight = reach.spill;
    // Anything's reach, to the right and down, and the floats' margin boxes'.
    float anyRight = reach.scroll.empty() ? 0.0f : reach.scroll.maxX;
    float anyBottom = reach.scroll.empty() ? 0.0f : reach.scroll.maxY;
    float floatBottom = 0.0f;
    float anyLeft = reach.scroll.empty() ? 0.0f : reach.scroll.minX;
    float anyTop = reach.scroll.empty() ? 0.0f : reach.scroll.minY;
    const ScrollsBack back = scrollsBack(node);
    // And to the left and up, of margin boxes and lines.
    float flowLeft = reach.left, flowTop = 0.0f;
    if (clips) reach = FlowReach{};
    const auto children = fold == FlowFold::Folded ? std::span<LayoutNode* const>{} : node->children();
    auto reachRight = [](float& to, const Rect& r) {
        if (r.width >= 0.0f) to = std::max(to, r.x + r.width);
    };
    auto reachAny = [&](const Rect& r) {
        if (r.width < 0.0f) return;
        anyRight = std::max(anyRight, r.x + r.width);
        anyBottom = std::max(anyBottom, r.y + r.height);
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

        const Rect& cs = child->box.scrollBounds;
        // A fixed child still looking for its containing block is not
        // document content; anything else scrolls with the document. An
        // absolute one is its containing block's to scroll to, or the root's.
        const bool escaping = (cpos == "fixed" && !absorbsFixed) || (cpos == "absolute" && !absorbsAbs && node->parent());
        const bool outOfFlow = cpos == "absolute" || cpos == "fixed";

        // Whatever this node clips never enlarges it (descendants still carry
        // their own hitBounds for pruning once the point is known to be inside).
        if (!clips) {
            if (nonEmpty(cb)) addTo(reach.grow, cb);
            addTo(reach.grow, absorbed);
            if (!escaping && nonEmpty(cs)) addTo(reach.scroll, cs);
            addTo(reach.scroll, absorbed);
        }
        // What escapes does enlarge it, clip or no clip — that is the whole
        // point, and the prune above consults exactly this rect.
        addTo(reach.grow, childAbs);
        addTo(reach.grow, childFixed);
        if (!node->parent()) {
            addTo(reach.scroll, childAbs);
            reachAny(childAbs);
        }
        unionInto(escAbs, childAbs);
        unionInto(escFixed, childFixed);

        // Scrollable overflow of this node, clip or no clip (it is what a clip
        // scrolls through): the child's own scrollable overflow and anything
        // positioned against this node, plus an in-flow child's margin box.
        // (A display:none child's bounds come back empty; only its stale
        // margin box needs keeping out.)
        const std::string& display = styleVal(child, Prop::Display);
        const bool inLine = !outOfFlow && (child->isTextNode() || display.starts_with("inline") || display == "contents");
        if (!escaping && nonEmpty(cs)) {
            reachRight(inLine ? contentRight : spillRight, cs);
            if (inLine) flowLeft = std::min(flowLeft, cs.x);
            reachAny(cs);
            anyLeft = std::min(anyLeft, cs.x);
            anyTop = std::min(anyTop, cs.y);
        }
        reachRight(spillRight, absorbed);
        reachAny(absorbed);
        if (nonEmpty(absorbed)) {
            anyLeft = std::min(anyLeft, absorbed.x);
            anyTop = std::min(anyTop, absorbed.y);
        }
        if (!outOfFlow && !child->isTextNode() && display != "none") {
            const Rect margins = child->box.marginBox();
            if (margins.width >= 0.0f && (back.left || back.up)) {
                float x = 0.0f, y = 0.0f;
                startOfMarginBox(node, back, child, x, y);
                flowLeft = std::min(flowLeft, x);
                flowTop = std::min(flowTop, y);
            }
            reachRight(contentRight, margins);
            if (styleVal(child, Prop::Float) != "none") floatBottom = std::max(floatBottom, margins.y + margins.height);
        }
    }
    // Only a scroll container has its flow's margins, and the padding after
    // them, to scroll to; from any other the boxes themselves stick out.
    // (A line is as high as its line box, whatever its text is.)
    const bool scrolls = isScrollContainer(node);
    for (const LayoutBox::LineBoxRecord& line : node->box.lineBoxes) anyBottom = std::max(anyBottom, line.top + line.height);
    contentRight = scrolls ? std::max(contentRight, spillRight - node->box.padding.right)
                           : anyRight - node->box.padding.right;
    const float contentBottom = std::max(anyBottom - node->box.padding.bottom,
                                         scrolls ? std::max(node->box.flowExtent, floatBottom) : 0.0f);

    // Text an ellipsis cut short reached further before the cut.
    contentRight = std::max(contentRight, node->textOverflowReach);
    node->box.naturalWidth = std::max(node->box.contentRect.width, contentRight);
    node->box.naturalHeight = std::max(node->box.contentRect.height, contentBottom);
    node->box.naturalLeft = node->box.naturalTop = 0.0f;
    if (back.left || back.up) {
        const Edges& p = node->box.padding;
        if (back.left) {
            node->box.naturalLeft = std::max(0.0f, -std::min(anyLeft + p.left, scrolls ? flowLeft : 0.0f));
            node->box.naturalWidth = node->box.contentRect.width;
        }
        if (back.up) {
            node->box.naturalTop = std::max(0.0f, -std::min(anyTop + p.top, scrolls ? flowTop : 0.0f));
            node->box.naturalHeight = node->box.contentRect.height;
        }
    }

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

}  // namespace htmlayout::layout
