#include "layout/block.h"
#include "layout/block_internal.h"
#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/multicol.h"
#include "layout/replaced_size.h"
#include "../from_chars_compat.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"
#include "layout/text.h"
#include "layout/bidi_line.h"
#include "layout/line_clamp.h"
#include "layout/long_flow.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace htmlayout::layout {

using layout::styleVal;

namespace {

float resolveDimension(const std::string& value, float available, float fontSize) {
    if (value.empty() || value == "auto" || value == "none") return -1.0f; // sentinel: auto
    if (value == "min-content") return SIZING_MIN_CONTENT;
    if (value == "max-content") return SIZING_MAX_CONTENT;
    if (value == "fit-content") return SIZING_FIT_CONTENT;
    if (isCalcSize(value) || isStretchKeyword(value)) return SIZING_CALC_SIZE;   // intrinsicKeywordWidth's to say
    return resolveLength(value, available, fontSize);
}

// Whether a block's height is its contents' to give.
bool isAutoOrIndefinite(LayoutNode* node) {
    const std::string& h = styleVal(node, Prop::Height);
    return h.empty() || h == "auto" || isIndefiniteHeight(node, h);
}

} // anonymous namespace

void layoutBlock(LayoutNode* node, float availableWidth, TextMetrics& metrics) {
    if (!node) return;

    auto& style = node->computedStyle();
    const std::string& fontSizeStr = styleVal(node, Prop::FontSize);
    float fontSize = resolveLength(fontSizeStr, 16.0f, 16.0f);
    if (fontSize <= 0.0f) {
        // An explicit zero (font-size: 0) is honored — em units and the
        // line-box strut collapse to nothing, matching Chromium. Anything
        // missing, negative or unparseable falls back to the default.
        bool explicitZero = !fontSizeStr.empty() &&
            (fontSizeStr[0] == '0' || fontSizeStr[0] == '.');
        fontSize = explicitZero ? 0.0f : 16.0f;
    }

    // Establish the ch/ex font-metric context for this element before any of
    // its lengths are resolved. ch = advance of "0", ex = x-height, both in the
    // element's own (inherited) font. Nested elements reset this on entry.
    {
        const std::string& fam = styleVal(node, Prop::FontFamily);
        const std::string& wt  = styleVal(node, Prop::FontWeight);
        float chPx = fontSize > 0.0f ? metrics.measureWidth("0", fam, fontSize, wt) : 0.0f;
        float exPx = fontSize > 0.0f ? metrics.xHeight(fam, fontSize, wt) : 0.0f;
        setLengthFontContext(chPx, exPx);
    }

    const std::string& position = styleVal(node, Prop::Position);

    // Fresh layout pass: forget any baseline recorded by a previous layout
    // and any floats handed up to the parent last time.
    node->box.baselineOffset = -1.0f;
    node->box.firstBaselineOffset = -1.0f;
    node->box.escapedFloats.clear();
    node->box.partBoxes.clear();
    node->box.fragments.clear();

    // line-clamp / -webkit-line-clamp: resolved (and last pass's clamp undone)
    // before the children are laid out; applied once they are placed.
    LineClampSpec lineClamp;
    const bool clampPass = beginLineClamp(node, lineClamp);
    // text-overflow truncates overflowing lines once they are placed, the
    // same way (after the clamp, on the lines it kept).
    std::string textOverflowEllipsis;
    const bool textOverflowPass = beginTextOverflow(node, textOverflowEllipsis);

    // Resolve margin, padding, border
    const float edgesOf = edgeBasis(node, availableWidth);
    node->box.margin = resolveEdges(node, kMarginProps, edgesOf, fontSize);
    node->box.padding = resolveEdges(node, kPaddingProps, edgesOf, fontSize);
    node->box.border = resolveBorders(node, availableWidth, fontSize);

    // Resolve width
    float marginH = node->box.margin.left + node->box.margin.right;
    float paddingH = node->box.padding.left + node->box.padding.right;
    float borderH = node->box.border.left + node->box.border.right;

    float specifiedWidth = resolveDimension(styleVal(node, Prop::Width), availableWidth, fontSize);
    // A table cell's 'width' is an input to the table's column algorithm,
    // not the used width — the cell always fills its assigned track span,
    // handed in as availableWidth by table.cpp's final layout pass. Flow as
    // width:auto so inline content (text-align, centering) positions against
    // the real span: a colspan cell is much wider than its specified width.
    // So are its min-width and max-width.
    const bool isCell = styleVal(node, Prop::Display) == "table-cell";
    if (specifiedWidth >= 0.0f && isCell)
        specifiedWidth = -1.0f;
    float contentWidth;
    if (specifiedWidth == SIZING_MIN_CONTENT) {
        contentWidth = computeMinContentWidth(node, metrics);
    } else if (specifiedWidth == SIZING_MAX_CONTENT) {
        contentWidth = computeMaxContentWidth(node, metrics);
    } else if (specifiedWidth == SIZING_FIT_CONTENT) {
        float minC = computeMinContentWidth(node, metrics);
        float maxC = computeMaxContentWidth(node, metrics);
        float avail = availableWidth - marginH - paddingH - borderH;
        if (avail < 0.0f) avail = 0.0f;
        contentWidth = std::min(maxC, std::max(minC, avail));
    } else if (specifiedWidth == SIZING_CALC_SIZE) {
        contentWidth = intrinsicKeywordWidth(node, styleVal(node, Prop::Width),
                                             availableWidth - marginH - paddingH - borderH, metrics);
    } else if (specifiedWidth >= 0.0f) {
        // Box-sizing
        const std::string& boxSizing = styleVal(node, Prop::BoxSizing);
        if (boxSizing == "border-box") {
            contentWidth = specifiedWidth - paddingH - borderH;
            if (contentWidth < 0.0f) contentWidth = 0.0f;
        } else {
            contentWidth = specifiedWidth;
        }
    } else {
        // width: auto — for replaced elements (e.g. <img>) with an intrinsic
        // size, use that. Inline-blocks and floats shrink-to-fit (CSS2
        // §10.3.5). Otherwise fill available space.
        float intrW = 0, intrH = 0;
        const std::string& selfDisp = styleVal(node, Prop::Display);
        const std::string& selfFloat = styleVal(node, Prop::Float);
        const float byRatio = ratioAutoWidth(node, paddingH + borderH,
                                             node->box.padding.top + node->box.padding.bottom +
                                                 node->box.border.top + node->box.border.bottom,
                                             fontSize, metrics);
        if (byRatio >= 0.0f) {
            contentWidth = byRatio;   // from the height
        } else if (naturalSize(node, intrW, intrH, availableWidth - paddingH - borderH)) {
            contentWidth = intrW;
        } else if (selfDisp == "inline-block" ||
                   selfFloat == "left" || selfFloat == "right") {
            float minC = computeMinContentWidth(node, metrics);
            float maxC = computeMaxContentWidth(node, metrics);
            float avail = availableWidth - marginH - paddingH - borderH;
            if (avail < 0.0f) avail = 0.0f;
            contentWidth = std::min(maxC, std::max(minC, avail));
        } else {
            contentWidth = availableWidth - marginH - paddingH - borderH;
            if (contentWidth < 0.0f) contentWidth = 0.0f;
        }
    }

    if (!isCell) contentWidth = holdWidth(node, contentWidth, availableWidth, fontSize, metrics);

    // Flex-item override: the flex algorithm already resolved (and min/max-
    // clamped) the used main size; honor it over the style width so children
    // are laid out against the flexed content width.
    if (node->overrideContentWidth >= 0.0f)
        contentWidth = node->overrideContentWidth;

    ReplacedSize media;
    const bool isMedia = replacedSize(node, availableWidth, fontSize, media);
    if (isMedia) contentWidth = media.width;

    node->box.contentRect.width = contentWidth;

    shareInlineMargins(node, availableWidth);

    // Available width for children
    float childAvailable = contentWidth;

    // Resolve definite height early so children can use percentage heights.
    // For auto-height parents, children get availableHeight = 0 (per CSS spec,
    // percentage heights only resolve against definite containing-block heights).
    float paddingV = node->box.padding.top + node->box.padding.bottom;
    float borderV = node->box.border.top + node->box.border.bottom;
    const std::string& heightVal = styleVal(node, Prop::Height);
    const float setHeight = resolveHeight(node, heightVal, fontSize);
    float earlyHeight = setHeight;
    // An auto height follows from the width through aspect-ratio; negative
    // where there is none.
    const PreferredRatio ratio = isMedia ? PreferredRatio{} : preferredRatio(node);
    float aspectRatioCBH = -1.0f;
    if (earlyHeight < 0.0f && ratio && contentWidth >= 0.0f)
        aspectRatioCBH = ratio.height(contentWidth, paddingH + borderH, paddingV + borderV);
    float earlyChildAvailableHeight = 0.0f;
    if (earlyHeight >= 0.0f) {
        const float edges = styleVal(node, Prop::BoxSizing) == "border-box" ? paddingV + borderV : 0.0f;
        // (Held by min-height and max-height: percentages are of the height used.)
        if (const float most = resolveHeight(node, styleVal(node, Prop::MaxHeight), fontSize); most >= 0.0f)
            earlyHeight = std::min(earlyHeight, most);
        if (const float least = resolveHeight(node, styleVal(node, Prop::MinHeight), fontSize); least >= 0.0f)
            earlyHeight = std::max(earlyHeight, least);
        earlyChildAvailableHeight = std::max(0.0f, earlyHeight - edges);
    } else if (aspectRatioCBH >= 0.0f) {
        earlyChildAvailableHeight = aspectRatioCBH;
    } else if (node->box.contentRect.height > 0) {
        // Outer pass (flex item finalMain, grid track, abs-positioned with
        // inset) already resolved a definite content height into contentRect.
        // Treat that as the definite containing-block height for percentage
        // resolution in children — matches flex.cpp's row-stretch fallback.
        earlyChildAvailableHeight = node->box.contentRect.height;
    } else if (node->viewportHeight > 0 &&
               (!node->parent() || !node->parent()->parent())) {
        // Root element chain (html/body): the initial containing block has
        // viewport dimensions, so propagate viewport height for percentage
        // resolution even when height is auto.
        earlyChildAvailableHeight = node->viewportHeight;
    }

    // Shared state for both BFC and IFC paths
    float cursorY = 0.0f;

    // Does this block establish a new block formatting context? BFC roots
    // contain their floats (CSS2 §10.6.3) and don't collapse margins with
    // children; non-BFC blocks let floats escape to the nearest BFC
    // ancestor.
    const bool establishesBFC = nodeEstablishesBFC(node);
    const bool topHeld = establishesBFC || node->box.padding.top > 0 || node->box.border.top > 0;
    const bool bottomHeld = establishesBFC || node->box.padding.bottom > 0 || node->box.border.bottom > 0;
    // The flow so far, its cursor being cursorY.
    BlockFlow flow;
    flow.open = !topHeld;
    // Something has a place in the flow: the block's top is where the margins
    // before it say.
    auto settle = [&]() {
        if (flow.open) node->box.marginsAtTop = flow.margins;
        else cursorY += flow.margins.sum();
        flow = {};
    };
    // The last margins reach the block's own bottom one, where nothing holds
    // them in; or they are part of its height.
    auto closeFlow = [&]() {
        if (flow.open) node->box.marginsAtTop = flow.margins;
        else if (!bottomHeld && !flow.cleared && setHeight < 0.0f && aspectRatioCBH < 0.0f)
            node->box.marginsAtBottom = flow.margins;
        else cursorY += flow.margins.sum();
    };
    // The floats of the blocks around, about this one's content box.
    auto floatsAround = [&]() {
        std::vector<BlockFloatRect> out;
        if (!establishesBFC)
            for (const FloatRect& f : node->floatsBeside)
                out.push_back(f.moved(-node->box.border.left - node->box.padding.left,
                                      -node->box.border.top - node->box.padding.top));
        return out;
    };
    auto nextY = [&]() { return flow.open ? 0.0f : cursorY + flow.margins.sum(); };

    // Many block children, followed by what changed of them (long_flow.h).
    // What cuts lines below here edits the boxes of descendants it does not own.
    const bool cutsLines = clampPass || textOverflowPass;
    if (cutsLines) {
        dropFlowMemo(node);
        node->clearedPass = currentLayoutPass();
    }
    const bool longFlow = !cutsLines &&
        layoutLongFlow(node, {childAvailable, earlyChildAvailableHeight, fontSize, topHeld}, metrics, flow);
    if (longFlow) {
        cursorY = flow.cursor;
        closeFlow();
    }

    if (!longFlow) {
    // Propagate viewport height and available height to all children before layout
    for (auto* child : getLayoutChildren(node)) {
        if (!child->isTextNode()) {
            child->viewportHeight = node->viewportHeight;
            child->availableHeight = earlyChildAvailableHeight;
        }
    }

    // Determine if this block contains only inline-level content
    // (text nodes, inline, inline-block — no block children)
    bool allInlineChildren = true;
    bool hasVisibleContent = false;
    for (auto* child : getLayoutChildren(node)) {
        if (child->isTextNode()) {
            std::string_view text = child->textContent();
            for (char c : text) {
                if (!std::isspace(static_cast<unsigned char>(c))) {
                    hasVisibleContent = true;
                    break;
                }
            }
        } else {
            auto& cs = child->computedStyle();
            const std::string& d = styleVal(child, Prop::Display);
            if (d == "none") continue;
            const std::string& cp = styleVal(child, Prop::Position);
            if (cp == "absolute" || cp == "fixed") continue;
            hasVisibleContent = true;
            if (d != "inline" && d != "inline-block" && d != "inline-flex" && d != "inline-grid") {
                allInlineChildren = false;
            }
        }
    }

    if (hasVisibleContent && allInlineChildren) {
        // Inline formatting context: text and inline-level boxes in line
        // boxes (block_inline.cpp).
        InlineRunEnv env;
        const std::vector<BlockFloatRect> floats = floatsAround();
        if (!floats.empty()) {
            env.band = [&](float y, float h) { return blockAvailableAtY(floats, childAvailable, y, h); };
            env.floatsEnd = [&](float y) { return nextFloatEnd(floats, y, 0.0f); };
        }
        layoutInlineRun(node, childAvailable, fontSize, metrics, cursorY, env);
        if (cursorY != 0.0f || !node->box.lineBoxes.empty()) flow.open = false;
    } else {
    // Block formatting context: layout children vertically
    bool firstChild = true;
    // Those of the blocks around come first; they are not this one's to hand up.
    std::vector<BlockFloatRect> floats = floatsAround();
    const size_t around = floats.size();

    auto getAvailableAtY = [&](float y, float h) -> std::pair<float, float> {
        return blockAvailableAtY(floats, childAvailable, y, h);
    };

    auto placeFloat = [&](LayoutNode* child, float atY) {
        placeBlockFloat(child, atY, childAvailable, fontSize, metrics, floats);
    };

    // Helper: flush accumulated inline children as an anonymous line box
    std::vector<LayoutNode*> pendingInline;
    auto flushInlineRun = [&]() {
        if (!pendingInline.empty()) {
            // The run is an anonymous block box's inline formatting context
            // (CSS2 §9.2.1.1), laid out by the same line builder as a block
            // whose children are all inline (block_inline.cpp), in the bands
            // the floats leave free.
            InlineRunEnv env;
            env.children = &pendingInline;
            env.anonymous = true;
            env.firstFormattedLine = false;
            env.startsBlock = firstChild;
            env.addFloat = [&](const Rect& box, bool isLeft) {
                BlockFloatRect f;
                f.x = box.x;
                f.y = box.y;
                f.width = box.width;
                f.height = box.height;
                f.isLeft = isLeft;
                floats.push_back(f);
            };
            env.band = [&](float y, float h) { return getAvailableAtY(y, h); };
            env.floatsEnd = [&](float y) { return nextFloatEnd(floats, y, 0.0f); };
            env.placeFloat = [&](LayoutNode* flt, float y) { placeFloat(flt, y); };
            // A line box doesn't collapse margins: those above it settle
            // before the first line, and a following block's won't see them.
            env.beforeLines = [&]() {
                settle();
                firstChild = false;
            };
            layoutInlineRun(node, childAvailable, fontSize, metrics, cursorY, env);
            pendingInline.clear();
        }
    };

    LayoutNode* fieldsetLegend = layoutFieldsetLegend(node, childAvailable, metrics, cursorY);
    if (cursorY > 0.0f) flow.open = false;

    // -x-flow-collapse: collapse (UA-internal) — the child is laid out at
    // its normal flow position but the run of consecutive collapsed children
    // contributes nothing to the flow: the cursor/margin state is snapshotted
    // when the run starts and restored when it ends, so following siblings
    // and the parent's height behave as if the run were empty. This models
    // Chromium's closed-<details> content (a content-visibility:hidden
    // ::details-content wrapper): geometry queries see real laid-out boxes,
    // but they take no space, don't paint and don't hit-test.
    bool inCollapsedRun = false;
    struct CollapsedSave {
        float cursorY = 0;
        BlockFlow flow;
        MarginStrut atTop;
        bool firstChild = true;
        size_t nFloats = 0;
    } collapsedSave;
    auto endCollapsedRun = [&]() {
        cursorY = collapsedSave.cursorY;
        flow = collapsedSave.flow;
        node->box.marginsAtTop = collapsedSave.atTop;
        firstChild = collapsedSave.firstChild;
        if (floats.size() > collapsedSave.nFloats)
            floats.resize(collapsedSave.nFloats);
    };

    for (auto* child : getLayoutChildren(node)) {
        auto& childStyle = child->computedStyle();

        if (child == fieldsetLegend) continue; // already placed above

        if (child->isTextNode()) {
            pendingInline.push_back(child);
            continue;
        }

        const std::string& childDisplay = styleVal(child, Prop::Display);
        if (childDisplay == "none") {
            clearHiddenBox(child);
            continue;
        }

        const std::string& childPos = styleVal(child, Prop::Position);

        // Absolutely and fixed positioned children are out of flow
        // (positioned by the post-layout absolute positioning pass). Record
        // the static position on the way past: with both offsets on an axis
        // `auto`, that pass has nothing else to place the box against.
        if (childPos == "absolute" || childPos == "fixed") {
            if (pendingInline.empty()) {
                child->staticPosX = 0.0f;
                child->staticPosY = nextY();
                child->staticPosPass = currentLayoutPass();
            } else {
                // Mid-run: the lines it is among, once they are placed, give it
                // its static position (block_inline.cpp).
                pendingInline.push_back(child);
            }
            continue;
        }

        bool childCollapsed =
            styleVal(child, Prop::XFlowCollapse) == "collapse";
        if (childCollapsed != inCollapsedRun) {
            flushInlineRun();
            if (childCollapsed) {
                collapsedSave = {cursorY, flow, node->box.marginsAtTop, firstChild, floats.size()};
            } else {
                endCollapsedRun();
            }
            inCollapsedRun = childCollapsed;
        }

        // Collect inline/inline-block children for horizontal layout
        if (childDisplay == "inline" || childDisplay == "inline-block" ||
            childDisplay == "inline-flex" || childDisplay == "inline-grid") {
            pendingInline.push_back(child);
            continue;
        }

        const std::string& childFloat = styleVal(child, Prop::Float);

        // A float that interrupts an inline run does NOT break the line
        // (CSS2 §9.5): defer it into the run — flushInlineRun places it
        // below the line being built and the inline content continues.
        if ((childFloat == "left" || childFloat == "right") &&
            !pendingInline.empty()) {
            pendingInline.push_back(child);
            continue;
        }

        // Block child encountered — flush any pending inline items first
        flushInlineRun();

        const std::string& childClear = styleVal(child, Prop::Clear);

        // clear: the bottom edge of the floats the child must move past
        // (CSS2 §9.5.2). Clearance is applied against the child's
        // hypothetical position — after normal margin collapsing — so a
        // cleared box's margin-top is swallowed by the clearance when it is
        // introduced, not stacked below the floats.
        bool childHasClear = (childClear == "left" || childClear == "right" ||
                              childClear == "both");
        float clearY = std::numeric_limits<float>::lowest();
        if (childClear == "left" || childClear == "both") {
            for (auto& f : floats) {
                if (f.isLeft) clearY = std::max(clearY, f.y + f.height);
            }
        }
        if (childClear == "right" || childClear == "both") {
            for (auto& f : floats) {
                if (!f.isLeft) clearY = std::max(clearY, f.y + f.height);
            }
        }

        // Handle float: left/right
        if (childFloat == "left" || childFloat == "right") {
            placeFloat(child, childHasClear ? std::max(nextY(), clearY) : nextY());
            continue; // floats don't advance cursorY
        }

        // In-flow block boxes keep the containing block's full width — only
        // their line boxes shorten beside floats (CSS2 §9.5). A child that
        // establishes a new BFC must not overlap floats, so it narrows to
        // the space between the float edges and shifts beside them.
        // (Tables and replaced boxes neither.)
        const bool childBFC = nodeEstablishesBFC(child) || childDisplay == "table" || child->hasIntrinsicRatio();
        float childLeftOffset = 0.0f;
        float inFlowAvail = childAvailable;
        if (childBFC) {
            float probeY = childHasClear ? std::max(nextY(), clearY) : nextY();
            auto [leftEdge, rightEdge] = getAvailableAtY(probeY, 0);
            inFlowAvail = rightEdge - leftEdge;
            if (inFlowAvail < 0) inFlowAvail = 0;
            childLeftOffset = leftEdge;
        }

        // A block never decides an in-flow child's height. On a repeat visit
        // in this pass the child's box still holds its last visit's answer
        // (a measure at another width, when an outer grid or flex sized this
        // block first), and layoutNode takes the box it is re-entered with as
        // its container's decision: a grid then stretched its auto rows to
        // that stale height. Ask afresh, as a first visit does — unless the
        // last visit already asked this very question afresh (no preset
        // height, the same keyed inputs): then the box holds its answer, and
        // layoutNode hands that back without laying out again, so zeroing it
        // would leave the child 0 tall (a canvas lost its intrinsic height).
        if (child->lastLayoutPass == currentLayoutPass()) {
            const bool answered = !child->box.dirty &&
                child->visitPresetH == 0.0f &&
                child->visitPresetW == child->box.contentRect.width &&
                child->cachedAvailWidth == inFlowAvail &&
                child->cachedAvailHeight == child->availableHeight &&
                child->cachedOverrideWidth == child->overrideContentWidth;
            if (isAutoOrIndefinite(child) && !answered)
                child->box.contentRect.height = 0.0f;
        }
        // Where the margins above it and those that go out through its top
        // collapse to.
        MarginStrut above;
        const auto settledY = [&]() {
            above = flow.margins;
            above.add(child->box.margin.top);
            above.add(child->box.marginsAtTop);
            const float y = flow.open ? 0.0f : cursorY + above.sum();
            return childHasClear ? std::max(y, clearY) : y;
        };
        // The floats that reach into it say how its lines are broken, and
        // where it stands which they are; its margins are known once it is
        // laid out.
        const bool besideFloats = !childBFC && !floats.empty();
        float assumedX = 0.0f, assumedY = 0.0f;
        const auto takeFloats = [&]() {
            assumedX = child->box.margin.left;
            assumedY = settledY();
            setFloatsBeside(child, floats, assumedX, assumedY);
        };
        if (besideFloats) takeFloats();
        else setFloatsBeside(child, {}, 0.0f, 0.0f);
        layoutNode(child, inFlowAvail, metrics);
        for (int tries = 0; besideFloats && tries < 3 && (assumedX != child->box.margin.left || assumedY != settledY());
             ++tries) {
            takeFloats();
            if (isAutoOrIndefinite(child)) child->box.contentRect.height = 0.0f;
            layoutNode(child, inFlowAvail, metrics);
        }
        settledY();
        float childY = flow.open ? 0.0f : cursorY + above.sum();
        // Clearance (CSS2 §9.5.2): if that is still above the floats being
        // cleared, the box moves down to their bottom. The difference is
        // clearance; the margin is NOT re-applied below the floats, and is no
        // more the block's own top one's.
        const bool cleared = childHasClear && childY < clearY;
        if (cleared) {
            settle();
            childY = clearY;
        }
        // Position the child's content rect (a BFC child shifts beside the
        // floats it narrowed for, or goes below those it has no room beside;
        // a plain block keeps the full width)
        if (childBFC) {
            const float from = childY;
            for (;;) {
                auto [left, right] = getAvailableAtY(childY, child->box.fullHeight());
                childLeftOffset = left;
                if (right - left != inFlowAvail) {   // its width was for another place
                    inFlowAvail = std::max(0.0f, right - left);
                    if (isAutoOrIndefinite(child)) child->box.contentRect.height = 0.0f;
                    layoutNode(child, inFlowAvail, metrics);
                }
                const float next = nextFloatEnd(floats, childY, child->box.fullHeight());
                if (next < 0 || child->box.margin.left + child->box.fullWidth() <= inFlowAvail + 0.01f) break;
                childY = next;
            }
            // (The room it was moved by is no margin.)
            if (childY > from && flow.open) settle();
        }
        child->box.contentRect.x = childLeftOffset + child->box.margin.left + child->box.padding.left + child->box.border.left;
        child->box.contentRect.y = childY + child->box.padding.top + child->box.border.top;

        if (child->box.marginsThrough) {
            // It takes no room: its margins, the bottom one too, go on to what
            // follows. Moved by a clear, it is where they are counted from.
            if (cleared) {
                MarginStrut own;
                own.add(child->box.margin.top);
                own.add(child->box.marginsAtTop);
                cursorY = childY - own.sum();
                flow.margins = own;
                flow.cleared = true;
            } else {
                flow.margins = above;
            }
            flow.margins.add(child->box.margin.bottom);
        } else {
            if (!cleared && flow.open) node->box.marginsAtTop = above;
            cursorY = childY + child->box.fullHeight();
            flow = {};
            flow.margins = child->box.marginsAtBottom;
            flow.margins.add(child->box.margin.bottom);
        }
        firstChild = false;

        // Adopt floats that escaped the child (it isn't a BFC root, so its
        // floats belong to this formatting context and keep excluding
        // content beside the following siblings).
        for (const FloatRect& f : child->box.escapedFloats)
            floats.push_back(f.moved(child->box.contentRect.x, child->box.contentRect.y));

        // Apply position: relative offset after normal positioning. (A sticky
        // box's offsets are thresholds for its scroll-time clamp, which the
        // host applies; in layout it stays where the flow put it.)
        if (childPos == "relative") {
            const RelativeShift d = relativeShift(
                child, childAvailable, earlyChildAvailableHeight > 0 ? earlyChildAvailableHeight : -1.0f, fontSize);
            child->box.contentRect.x += d.x;
            child->box.contentRect.y += d.y;
        }

    }

    // Flush any remaining inline items at end of BFC
    flushInlineRun();

    // A collapsed run that reaches the end of the child list: roll the flow
    // state back after flushing so the run's boxes keep their positions but
    // contribute nothing to the parent's height.
    if (inCollapsedRun) endCollapsedRun();
    closeFlow();

    // A BFC root contains its floats (CSS2 §10.6.3); a non-BFC block does
    // NOT — they escape to the nearest BFC ancestor and keep excluding
    // content beside the following siblings, so hand them up instead.
    node->box.escapedFloats.clear();
    if (establishesBFC) {
        for (auto& f : floats) {
            cursorY = std::max(cursorY, f.y + f.height);
        }
    } else {
        node->box.escapedFloats.assign(floats.begin() + around, floats.end());
    }

    } // end BFC else block
    } // end of the children not in a long flow

    if (clampPass) cursorY = applyLineClamp(node, lineClamp, cursorY, metrics);
    if (textOverflowPass) applyTextOverflow(node, textOverflowEllipsis, metrics);

    // Resolve height using available height from containing block
    const float specifiedHeight = setHeight;
    if (isMedia && cursorY == 0.0f) {
        node->box.contentRect.height = media.height;
    } else if (specifiedHeight >= 0.0f) {
        const std::string& boxSizing = styleVal(node, Prop::BoxSizing);
        if (boxSizing == "border-box") {
            float paddingV = node->box.padding.top + node->box.padding.bottom;
            float borderV = node->box.border.top + node->box.border.bottom;
            node->box.contentRect.height = specifiedHeight - paddingV - borderV;
            if (node->box.contentRect.height < 0.0f) node->box.contentRect.height = 0.0f;
        } else {
            node->box.contentRect.height = specifiedHeight;
        }
    } else if (aspectRatioCBH >= 0.0f) {
        // No less than the contents, unless min-height or overflow says so.
        node->box.contentRect.height = hasAutomaticMinimum(node, Prop::MinHeight)
            ? std::max(aspectRatioCBH, cursorY) : aspectRatioCBH;
    } else {
        // height: auto — for replaced elements (e.g. <img>) with intrinsic
        // size, use that; otherwise shrink to fit content.
        float intrW = 0, intrH = 0;
        float ctW = node->box.contentRect.width;
        if (cursorY == 0.0f && naturalSize(node, intrW, intrH, ctW)) {
            node->box.contentRect.height = intrH;
        } else {
            node->box.contentRect.height = cursorY;
        }
    }

    applyCalcSizeHeight(node, fontSize);

    // Store natural height before clamping (for scroll extent calculation)
    node->box.naturalHeight = std::max(cursorY, node->box.contentRect.height);
    // Pure flow height, without the explicit-height fold — table cells
    // center content against this (see LayoutBox::flowHeight).
    node->box.flowHeight = cursorY;

    // Apply min/max-height constraints. A percentage min/max-height resolves
    // against the containing block's height; when that height is indefinite
    // CSS treats the percentage as 'none'/'auto' (CSS2 §10.5, §10.7), NOT as
    // 0. Resolving it to 0 would collapse the box — e.g. max-height:100% on a
    // replaced <iframe> (or any element) inside an auto-height flex item
    // clamps its height to 0 and it vanishes.
    float minH = resolveHeight(node, styleVal(node, Prop::MinHeight), fontSize);
    float maxH = resolveHeight(node, styleVal(node, Prop::MaxHeight), fontSize);
    // Under box-sizing: border-box they name the border box; the height
    // clamped here is the content box's.
    if (styleVal(node, Prop::BoxSizing) == "border-box") {
        const float edgesV = node->box.padding.top + node->box.padding.bottom +
                             node->box.border.top + node->box.border.bottom;
        if (minH >= 0.0f) minH = std::max(0.0f, minH - edgesV);
        if (maxH >= 0.0f) maxH = std::max(0.0f, maxH - edgesV);
    }
    if (maxH >= 0.0f && node->box.contentRect.height > maxH) node->box.contentRect.height = maxH;
    if (minH >= 0.0f && node->box.contentRect.height < minH) node->box.contentRect.height = minH;
    applyCalcSizeLimits(node, cursorY, fontSize);
    node->box.marginsThrough = flow.open && !bottomHeld && node->box.contentRect.height == 0.0f;

    // Propagate available height to in-flow children for percentage height resolution.
    // Children can use percentage heights only when the parent has a definite height.
    float childAvailableHeight = (specifiedHeight >= 0.0f) ? node->box.contentRect.height : 0.0f;
    // Root element chain: propagate viewport height even with auto height
    if (childAvailableHeight == 0.0f && specifiedHeight < 0.0f && node->viewportHeight > 0 &&
        (!node->parent() || !node->parent()->parent())) {
        childAvailableHeight = node->box.contentRect.height;
    }
    // (A long flow's children were given theirs as they were laid out, and
    // are given it again by whoever lays them out next.)
    if (!longFlow) {
        for (auto* child : getLayoutChildren(node)) {
            if (child->isTextNode()) continue;
            const std::string& cp = styleVal(child, Prop::Position);
            if (cp != "absolute" && cp != "fixed") child->availableHeight = childAvailableHeight;
        }
    }

    // Multi-column layout: redistribute children into columns if column-count or column-width is set
    bool hasMulticol = layoutMulticolIfNeeded(node, contentWidth, fontSize, specifiedHeight, metrics);
    if (hasMulticol) node->clearedPass = currentLayoutPass();

    // A height: 32px "Save" button reads in its middle, as in browsers.
    if (!hasMulticol) centerButtonContent(node, cursorY);
}

} // namespace htmlayout::layout
