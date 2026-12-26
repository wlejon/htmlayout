#include "layout/formatting_context.h"
#include "layout/abs_internal.h"
#include "layout/anchor.h"
#include "layout/box_rules.h"
#include "layout/containment.h"
#include "layout/flow_axes.h"
#include "layout/grid_place.h"
#include "layout/long_flow.h"
#include "layout/replaced_size.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"
#include "layout/table.h"
#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace htmlayout::layout {

using layout::styleVal;

// ============================================================
// Post-layout pass: position absolute/fixed elements
// ============================================================

namespace {

// Resolve a dimension: nullopt means auto/none/empty (unspecified).
// Specified-ness must be kept separate from the value — offsets like
// top:-40px are valid negative lengths and must not read as "auto".
std::optional<float> resolveDimAbs(const std::string& value, float available, float fontSize) {
    if (value.empty() || value == "auto" || value == "none") return std::nullopt;
    return resolveLength(value, available, fontSize);
}

// Whether a node is the containing block of its absolute descendants: a
// positioned one, and one that is its fixed descendants' too.
bool isContainingBlock(const LayoutNode* node) {
    const std::string& pos = styleVal(node, Prop::Position);
    return pos == "relative" || pos == "absolute" || pos == "fixed" || pos == "sticky" ||
           establishesFixedContainingBlock(node);
}

// The nearest ancestor that is the containing block of an absolute or fixed
// box; null for the viewport (the initial containing block), which is the top
// layer's always.
LayoutNode* findContainingBlock(const LayoutNode* node, bool fixed) {
    if (node->paintsInTopLayer()) return nullptr;
    for (LayoutNode* p = node->parent(); p; p = p->parent())
        if (fixed ? establishesFixedContainingBlock(p) : isContainingBlock(p)) return p;
    return nullptr;
}

} // anonymous namespace

float placeAligned(const css::SelfAlignment& align, const AlignedSpan& span, float boxSize) {
    const auto [lo, hi, blockLo, blockHi, anchorMid, endFirst] = span;
    float at = lo;
    switch (align.at) {
        case css::SelfAlign::Hi: at = hi - boxSize; break;
        case css::SelfAlign::Center: at = (lo + hi - boxSize) * 0.5f; break;
        case css::SelfAlign::AnchorCenter: at = anchorMid - boxSize * 0.5f; break;
        default: break;
    }
    if (align.unsafe_) return at;
    if (align.safe && boxSize > hi - lo) at = endFirst ? hi - boxSize : lo;
    const float limitLo = std::min(lo, blockLo), limitHi = std::max(hi, blockHi);
    if (boxSize > limitHi - limitLo) return endFirst ? limitHi - boxSize : limitLo;
    return std::max(limitLo, std::min(at, limitHi - boxSize));
}

// Layout and position a single absolute/fixed child.
void layoutAbsoluteChild(LayoutNode* child, const AbsoluteBlock& cb, TextMetrics& metrics,
                         const AlignedAxes* byCaller) {
    const LayoutNode* blockNode = cb.node;
    if (!blockNode)
        for (blockNode = child; blockNode->parent();) blockNode = blockNode->parent();
    // All of it is worked out in the terms of the containing block's flow.
    if (flowsInUse()) restoreFlows(child);
    const FlowMode flow = flowOf(blockNode);
    const FlowScope scope(flow);
    noteFlowAround(child, flow);
    AlignedAxes turnedAxes;
    if (byCaller && isVertical(flow)) {
        turnedAxes = {byCaller->y, byCaller->x};
        byCaller = &turnedAxes;
    }
    const float cbWidth = isVertical(flow) ? cb.height : cb.width;
    const float cbHeight = isVertical(flow) ? cb.width : cb.height;
    const float cbOriginOffsetX = cb.x, cbOriginOffsetY = cb.y;
    const Offset domParent = computeAbsolutePosition(child->parent());
    const float domParentOffsetX = domParent.x, domParentOffsetY = domParent.y;
    float fontSize = resolveLength(styleVal(child, Prop::FontSize), 16.0f, 16.0f);
    if (fontSize <= 0.0f) fontSize = 16.0f;

    // Set available height for the child's own percentage resolution
    child->availableHeight = cbHeight;
    // Its margin and padding are percentages of the block's width, on all four
    // sides, whatever width it is laid out at below.
    setEdgeBasis(child, cbWidth);

    // Resolve offsets and explicit dimensions
    std::optional<float> left = resolveDimAbs(styleVal(child, Prop::Left), cbWidth, fontSize);
    std::optional<float> right = resolveDimAbs(styleVal(child, Prop::Right), cbWidth, fontSize);
    std::optional<float> top = resolveDimAbs(styleVal(child, Prop::Top), cbHeight, fontSize);
    std::optional<float> bottom = resolveDimAbs(styleVal(child, Prop::Bottom), cbHeight, fontSize);
    // Offsets that leave less than nothing: the end one gives way (css-position-3 §4.1).
    const bool blockRtl = styleVal(blockNode, Prop::Direction) == "rtl";
    if (left && right && *left + *right > cbWidth) {
        if (blockRtl) left = cbWidth - *right;
        else right = cbWidth - *left;
    }
    if (top && bottom && *top + *bottom > cbHeight) bottom = cbHeight - *top;

    // Between two offsets, with no auto margin on the axis, justify-self and
    // align-self say where the box goes, and an auto size is its content's.
    const bool selfRtl = styleVal(child, Prop::Direction) == "rtl";
    // (In the flow's terms lines are horizontal, whichever way they run on the page.)
    const css::FlowSides blockSides = css::flowSides("", blockRtl ? "rtl" : "ltr");
    const css::FlowSides selfSides = css::flowSides("", selfRtl ? "rtl" : "ltr");
    css::SelfAlignment alignX = css::parseSelfAlignment(styleVal(child, Prop::JustifySelf), true, blockSides, selfSides);
    css::SelfAlignment alignY = css::parseSelfAlignment(styleVal(child, Prop::AlignSelf), false, blockSides, selfSides);
    const auto isAligned = [&](css::SelfAlignment& a, bool pinned, Prop lo, Prop hi) {
        if (a.at == css::SelfAlign::AnchorCenter) a.at = css::SelfAlign::Center;   // of no anchor
        return !byCaller && pinned && a.at != css::SelfAlign::Normal && a.at != css::SelfAlign::Stretch &&
               styleVal(child, lo) != "auto" && styleVal(child, hi) != "auto";
    };
    const bool alignedX = isAligned(alignX, left && right, Prop::MarginLeft, Prop::MarginRight);
    const bool alignedY = isAligned(alignY, top && bottom, Prop::MarginTop, Prop::MarginBottom);
    // A table is its content's size unless it is told to stretch.
    const std::string& display = styleVal(child, Prop::Display);
    const bool table = isTableDisplay(display);
    const bool shrinkX = (byCaller ? byCaller->x : alignedX) || (table && alignX.at != css::SelfAlign::Stretch);
    const bool shrinkY = (byCaller ? byCaller->y : alignedY) || (table && alignY.at != css::SelfAlign::Stretch);

    // An intrinsic size keyword (fit-content / min-content / max-content) is
    // content-sized: never a length, and never stretched between two pinned
    // offsets. Block layout sizes the width itself against the space the
    // offsets leave; the height is the content height.
    const std::string& wVal = styleVal(child, Prop::Width);
    const std::string& hVal = styleVal(child, Prop::Height);
    const bool intrinsicW = isIntrinsicSizingKeyword(wVal);
    const bool intrinsicH = isIntrinsicSizingKeyword(hVal);
    std::optional<float> specW =
        intrinsicW ? std::nullopt : resolveDimAbs(wVal, cbWidth, fontSize);
    std::optional<float> specH =
        intrinsicH ? std::nullopt : resolveDimAbs(hVal, cbHeight, fontSize);

    // Determine available width for layout
    // Shrink-wrap if width:auto and not both left+right set
    // (An image has a size of its own, which nothing stretches: §10.3.8.)
    const bool media = replacedRatio(child) > 0.0f;
    // (Nor are both axes of a box with an aspect-ratio: a set height gives its
    // width, else its width gives the height.)
    const bool ratio = !media && preferredRatio(child);
    const bool widthFromHeight = ratio && specH;
    bool shrinkWrap = (!media && !specW && !intrinsicW && (shrinkX || widthFromHeight || !(left && right)));
    bool stretchW = (!media && !specW && !intrinsicW && !shrinkX && !widthFromHeight && left && right);

    // (A viewport given no height has none to stretch to.)
    const bool stretchH = !media && !ratio && !specH && !intrinsicH && !shrinkY && top && bottom && (cb.node || cbHeight > 0);
    // `height: stretch` is of what the offsets leave.
    if (isStretchKeyword(hVal))
        child->availableHeight = std::max(0.0f, cbHeight - top.value_or(0.0f) - bottom.value_or(0.0f));

    // The width the inner layout runs at. Margins, padding and border all
    // resolve from the child's own style here rather than from child->box: the
    // in-flow pass skips absolute/fixed children, so their box holds no resolved
    // edges at this point.
    const Edges margins = resolveEdges(child, kMarginProps, cbWidth, fontSize);
    const TableEdges around = table ? tableEdges(child, cbWidth, fontSize)
                                    : TableEdges{resolveEdges(child, kPaddingProps, cbWidth, fontSize),
                                                 resolveBorders(child, cbWidth, fontSize)};
    const Edges& paddings = around.padding;
    const Edges& borders = around.border;
    float layoutW = cbWidth;
    float overrideW = -1.0f;        // the content width, where it is settled here
    bool exactW = false, exactH = false;   // a stretched size that fills what the offsets leave

    // The stretched content height, held by min-height and max-height.
    float stretchedH = 0.0f;
    if (stretchH) {
        const float edges = paddings.top + paddings.bottom + borders.top + borders.bottom;
        const float room = cbHeight - *top - *bottom - margins.top - margins.bottom - edges;
        const bool borderBox = styleVal(child, Prop::BoxSizing) == "border-box";
        const auto limit = [&](Prop p) {
            const std::string& v = styleVal(child, p);
            const auto r = isIntrinsicSizingKeyword(v) ? std::nullopt : resolveDimAbs(v, cbHeight, fontSize);
            return r ? std::max(0.0f, borderBox ? *r - edges : *r) : -1.0f;
        };
        stretchedH = std::max(0.0f, room);
        if (const float hi = limit(Prop::MaxHeight); hi >= 0.0f) stretchedH = std::min(stretchedH, hi);
        if (const float lo = limit(Prop::MinHeight); lo >= 0.0f) stretchedH = std::max(stretchedH, lo);
        exactH = stretchedH == room;
    }

    if (shrinkWrap || stretchW) {
        // Shrink-to-fit (CSS 2 §10.3.7): min(max(min-content, available),
        // max-content), the available width being the containing block's less
        // the offset pinned on this axis and the box's own edges. With no room
        // left (a popup at left:1077px in a 0x0 pane, as Leaflet places them)
        // that is min-content, not nothing.
        // Between two offsets it stretches to that available width instead.
        const float ph = paddings.left + paddings.right;
        const float bh = borders.left + borders.right;
        const float mh = margins.left + margins.right;
        const float avail = cbWidth - left.value_or(0.0f) - right.value_or(0.0f) - ph - bh - mh;
        float fit = stretchW ? std::max(0.0f, avail)
                             : ratioAutoWidth(child, ph + bh, paddings.top + paddings.bottom + borders.top + borders.bottom,
                                              fontSize, metrics);
        const bool byRatio = !stretchW && fit >= 0.0f;
        if (!byRatio && !stretchW) {
            fit = computeMaxContentWidth(child, metrics);
            if (fit > avail) fit = std::max(computeMinContentWidth(child, metrics), avail);
        }
        // min-/max-width clamp the fitted width, their percentages being of
        // the containing block (CSS 2 §10.4). The inner layout is handed the
        // fitted width as its available width, so a percentage it resolved
        // itself would be of that instead (max-width: 46% would shrink the box
        // to 46% of its own text): the clamped width goes in as the override.
        const bool borderBox = styleVal(child, Prop::BoxSizing) == "border-box";
        auto clampBy = [&](Prop p, bool isMax) {
            const std::string& v = styleVal(child, p);
            float c = 0.0f;
            if (isIntrinsicSizingKeyword(v)) {
                c = intrinsicKeywordWidth(child, v, avail, metrics);
            } else {
                std::optional<float> r = resolveDimAbs(v, cbWidth, fontSize);
                if (!r) return false;
                c = borderBox ? std::max(0.0f, *r - ph - bh) : *r;
            }
            fit = isMax ? std::min(fit, c) : std::max(fit, c);
            return true;
        };
        const bool byMax = clampBy(Prop::MaxWidth, true);
        const bool byMin = clampBy(Prop::MinWidth, false);
        if (byMax || byMin || byRatio || stretchW) overrideW = fit;
        exactW = stretchW && fit == avail;
        layoutW = fit + ph + bh + mh;
    } else if (intrinsicW) {
        // fit-content's available space: the containing block less the
        // offsets pinned on this axis.
        float w = cbWidth - (left ? *left : 0.0f) - (right ? *right : 0.0f);
        if (w > 0) layoutW = w;
    }

    // Claim the node for this layout pass — which clears the geometry the
    // previous pass left in its box — BEFORE pre-writing the stretched height
    // below. layoutNode() would otherwise clear the box on its own first visit
    // of the pass and throw that height away, and the height is an *input*: it
    // is what lets a top+bottom-pinned flex or grid container size its children
    // against a definite cross axis instead of collapsing to content height.
    //
    // beginLayoutNode returns false when the child's cached subtree is still
    // valid for these inputs. Nothing is laid out then — the box already holds
    // the right geometry — and we fall through to reposition it.
    if (overrideW >= 0.0f) child->overrideContentWidth = overrideW;
    if (beginLayoutNode(child, layoutW)) {
        // Pre-computed stretched height: see above.
        if (stretchH && stretchedH > 0.0f) child->box.contentRect.height = stretchedH;
        layoutNode(child, layoutW, metrics);
    }
    if (overrideW >= 0.0f) child->overrideContentWidth = -1.0f;

    // The stretched sizes again, where layoutNode put its content's instead
    // (block layout typically does for the height). A table is no smaller than
    // its content.
    Rect& content = child->box.contentRect;
    if (stretchW) content.width = table ? std::max(content.width, overrideW) : overrideW;
    if (stretchH) content.height = table ? std::max(content.height, stretchedH) : stretchedH;
    if (table) {
        exactW = exactW && content.width == overrideW;
        exactH = exactH && content.height == stretchedH;
    }

    // Auto margins between two offsets (CSS 2.1 §10.3.7 / §10.6.4) take the
    // space left over, evenly when both are auto, which is what centres
    // `inset: 0; margin: auto` boxes such as a modal dialog. When the box
    // overflows sideways, the start margin stays at zero and the end one goes
    // negative. With an offset auto they are nothing.
    const auto resolveAutoMargins = [&](float free, bool between, Prop loProp, Prop hiProp, float& lo, float& hi,
                                        bool sideways) {
        const bool autoLo = styleVal(child, loProp) == "auto", autoHi = styleVal(child, hiProp) == "auto";
        if (!autoLo && !autoHi) return;
        free = between ? free - (autoLo ? 0.0f : lo) - (autoHi ? 0.0f : hi) : 0.0f;
        if (autoLo && autoHi) {
            if (free < 0.0f && sideways) {
                lo = blockRtl ? free : 0.0f;
                hi = blockRtl ? 0.0f : free;
            } else {
                lo = hi = free / 2;
            }
        } else {
            (autoLo ? lo : hi) = free;
        }
    };
    resolveAutoMargins(left && right ? cbWidth - *left - *right - child->box.fullWidth() : 0.0f, left && right && !exactW,
                       Prop::MarginLeft, Prop::MarginRight, child->box.margin.left, child->box.margin.right, true);
    resolveAutoMargins(top && bottom ? cbHeight - *top - *bottom - child->box.fullHeight() : 0.0f, top && bottom && !exactH,
                       Prop::MarginTop, Prop::MarginBottom, child->box.margin.top, child->box.margin.bottom, false);

    // Compute position in containing-block-relative space.
    //
    // With both offsets on an axis `auto` the box goes at its static position
    // (CSS 2.1 §10.3.7): where it would have started in the flow, which the
    // in-flow pass recorded in the DOM parent's coordinates. Falling back to
    // the containing block's origin — as this did before there was a static
    // position to read — is what dropped every offset-less dropdown into the
    // corner of its containing block instead of under the control that owns it.
    // A pass that skipped the parent's flow wrote no fresh static position;
    // the one from the pass that last laid that flow out still describes where
    // the box belongs, and it is expressed in the parent's coordinates, which
    // are re-derived below. Only a box the flow has never reached has none.
    // (The parent's flow may be another than the containing block's.)
    float staticX = child->staticPosX, staticY = child->staticPosY;
    const Rect& parentRect = child->parent()->box.contentRect;
    const FlowMode parentFlow = flowOf(child->parent());
    const LayoutBox& laid = child->box;
    float outerW = laid.fullWidth() + laid.margin.left + laid.margin.right;
    float outerH = laid.fullHeight() + laid.margin.top + laid.margin.bottom;
    if (isVertical(parentFlow) != isVertical(flow)) std::swap(outerW, outerH);
    float parentW = parentRect.width, parentH = parentRect.height;
    if (isVertical(parentFlow)) std::swap(parentW, parentH);
    const bool haveStatic =
        staticInContainer(child, parentW - outerW, parentH - outerH, staticX, staticY) || child->staticPosPass != 0;
    Rect staticBox = toPage(parentFlow, {staticX, staticY, outerW, outerH}, parentRect.width, parentRect.height);
    staticBox.x = staticBox.x + domParentOffsetX - cbOriginOffsetX;
    staticBox.y = staticBox.y + domParentOffsetY - cbOriginOffsetY;
    staticBox = fromPage(flow, staticBox, cb.width, cb.height);
    const float staticInCBX = staticBox.x, staticInCBY = staticBox.y;

    float xInCB = (haveStatic ? staticInCBX : 0.0f) +
                  child->box.margin.left + child->box.padding.left + child->box.border.left;
    float yInCB = (haveStatic ? staticInCBY : 0.0f) +
                  child->box.margin.top + child->box.padding.top + child->box.border.top;

    // Of two offsets and a width that do not add up, the start one holds.
    const bool fromRight = right && (!left || (blockRtl && !exactW));
    if (alignedX) {
        const float outer = child->box.fullWidth() + child->box.margin.left + child->box.margin.right;
        xInCB = placeAligned(alignX, {*left, cbWidth - *right, 0.0f, cbWidth, 0.0f, blockRtl}, outer) +
                child->box.margin.left + child->box.padding.left + child->box.border.left;
    } else if (left && !fromRight) {
        xInCB = *left + child->box.margin.left + child->box.padding.left + child->box.border.left;
    } else if (right) {
        xInCB = cbWidth - *right - child->box.margin.right -
                child->box.padding.right - child->box.border.right - child->box.contentRect.width;
    }

    if (alignedY) {
        const float outer = child->box.fullHeight() + child->box.margin.top + child->box.margin.bottom;
        yInCB = placeAligned(alignY, {*top, cbHeight - *bottom, 0.0f, cbHeight, 0.0f, false}, outer) +
                child->box.margin.top + child->box.padding.top + child->box.border.top;
    } else if (top) {
        yInCB = *top + child->box.margin.top + child->box.padding.top + child->box.border.top;
    } else if (bottom) {
        yInCB = cbHeight - *bottom - child->box.margin.bottom -
                child->box.padding.bottom - child->box.border.bottom - child->box.contentRect.height;
    }

    // From the block's flow to the page.
    child->box.contentRect.x = xInCB;
    child->box.contentRect.y = yInCB;
    placeFlowBox(child, flow, cb.width, cb.height);
    const Rect onPage = child->box.contentRect;
    child->box.placed = {onPage.x - child->box.margin.left - child->box.padding.left - child->box.border.left,
                         onPage.y - child->box.margin.top - child->box.padding.top - child->box.border.top,
                         cb.width, cb.height};

    // Transform from CB space to DOM-parent-relative space.
    // cbOriginOffset: the CB's padding-box origin in absolute coordinates
    // domParentOffset: the DOM parent's content-area origin in absolute coordinates
    // contentRect must be relative to the DOM parent's content area
    child->box.contentRect.x = onPage.x + cbOriginOffsetX - domParentOffsetX;
    child->box.contentRect.y = onPage.y + cbOriginOffsetY - domParentOffsetY;
    if (flowsInUse()) placeFlows(child);
}

// Compute the absolute position of a node's content area origin
// by walking from root and accumulating contentRect offsets.
Offset computeAbsolutePosition(LayoutNode* node) {
    // Build path from root to node
    std::vector<LayoutNode*> path;
    for (LayoutNode* p = node; p != nullptr; p = p->parent()) {
        path.push_back(p);
    }
    // Walk from root (end of vector) toward node, accumulating offsets
    Offset off{0, 0};
    // The root's contentRect is in viewport space, so start from it
    // Each node's contentRect.x/y is relative to its parent's content area
    for (int i = static_cast<int>(path.size()) - 1; i >= 0; --i) {
        off.x += path[i]->box.contentRect.x;
        off.y += path[i]->box.contentRect.y;
    }
    return off;
}

AbsoluteBlock absoluteBlockOf(LayoutNode* child, bool fixed, const Viewport& viewport) {
    LayoutNode* cb = findContainingBlock(child, fixed);
    if (!cb) return {nullptr, 0.0f, 0.0f, viewport.width, viewport.height};
    // The padding box of the positioned ancestor.
    const Offset pos = computeAbsolutePosition(cb);
    const Edges& pad = cb->box.padding;
    // The box keeps its tracks when the element stops being a grid.
    const std::string& display = styleVal(cb, Prop::Display);
    if (cb->box.grid && (display == "grid" || display == "inline-grid")) {
        // A grid container's is the grid area the box names (Grid §9.1).
        // The tracks are in the grid's own flow.
        const FlowMode flow = flowOf(cb);
        LayoutBox own;
        own.contentRect = fromPage(flow, cb->box.contentRect, 0.0f, 0.0f);
        own.padding = fromPage(flow, pad);
        const Rect area = toPage(flow, gridAreaOf(child, own, *cb->box.grid),
                                 cb->box.contentRect.width + pad.left + pad.right,
                                 cb->box.contentRect.height + pad.top + pad.bottom);
        return {cb, pos.x - pad.left + area.x, pos.y - pad.top + area.y, area.width, area.height};
    }
    return {cb, pos.x - pad.left, pos.y - pad.top,
            cb->box.contentRect.width + pad.left + pad.right,
            cb->box.contentRect.height + pad.top + pad.bottom};
}

// Recursive tree walk to find and position all absolute/fixed elements.
// Processes in depth-first pre-order so ancestor absolutes are positioned
// before their descendant absolutes.
//
// Returns whether any positioned element lives strictly below `node`, and
// caches what kind in node->subtreeHasPositioned so later passes skip branches
// with none. Branches that do contain one are walked fully every pass — a
// positioned box must re-resolve against its containing block's current
// geometry, which can move without anything in this branch being dirty. (Of a
// long run of block children, only those where it can: long_flow.h.)
bool layoutAbsoluteElementsRecursive(LayoutNode* node, const Viewport& viewport,
                                     TextMetrics& metrics, std::vector<LayoutNode*>& anchored) {
    if (node->subtreeHasPositioned == 0 || skipsContents(node)) return false;
    int8_t worst = 0;
    // What the child's subtree holds, itself included.
    const auto visit = [&](LayoutNode* child) -> int8_t {
        if (!child || child->isTextNode()) return 0;

        const std::string& display = styleVal(child, Prop::Display);
        if (display == "none") return 0;

        const std::string& pos = styleVal(child, Prop::Position);

        int8_t code = 0;
        const bool fixed = pos == "fixed";
        if (fixed || pos == "absolute") {
            code = fixed ? 1 : 3;
            child->viewportHeight = viewport.height;
            if (isAnchored(child)) {
                anchored.push_back(child);
                return 1;
            }
            if (child->anchorState) {
                // Held by an anchor until its style changed: its box was laid
                // out with an option's values, not its own.
                child->anchorState.reset();
                child->box.anchor.reset();
                markSubtreeDirty(child);
            }
            layoutAbsoluteChild(child, absoluteBlockOf(child, fixed, viewport), metrics);
        }

        // Recurse into children (including into absolute elements, which can
        // contain further absolute descendants)
        if (layoutAbsoluteElementsRecursive(child, viewport, metrics, anchored))
            code = worsePositioned(code, child->subtreeHasPositioned);

        // A box on an offset-path sits by its containing block's geometry too:
        // its hit bounds are derived again each pass, as a positioned box's.
        const std::string& path = styleVal(child, Prop::OffsetPath);
        if (!path.empty() && path != "none") {
            child->subtreeHasPositioned = 1;
            code = 1;
        }
        return code;
    };
    if (!walkFlowPositioned(node, visit, worst)) {
        // ::before / ::after hang off the node outside children(); a positioned
        // one (a divider rule, a badge dot) is laid out here like any child.
        std::vector<LayoutNode*> kids;
        if (auto* p = node->pseudoBefore()) kids.push_back(p);
        for (auto* child : node->children()) kids.push_back(child);
        if (auto* p = node->pseudoAfter()) kids.push_back(p);
        worst = 0;
        for (auto* child : kids) worst = worsePositioned(worst, visit(child));
    }
    if (worst == 3 && isContainingBlock(node)) {
        // One held by its transform may stop being without a layout.
        const std::string& pos = styleVal(node, Prop::Position);
        const bool byPosition = pos == "relative" || pos == "absolute" || pos == "fixed" || pos == "sticky";
        worst = byPosition ? 2 : 1;
    }
    node->subtreeHasPositioned = worst;
    return worst != 0;
}

void layoutAbsoluteElements(LayoutNode* root, const Viewport& viewport, TextMetrics& metrics) {
    if (!root || styleVal(root, Prop::Display) == "none") return;
    std::vector<LayoutNode*> anchored;
    layoutAbsoluteElementsRecursive(root, viewport, metrics, anchored);
    layoutAnchoredBoxes(root, viewport, metrics, anchored);
}

} // namespace htmlayout::layout
