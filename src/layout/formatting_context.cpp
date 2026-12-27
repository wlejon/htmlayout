#include "layout/formatting_context.h"
#include "layout/grid_plan.h"
#include "layout/block_internal.h"
#include "css/length.h"
#include "layout/text.h"
#include "layout/text_parts.h"
#include "../from_chars_compat.h"
#include "layout/block.h"
#include "layout/containment.h"
#include "layout/inline.h"
#include "layout/long_flow.h"
#include "layout/math/math_layout.h"
#include "layout/flex.h"
#include "layout/flow_axes.h"
#include "layout/table.h"
#include "layout/grid.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <limits>
#include <optional>
#include <vector>

namespace htmlayout::layout {

using layout::styleVal;

// Lengths themselves resolve in css/length.cpp (the transform parser resolves
// through it too); its references are set from here.
using css::resolveSingleLength;

void setLayoutViewport(float width, float height) { css::setLengthViewport(width, height); }
void setRootFontSize(float px) { css::setLengthRootFontSize(px); }
void setLengthFontContext(float chPx, float exPx) { css::setLengthFontMetrics(chPx, exPx); }

// calc()/min()/max()/clamp() at the top level go to css::evalLengthCalc whole:
// its primary parser recognizes each function and their nesting.
static bool isMathFunction(const std::string& v) { return css::isLengthMathFunction(v); }
static float evalCalc(const std::string& expr, float referenceSize, float fontSize) {
    return css::evalLengthCalc(expr, referenceSize, fontSize);
}

// A length starts with a digit, a sign or a dot; a keyword and a math function
// both start with a letter. Deciding on the first byte keeps `16px` — which is
// nearly every length in a document — out of the keyword comparisons and out of
// isMathFunction entirely. Each of those is a strlen against a literal, and this
// is the most-called function in layout.
static bool startsNumeric(const std::string& v) {
    char c = v[0];
    return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.';
}

float resolveLength(const std::string& value, float referenceSize, float fontSize) {
    layoutStatsMut().lengthResolves++;
    if (value.empty()) return 0.0f;
    if (!startsNumeric(value)) {
        if (value == "auto" || value == "none" || value == "normal") return 0.0f;
        // calc()/min()/max()/clamp(): the whole string goes to evalCalc, whose
        // primary parser recognizes each function name.
        if (isMathFunction(value)) return evalCalc(value, referenceSize, fontSize);
    }
    return resolveSingleLength(value, referenceSize, fontSize);
}

float usedFontSize(const LayoutNode* node, float fallback) {
    const std::string& v = styleVal(node, Prop::FontSize);
    const float size = resolveLength(v, fallback, fallback);
    if (size > 0.0f) return size;
    return size == 0.0f && !v.empty() && (v[0] == '0' || v[0] == '.') ? 0.0f : fallback;
}

float resolveLineHeight(const std::string& value, float fontSize) {
    if (value.empty() || value == "normal") {
        return fontSize * 1.2f;
    }

    // Unitless number: multiplier of font-size
    const char* begin = value.data();
    const char* end = begin + value.size();
    float num = 0.0f;
    auto [ptr, ec] = htmlayout::from_chars_fp(begin, end, num);
    if (ec == std::errc()) {
        std::string unit(ptr, end);
        if (unit.empty()) {
            // Unitless: treat as multiplier
            return num * fontSize;
        }
        if (unit == "%") {
            // Percentage line-height resolves against the element's own
            // font-size (CSS2 10.8.1).
            return num / 100.0f * fontSize;
        }
    }

    // Otherwise, resolve as a regular length
    return resolveLength(value, 0, fontSize);
}

float resolveLineHeight(const std::string& value, float fontSize,
                        const std::string& fontFamily,
                        const std::string& fontWeight,
                        TextMetrics& metrics) {
    if (value.empty() || value == "normal") {
        // font-size:0 → normal line-height is 0; don't ask the font backend,
        // which may clamp degenerate sizes to a usable minimum.
        if (fontSize <= 0) return 0.0f;
        float h = metrics.lineHeight(fontFamily, fontSize, fontWeight);
        if (h > 0) return h;
        return fontSize * 1.2f;
    }
    return resolveLineHeight(value, fontSize);
}

float resolveLength(const std::string& value, float referenceSize, float fontSize,
                    float viewportWidth, float viewportHeight) {
    layoutStatsMut().lengthResolves++;
    if (value.empty()) return 0.0f;
    if (!startsNumeric(value)) {
        if (value == "auto" || value == "none" || value == "normal") return 0.0f;
        // calc()/min()/max()/clamp(). vw/vh inside resolve against the file-scoped
        // viewport (set by layoutTree), so referenceSize suffices here.
        if (isMathFunction(value)) return evalCalc(value, referenceSize, fontSize);
    }

    // For vw/vh/vmin/vmax, use actual viewport dimensions
    const char* begin = value.data();
    const char* end = begin + value.size();
    float num = 0.0f;
    auto [ptr, ec] = htmlayout::from_chars_fp(begin, end, num);
    if (ec != std::errc()) {
        return resolveSingleLength(value, referenceSize, fontSize);
    }
    std::string_view unit(ptr, static_cast<size_t>(end - ptr));
    if (unit == "vw") return num * viewportWidth / 100.0f;
    if (unit == "vh") return num * viewportHeight / 100.0f;
    if (unit == "vmin") return num * std::min(viewportWidth, viewportHeight) / 100.0f;
    if (unit == "vmax") return num * std::max(viewportWidth, viewportHeight) / 100.0f;

    return resolveSingleLength(value, referenceSize, fontSize);
}

Edges resolveEdges(const LayoutNode* node, const EdgeProps& props,
                   float referenceWidth, float fontSize) {
    Edges e;
    e.top = resolveLength(styleVal(node, props.top), referenceWidth, fontSize);
    e.right = resolveLength(styleVal(node, props.right), referenceWidth, fontSize);
    e.bottom = resolveLength(styleVal(node, props.bottom), referenceWidth, fontSize);
    e.left = resolveLength(styleVal(node, props.left), referenceWidth, fontSize);
    return e;
}

Edges resolveBorders(const LayoutNode* node, float referenceWidth, float fontSize) {
    // CSS2 §8.5.3: border-width is ignored unless border-style is set, and the
    // initial style is `none`. So a box with `border-width: 4px` and no style has
    // no border at all.
    static constexpr EdgeProps kStyle{Prop::BorderTopStyle, Prop::BorderRightStyle,
                                      Prop::BorderBottomStyle, Prop::BorderLeftStyle};
    static constexpr EdgeProps kWidth{Prop::BorderTopWidth, Prop::BorderRightWidth,
                                      Prop::BorderBottomWidth, Prop::BorderLeftWidth};
    Edges e;
    const Prop styleProps[4] = {kStyle.top, kStyle.right, kStyle.bottom, kStyle.left};
    const Prop widthProps[4] = {kWidth.top, kWidth.right, kWidth.bottom, kWidth.left};
    float* out[4] = {&e.top, &e.right, &e.bottom, &e.left};
    for (int i = 0; i < 4; i++)
        if (styleVal(node, styleProps[i]) != "none")
            *out[i] = resolveLength(styleVal(node, widthProps[i]), referenceWidth, fontSize);
    return e;
}

static void layoutNodeInner(LayoutNode* node, float availableWidth, TextMetrics& metrics);

// Take ownership of a node for this pass: record the inputs it is about to be
// laid out under and clear the geometry the previous pass left in its box.
//
// The clear matters because layout reads the box back as an input in places —
// layoutBlock's "did an outer pass already resolve a definite height for me"
// probe, layoutAbsoluteChild's shrink-wrap — so a stale value silently drifts
// the result. Direct text children are cleared with the node: their boxes are
// written by this node's inline layout, and they are never passed to layoutNode
// themselves, so this is their only reset. Pseudo-elements re-lay out with their
// host, since their content and style live on it and the wrapper carries no
// dirty bit of its own to say either changed.
static void claimLayoutNode(LayoutNode* node, float availableWidth) {
    node->lastLayoutPass = currentLayoutPass();
    node->cachedAvailWidth = availableWidth;
    node->cachedAvailHeight = node->availableHeight;
    node->cachedOverrideWidth = node->overrideContentWidth;
    node->cachedOverrideHeight = node->overrideContentHeight;
    node->visitPresetW = std::numeric_limits<float>::quiet_NaN();
    node->visitPresetH = std::numeric_limits<float>::quiet_NaN();
    node->changedPass = currentLayoutPass();

    noteFlowClaim(node);
    const bool textsStand = flowKeepsTexts(node);
    node->box = LayoutBox{};
    node->box.dirty = false;
    dropFlowPlace(node);
    if (!textsStand)
        for (auto* child : node->children())
            if (child->isTextNode()) {
                child->box = LayoutBox{};
                dropFlowPlace(child);
            }
    if (auto* p = node->pseudoBefore()) markSubtreeDirty(p);
    if (auto* p = node->pseudoAfter())  markSubtreeDirty(p);
}

// Lets go of the children's boxes when another kind of context laid them out.
// Those of this pass are left: they hold what this context has asked already.
// Boxes written in another flow's terms are no more use.
static void noteChildContext(LayoutNode* node, const std::string& display) {
    const int kind = display == "flex" || display == "inline-flex" ? 2
                   : display == "grid" || display == "inline-grid" ? 3
                   : display == "table" || display == "inline-table" ? 4
                                                                     : 1;
    const auto context = static_cast<uint8_t>(kind | static_cast<int>(currentFlow()) << 4);
    if (node->childContext == context) return;
    node->childContext = context;
    for (LayoutNode* child : getLayoutChildren(node))
        if (child->lastLayoutPass != currentLayoutPass())
            child->cachedAvailWidth = std::numeric_limits<float>::quiet_NaN();
}

void claimForParentFlow(LayoutNode* node) {
    if (!node) return;
    noteChildContext(node, styleVal(node, Prop::Display));
    // NaN keys: never equal, so the next pass cannot mistake this box for a
    // reusable layoutNode() result.
    dropFlowMemo(node);
    claimLayoutNode(node, std::numeric_limits<float>::quiet_NaN());
    buildStyleCache(node);
}

bool beginLayoutNode(LayoutNode* node, float availableWidth) {
    if (!node) return false;
    if (node->lastLayoutPass == currentLayoutPass()) return true;  // already ours
    // A ::first-letter or ::first-line may reach this box from an ancestor, and
    // stop doing so when something is put before it.
    const uintptr_t partKey = partStylesInUse() ? partKeyOf(node) : 0;
    const bool sameParts = node->partKey == partKey;
    node->partKey = partKey;
    if (sameParts && !node->box.dirty &&
        node->cachedAvailWidth == availableWidth &&
        node->cachedAvailHeight == node->availableHeight &&
        node->cachedOverrideWidth == node->overrideContentWidth &&
        node->cachedOverrideHeight == node->overrideContentHeight) {
        layoutStatsMut().reused++;
        return false;   // cached subtree still valid — don't touch the box
    }
    if (node->box.dirty)                                           layoutStatsMut().reuseFailDirty++;
    else if (!(node->cachedAvailWidth == availableWidth)) layoutStatsMut().reuseFailAvailW++;
    else if (!(node->cachedAvailHeight == node->availableHeight))  layoutStatsMut().reuseFailAvailH++;
    else                                                           layoutStatsMut().reuseFailOverride++;
    layoutStatsMut().laidOut++;
    claimLayoutNode(node, availableWidth);
    // This node is about to be laid out, which means its style is about to be read
    // a couple of hundred times. That is the only condition under which projecting
    // it into a flat array pays for itself: the projection costs one hash per
    // property the node holds, so a node that is merely *glanced* at — the
    // hit-bounds walk asks every node in the tree for `overflow` and `position`,
    // laid out or not — would pay to build a cache it then reads five times.
    // Building on first read instead of here made a single-leaf reflow 46% slower
    // for exactly that reason. Everyone else reads the live map; see styleVal.
    buildStyleCache(node);
    return true;
}

void layoutNode(LayoutNode* node, float availableWidth, TextMetrics& metrics) {
    if (!node) return;

    if (node->lastLayoutPass != currentLayoutPass()) {
        // Incremental layout. Nothing about this node changed (box.dirty is
        // clear) and the space it is being laid out into is the same as last
        // time, so it would recompute the box it already holds — and so would
        // every descendant, recursively. Hand the cached subtree back untouched.
        // This is what turns a one-element change from an O(document) pass into
        // an O(changed) one.
        if (!beginLayoutNode(node, availableWidth)) return;
    } else {
        // A repeat visit in the same pass. Layout does this deliberately: a flex
        // or grid container lays an item out to measure it, resolves its tracks,
        // writes the item's used size into its box, and lays it out again to push
        // that size through the item's own children. So: re-lay it out, and keep
        // the box it was re-entered with — by now the box carries the container's
        // decision about this item and is itself an input.
        //
        // Re-key the cache to THIS call's inputs. The final call of the sequence
        // is what produced the geometry the box will hold, and a container that
        // re-lays with unchanged resolved sizes re-issues that same final call —
        // so a next-pass first call matching these keys means the whole sequence's
        // result is unchanged and the subtree can be handed back. (Poisoning the
        // cache here instead — the old behavior — meant a node that was ever
        // re-visited could never be reused again: every ancestor container
        // re-lay swept the entire subtree, every pass, forever.)
        //
        // The contract this rests on: everything a container decides for the
        // node between visits must arrive through the keyed channels
        // (availableWidth, availableHeight, overrideContentWidth) or be
        // derivable from them plus the node's own style. Callers whose
        // sequence writes other inputs straight into the box (grid's track
        // stretch, multicol balancing, flex auto-margin distribution) poison
        // the cache at their call site to keep their always-relay semantics.
        //
        // And when the repeat visit IS the same question — same keyed inputs,
        // and the same preset content size the container wrote into the box —
        // the box already holds the answer, and the subtree with it. This is
        // the same trust beginLayoutNode() places in a clean subtree across
        // passes, with the preset added because the container writes it after
        // claiming the node and before this call. Without it a node at depth d
        // under nested flex containers was laid out 2^d times per pass.
        if (!node->box.dirty &&
            node->cachedAvailWidth == availableWidth &&
            node->cachedAvailHeight == node->availableHeight &&
            node->cachedOverrideWidth == node->overrideContentWidth &&
            node->cachedOverrideHeight == node->overrideContentHeight &&
            node->visitPresetW == node->box.contentRect.width &&
            node->visitPresetH == node->box.contentRect.height) {
            layoutStatsMut().revisitsSkipped++;
            return;
        }
        node->cachedAvailWidth = availableWidth;
        node->cachedAvailHeight = node->availableHeight;
        node->cachedOverrideWidth = node->overrideContentWidth;
        node->cachedOverrideHeight = node->overrideContentHeight;
        noteFlowClaim(node);
        node->box.dirty = false;
    }
    node->visitPresetW = node->box.contentRect.width;
    node->visitPresetH = node->box.contentRect.height;

    layoutStatsMut().visits++;
    if (flowOf(node) != currentFlow()) layoutAcrossFlows(node, availableWidth, metrics, layoutNodeInner);
    else layoutNodeInner(node, availableWidth, metrics);
}

// The layout itself: pick the formatting context from `display` and run it.
// layoutNode() above owns the incremental bookkeeping and calls this.
static void layoutNodeInner(LayoutNode* node, float availableWidth, TextMetrics& metrics) {
    const std::string& display = styleVal(node, Prop::Display);

    if (display == "none") {
        // Hidden — zero-size box, skip children. Stays clean: it will be reused
        // (as a zero box) until something restyles it back into the flow.
        clearHiddenBox(node);
        node->box.dirty = false;
        return;
    }

    const float presetHeight = node->box.contentRect.height;

    // The box is laid out as any other, with no children (getLayoutChildren).
    const bool skips = skipsContents(node);
    if (skips) {
        dropFlowMemo(node);
        clearSkippedContents(node);
    }

    if (!skips && math::isMathRoot(node)) {
        dropFlowMemo(node);
        math::layoutMath(node, availableWidth, metrics);
        node->clearedPass = currentLayoutPass();   // it wrote its descendants' boxes
        return;
    }

    noteChildContext(node, display);

    // (Block layout says which there are.)
    node->box.marginsAtTop = node->box.marginsAtBottom = {};
    node->box.marginsThrough = false;

    // The other contexts write the children themselves.
    if (display == "flex" || display == "inline" || display.ends_with("grid") || display.ends_with("table") ||
        display == "inline-flex")
        dropFlowMemo(node);

    if (display == "flex" || display == "inline-flex") {
        layoutFlex(node, availableWidth, metrics);
    } else if (display == "grid" || display == "inline-grid") {
        layoutGrid(node, availableWidth, metrics);
    } else if (display == "inline" || display == "inline-block") {
        layoutInline(node, availableWidth, metrics);
    } else if (display == "table" || display == "inline-table") {
        layoutTable(node, availableWidth, metrics);
    } else {
        // block, list-item, or anything else defaults to block layout
        layoutBlock(node, availableWidth, metrics);
    }

    // Items are stretched and aligned in the height the box takes.
    if (applySizeContainment(node, presetHeight, availableWidth, metrics)) {
        const float height = node->box.contentRect.height;
        const bool flex = display == "flex" || display == "inline-flex";
        if (flex) layoutFlex(node, availableWidth, metrics);
        else if (display == "grid" || display == "inline-grid") layoutGrid(node, availableWidth, metrics);
        applySizeContainment(node, height, availableWidth, metrics);
        node->box.contentRect.height = height;
    }

    // The legend of a fieldset laid out as flex or grid stands in its border,
    // above the items.
    if (display == "flex" || display == "grid" || display == "inline-flex" || display == "inline-grid") {
        float push = 0.0f;
        if (LayoutNode* legend = layoutFieldsetLegend(node, node->box.contentRect.width, metrics, push); legend && push > 0.0f) {
            for (auto* child : getLayoutChildren(node))
                if (child != legend) child->box.contentRect.y += push;
            const std::string& h = styleVal(node, Prop::Height);
            if ((h.empty() || h == "auto") && !containmentOf(node).size) node->box.contentRect.height += push;
            node->box.flowExtent += push;
        }
    }
}

float edgeBasis(const LayoutNode* node, float availableWidth) {
    return node->edgeBasisPass == currentLayoutPass() ? node->edgeBasisWidth : availableWidth;
}

void setEdgeBasis(LayoutNode* node, float width) {
    const bool same = node->edgeBasisWidth == width;
    node->edgeBasisWidth = width;
    node->edgeBasisPass = currentLayoutPass();
    if (same) return;
    for (const EdgeProps& side : {kMarginProps, kPaddingProps})
        for (Prop p : {side.top, side.right, side.bottom, side.left})
            if (styleVal(node, p).find('%') != std::string::npos) {
                node->cachedAvailWidth = std::numeric_limits<float>::quiet_NaN();
                node->measuredAtW = std::numeric_limits<float>::quiet_NaN();
                return;
            }
}

bool isIndefiniteHeight(const LayoutNode* node, const std::string& value) {
    return node->availableHeight <= 0.0f && (value.find('%') != std::string::npos || isStretchKeyword(value));
}

float resolveHeight(const LayoutNode* node, const std::string& value, float fontSize) {
    if (value.empty() || value == "auto" || value == "none" || isIndefiniteHeight(node, value)) return -1.0f;
    const LayoutBox& b = node->box;
    if (isStretchKeyword(value)) {
        const float border = node->availableHeight - b.margin.top - b.margin.bottom;
        const float edges = b.padding.top + b.padding.bottom + b.border.top + b.border.bottom;
        return std::max(0.0f, styleVal(node, Prop::BoxSizing) == "border-box" ? border : border - edges);
    }
    // (A negative length, or a prefixed keyword, sets nothing.)
    if (isIntrinsicSizingKeyword(value) || value[0] == '-') return -1.0f;
    return std::max(0.0f, resolveLength(value, node->availableHeight, fontSize));
}

float usedHeight(const LayoutNode* node, float fontSize) {
    if (node->overrideContentHeight == LayoutNode::kHeightAsAuto) return -1.0f;
    if (node->overrideContentHeight < 0.0f) return resolveHeight(node, styleVal(node, Prop::Height), fontSize);
    const LayoutBox& b = node->box;
    const bool borderBox = styleVal(node, Prop::BoxSizing) == "border-box";
    return node->overrideContentHeight +
           (borderBox ? b.padding.top + b.padding.bottom + b.border.top + b.border.bottom : 0.0f);
}

RelativeShift relativeShift(const LayoutNode* node, float width, float height, float fontSize) {
    float fs = usedFontSize(node, fontSize);
    const auto given = [&](Prop p, float of, float& out) {
        const std::string& v = styleVal(node, p);
        if (v.empty() || v == "auto" || (of < 0.0f && v.find('%') != std::string::npos)) return false;
        out = resolveLength(v, std::max(of, 0.0f), fs);
        return true;
    };
    RelativeShift s;
    if (!given(Prop::Top, height, s.y) && given(Prop::Bottom, height, s.y)) s.y = -s.y;
    if (!given(Prop::Left, width, s.x) && given(Prop::Right, width, s.x)) s.x = -s.x;
    return s;
}

void moveOnLine(LayoutNode* node, float width, float fontSize) {
    if (styleVal(node, Prop::Position) != "relative") return;
    const RelativeShift d = relativeShift(node, width, node->availableHeight > 0 ? node->availableHeight : -1.0f, fontSize);
    node->box.contentRect.x += d.x;
    node->box.contentRect.y += d.y;
}

namespace {

bool centresContent(const LayoutNode* node) {
    if (!node || node->isTextNode()) return false;
    const std::string_view tag = node->tagName();
    if (tag != "button" && tag != "BUTTON") return false;
    const std::string& d = styleVal(node, Prop::Display);
    return d != "flex" && d != "inline-flex" && d != "grid" && d != "inline-grid";
}

// How far below a block's top its contents start, being flowHeight high.
float contentTop(const LayoutNode* node, float height, float flowHeight) {
    const float spare = height - flowHeight;
    if (centresContent(node)) return spare > 0.5f ? spare / 2.0f : 0.0f;
    Alignment a = parseAlignment(styleVal(node, Prop::AlignContent));
    // (One thing to place: what shares space out puts it in the middle. It does
    // not go above the top.)
    if (a.at == "space-around" || a.at == "space-evenly") a.at = "center";
    a.safe = true;
    return alignedOffset(a, spare, false);
}

void moveContents(LayoutNode* node, float dy) {
    shiftContentY(node, dy);
    if (centresContent(node)) return;
    if (hasBaseline(node->box.baselineOffset)) node->box.baselineOffset += dy;
    if (hasBaseline(node->box.firstBaselineOffset)) node->box.firstBaselineOffset += dy;
}

} // namespace

bool alignsBlockContent(const LayoutNode* node) {
    const std::string& v = styleVal(node, Prop::AlignContent);
    if (v.empty() || v == "normal") return false;
    const std::string& d = styleVal(node, Prop::Display);
    return d == "block" || d == "flow-root" || d == "inline-block" || d == "list-item";
}

void placeBlockContent(LayoutNode* node, float flowHeight) {
    if (centresContent(node) || alignsBlockContent(node))
        moveContents(node, contentTop(node, node->box.contentRect.height, flowHeight));
}

void placeBlockContentAt(LayoutNode* node, float height) {
    if (!node || node->isTextNode() || !(centresContent(node) || alignsBlockContent(node))) return;
    const LayoutBox& box = node->box;
    moveContents(node, contentTop(node, height, box.flowHeight) - contentTop(node, box.contentRect.height, box.flowHeight));
}

void shiftContentY(LayoutNode* node, float dy) {
    if (!node || dy == 0.0f) return;
    float dx = 0.0f;
    if (flowsInUse()) turnMove(node, dx, dy);
    for (auto& part : node->box.partBoxes) {
        part.contentRect.x += dx;
        part.contentRect.y += dy;
    }
    for (auto* child : getLayoutChildren(node)) {
        if (!child) continue;
        child->box.contentRect.x += dx;
        child->box.contentRect.y += dy;
        if (child->isTextNode())
            for (auto& tr : child->box.textRuns) {
                tr.x += dx;
                tr.y += dy;
            }
    }
}

} // namespace htmlayout::layout
