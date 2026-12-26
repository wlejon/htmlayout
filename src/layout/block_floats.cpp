#include "layout/block.h"
#include "layout/block_internal.h"
#include "layout/containment.h"
#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/replaced_size.h"
#include "../from_chars_compat.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>

namespace htmlayout::layout {

using layout::styleVal;

// Does this box establish a new block formatting context (CSS2 §9.4.1)?
// BFC roots contain their floats, don't collapse margins with their
// children, and — when sitting beside a float — narrow to the space
// between the float edges instead of overlapping them.
bool nodeEstablishesBFC(LayoutNode* node) {
    if (!node->parent()) return true; // root element: the initial BFC
    auto& style = node->computedStyle();
    const std::string& ov = styleVal(node, Prop::Overflow);
    const std::string& ovx = styleVal(node, Prop::OverflowX);
    const std::string& ovy = styleVal(node, Prop::OverflowY);
    if ((ov != "visible" && !ov.empty()) ||
        (ovx != "visible" && !ovx.empty()) ||
        (ovy != "visible" && !ovy.empty()))
        return true;
    const std::string& disp = styleVal(node, Prop::Display);
    if (disp == "inline-block" || disp == "flex" || disp == "inline-flex" ||
        disp == "grid" || disp == "inline-grid" || disp == "flow-root" ||
        disp == "table-cell" || disp == "table-caption" ||
        disp == "-webkit-box")  // (-webkit-inline-box reads as inline-block)
        return true;
    // So does one whose lines go another way than its parent's (CSS Writing
    // Modes §3.1).
    if (flowsInUse() && breaksFlow(node)) return true;
    const std::string& position = styleVal(node, Prop::Position);
    if (position == "absolute" || position == "fixed")
        return true;
    const std::string& flt = styleVal(node, Prop::Float);
    if (flt == "left" || flt == "right")
        return true;
    if (alignsBlockContent(node)) return true;
    // A flex or grid item establishes an independent formatting context
    // (Flexbox §4, Grid §6.1).
    if (LayoutNode* p = node->parent()) {
        const std::string& pd = styleVal(p, Prop::Display);
        if (pd == "flex" || pd == "inline-flex" ||
            pd == "grid" || pd == "inline-grid")
            return true;
    }
    // Multi-column containers are formatting-context roots too.
    const std::string& mcCount = styleVal(node, Prop::ColumnCount);
    const std::string& mcWidth = styleVal(node, Prop::ColumnWidth);
    if ((!mcCount.empty() && mcCount != "auto") ||
        (!mcWidth.empty() && mcWidth != "auto"))
        return true;
    return containmentOf(node).independent;
}

// Get available width at a given Y position accounting for floats.
// A float with a circle shape (shape-outside) only excludes the chord
// of the circle covered by the queried band — outside the circle's
// vertical range content flows past the float box entirely.
std::pair<float, float> blockAvailableAtY(const std::vector<BlockFloatRect>& floats,
                                          float childAvailable, float y, float h) {
    float leftEdge = 0;
    float rightEdge = childAvailable;
    float effectiveH = h > 0 ? h : 1.0f; // treat zero-height as point query
    for (auto& f : floats) {
        if (!(y + effectiveH > f.y && y < f.y + f.height)) continue;
        if (f.shapeR >= 0) {
            // Vertical distance from the circle's center to the nearest
            // edge of the band (0 when the band covers the center).
            float dy = 0;
            if (f.shapeCy < y) dy = y - f.shapeCy;
            else if (f.shapeCy > y + effectiveH) dy = f.shapeCy - (y + effectiveH);
            if (dy >= f.shapeR) continue; // band misses the circle
            float half = std::sqrt(std::max(0.0f, f.shapeR * f.shapeR - dy * dy));
            if (f.isLeft) {
                leftEdge = std::max(leftEdge,
                    std::min(f.x + f.width, f.shapeCx + half));
            } else {
                rightEdge = std::min(rightEdge,
                    std::max(f.x, f.shapeCx - half));
            }
        } else if (f.isLeft) {
            leftEdge = std::max(leftEdge, f.x + f.width);
        } else {
            rightEdge = std::min(rightEdge, f.x);
        }
    }
    return {leftEdge, rightEdge};
}

void setFloatsBeside(LayoutNode* child, const std::vector<FloatRect>& floats, float x, float y) {
    std::vector<FloatRect> beside;
    for (const FloatRect& f : floats)
        if (f.y + f.height > y) beside.push_back(f.moved(-x, -y));
    if (beside == child->floatsBeside) return;
    child->floatsBeside = std::move(beside);
    child->cachedAvailWidth = std::numeric_limits<float>::quiet_NaN();
}

float nextFloatEnd(const std::vector<BlockFloatRect>& floats, float y, float h) {
    float next = std::numeric_limits<float>::max();
    for (const auto& f : floats)
        if (y + std::max(h, 1.0f) > f.y && y < f.y + f.height) next = std::min(next, f.y + f.height);
    return next == std::numeric_limits<float>::max() ? -1.0f : next;
}

void askAfresh(LayoutNode* child, float available) {
    if (child->lastLayoutPass != currentLayoutPass() || !isAutoOrIndefinite(child)) return;
    const bool answered = !child->box.dirty && child->visitPresetH == 0.0f &&
                          child->visitPresetW == child->box.contentRect.width &&
                          child->cachedAvailWidth == available &&
                          child->cachedAvailHeight == child->availableHeight &&
                          child->cachedOverrideWidth == child->overrideContentWidth &&
                          child->cachedOverrideHeight == child->overrideContentHeight;
    if (!answered) child->box.contentRect.height = 0.0f;
}

bool alignsAcross(const LayoutNode* child, const LayoutNode* parent) {
    const std::string& own = styleVal(child, Prop::JustifySelf);
    const std::string& v = own.empty() || own == "auto" ? styleVal(parent, Prop::JustifyItems) : own;
    return !v.empty() && v != "auto" && v != "normal" && v != "legacy" && v != "stretch";
}

float fitAcross(LayoutNode* child, float room, float fontSize, TextMetrics& metrics) {
    const std::string& w = styleVal(child, Prop::Width);
    float ownW = 0.0f, ownH = 0.0f;
    if (!(w.empty() || w == "auto") || styleVal(child, Prop::Display) == "table" || child->intrinsicSize(ownW, ownH, room))
        return -1.0f;
    float fs = resolveLength(styleVal(child, Prop::FontSize), fontSize, fontSize);
    if (fs <= 0.0f) fs = fontSize;
    const Edges m = resolveEdges(child, kMarginProps, room, fs), p = resolveEdges(child, kPaddingProps, room, fs);
    const Edges b = resolveBorders(child, room, fs);
    const float avail = std::max(0.0f, room - m.left - m.right - p.left - p.right - b.left - b.right);
    const float fit = std::min(computeMaxContentWidth(child, metrics), std::max(computeMinContentWidth(child, metrics), avail));
    return holdWidth(child, fit, room, fs, metrics);
}

bool isAutoOrIndefinite(LayoutNode* node) {
    const std::string& h = styleVal(node, Prop::Height);
    return h.empty() || h == "auto" || isIndefiniteHeight(node, h);
}

void takeBaselines(LayoutNode* node, const LayoutNode* child, float y) {
    const LayoutBox& b = child->box;
    if (!hasBaseline(b.baselineOffset) && !hasBaseline(b.firstBaselineOffset) && !isScrollContainer(child)) return;
    float last = hasBaseline(b.baselineOffset) ? b.baselineOffset : b.firstBaselineOffset;
    // What scrolls stands on its bottom edge.
    if (isScrollContainer(child)) last = b.contentRect.height + b.padding.bottom + b.border.bottom + b.margin.bottom;
    node->box.baselineOffset = y + last;
    if (!hasBaseline(node->box.firstBaselineOffset) && (hasBaseline(b.firstBaselineOffset) || hasBaseline(b.baselineOffset)))
        node->box.firstBaselineOffset =
            y + (hasBaseline(b.firstBaselineOffset) ? b.firstBaselineOffset : b.baselineOffset);
}

float layoutBesideFloats(LayoutNode* child, const std::vector<BlockFloatRect>& floats, float childAvailable,
                         TextMetrics& metrics, float& y) {
    LayoutBox& b = child->box;
    const auto isAuto = [&](Prop p) { const std::string& v = styleVal(child, p); return v.empty() || v == "auto"; };
    const bool fills = isAuto(Prop::Width) && styleVal(child, Prop::Display) != "table" && !child->hasIntrinsicRatio();
    const bool autoLeft = styleVal(child, Prop::MarginLeft) == "auto", autoRight = styleVal(child, Prop::MarginRight) == "auto";
    float fontSize = resolveLength(styleVal(child, Prop::FontSize), 16.0f, 16.0f);
    const auto layoutAt = [&](float width) {
        if (child->overrideContentWidth == width) return;
        child->overrideContentWidth = width;
        if (isAutoOrIndefinite(child)) b.contentRect.height = 0.0f;
        layoutNode(child, childAvailable, metrics);
    };
    for (;;) {
        const auto [from, to] = blockAvailableAtY(floats, childAvailable, y, b.fullHeight());
        const bool narrowed = from > 0.0f || to < childAvailable;
        if (!narrowed) {
            layoutAt(-1.0f);
            return b.margin.left;
        }
        const float left = autoLeft ? from : std::max(from, b.margin.left);
        const float right = autoRight ? to : std::min(to, childAvailable - b.margin.right);
        const float edges = b.fullWidth() - b.contentRect.width;
        if (fills) {
            const float width = std::max(0.0f, right - left - edges);
            layoutAt(holdWidth(child, width, childAvailable, fontSize, metrics));
        }
        const float next = nextFloatEnd(floats, y, b.fullHeight());
        if (next < 0.0f || left + b.fullWidth() <= (fills ? right : to) + 0.01f) {
            child->overrideContentWidth = -1.0f;
            const float room = std::max(0.0f, right - left - b.fullWidth());
            return left + (autoLeft ? (autoRight ? room / 2.0f : room) : 0.0f);
        }
        y = next;
    }
}

// Place a floated child with its margin-box top at `atY`, register its
// exclusion (including any shape-outside: circle geometry), and return.
void placeBlockFloat(LayoutNode* child, float atY, float childAvailable, float fontSize,
                     TextMetrics& metrics, std::vector<BlockFloatRect>& floats) {
    auto& childStyle = child->computedStyle();
    const std::string& childFloat = styleVal(child, Prop::Float);
    askAfresh(child, childAvailable);
    layoutNode(child, childAvailable, metrics);

    float floatWidth = child->box.fullWidth() + child->box.margin.left + child->box.margin.right;
    float floatHeight = child->box.fullHeight() + child->box.margin.top + child->box.margin.bottom;

    // CSS2 §9.5.1 rule 5: a float's outer top may not be higher than the
    // outer top of any earlier float in the same formatting context.
    for (auto& f : floats) atY = std::max(atY, f.y);

    // Rules 2/3/7: if the float doesn't fit between the exclusions at
    // atY, move it down to the next Y where the set of intersecting
    // floats changes (a float bottom) until it fits — or until no float
    // intersects its band (a float wider than the containing block
    // itself just overflows).
    for (;;) {
        auto [le, re] = blockAvailableAtY(floats, childAvailable, atY, floatHeight);
        if (floatWidth <= std::max(0.0f, re - le)) break;
        const float nextY = nextFloatEnd(floats, atY, floatHeight);
        if (nextY < 0) break;
        atY = nextY;
    }

    auto [leftEdge, rightEdge] = blockAvailableAtY(floats, childAvailable, atY, floatHeight);

    BlockFloatRect fr{0, atY, floatWidth, floatHeight, childFloat == "left"};
    if (childFloat == "left") {
        child->box.contentRect.x = leftEdge + child->box.margin.left +
            child->box.padding.left + child->box.border.left;
        fr.x = leftEdge;
    } else {
        child->box.contentRect.x = rightEdge - floatWidth + child->box.margin.left +
            child->box.padding.left + child->box.border.left;
        fr.x = rightEdge - floatWidth;
    }
    child->box.contentRect.y = atY + child->box.margin.top +
        child->box.padding.top + child->box.border.top;

    // shape-outside: circle(<r>) — content wraps the circle's chord
    // instead of the margin box. The reference box defaults to the
    // margin box; a percentage radius resolves against
    // sqrt(w² + h²)/√2 (CSS Shapes §basic-shape).
    const std::string& shapeOutside = styleVal(child, Prop::ShapeOutside);
    if (shapeOutside.rfind("circle(", 0) == 0) {
        std::string arg = shapeOutside.substr(7);
        size_t stop = arg.find_first_of(")");
        size_t at = arg.find(" at ");
        if (at != std::string::npos && at < stop) stop = at;
        arg = arg.substr(0, stop);
        while (!arg.empty() && std::isspace((unsigned char)arg.front())) arg.erase(arg.begin());
        while (!arg.empty() && std::isspace((unsigned char)arg.back())) arg.pop_back();
        float r = -1.0f;
        if (arg.empty() || arg == "closest-side") {
            r = std::min(floatWidth, floatHeight) * 0.5f;
        } else if (arg == "farthest-side") {
            r = std::max(floatWidth, floatHeight) * 0.5f;
        } else if (!arg.empty() && arg.back() == '%') {
            float pct = 0;
            htmlayout::from_chars_fp(arg.data(), arg.data() + arg.size(), pct);
            r = pct * 0.01f * std::sqrt(
                (floatWidth * floatWidth + floatHeight * floatHeight) * 0.5f);
        } else {
            r = resolveLength(arg, floatWidth, fontSize);
        }
        if (r >= 0) {
            fr.shapeCx = fr.x + floatWidth * 0.5f;
            fr.shapeCy = fr.y + floatHeight * 0.5f;
            fr.shapeR = r;
        }
    }
    floats.push_back(fr);
    // (Lines and other floats keep clear of where it was placed.)
    moveOnLine(child, childAvailable, fontSize);
}

// Fieldset with a rendered legend (CSS rendering §fieldset): the first
// in-flow legend child straddles the block-start border — shrink-to-fit,
// positioned at the fieldset's border-box top — and the fieldset content
// is pushed down below it (the legend's margin box replaces the block-
// start border in the flow). Laid out here, then skipped in the loop.
LayoutNode* fieldsetLegendOf(LayoutNode* node) {
    const std::string_view ntag = node->tagName();
    if (ntag != "fieldset" && ntag != "FIELDSET") return nullptr;
    for (auto* c : getLayoutChildren(node)) {
        if (c->isTextNode()) continue;
        if (styleVal(c, Prop::Display) == "none") continue;
        const std::string_view ctag = c->tagName();
        return ctag == "legend" || ctag == "LEGEND" ? c : nullptr;  // only the first in-flow child can be it
    }
    return nullptr;
}

LayoutNode* layoutFieldsetLegend(LayoutNode* node, float childAvailable,
                                 TextMetrics& metrics, float& cursorY) {
    LayoutNode* fieldsetLegend = fieldsetLegendOf(node);
    if (fieldsetLegend) {
        layoutNode(fieldsetLegend, childAvailable, metrics);
        auto& lb = fieldsetLegend->box;
        float padBorderH = lb.padding.left + lb.padding.right +
                           lb.border.left + lb.border.right;
        float legMax = computeMaxContentWidth(fieldsetLegend, metrics);
        float legContent = std::min(legMax,
            std::max(0.0f, childAvailable - padBorderH));
        if (legContent < 0) legContent = 0;
        lb.contentRect.width = legContent;
        // Inset horizontally to the fieldset's content-left; pull the
        // border-box top up to the fieldset border-box top.
        lb.contentRect.x = lb.margin.left + lb.border.left + lb.padding.left;
        lb.contentRect.y = -(node->box.border.top + node->box.padding.top) +
                           lb.margin.top + lb.border.top + lb.padding.top;
        float legMarginH = lb.fullHeight() + lb.margin.top + lb.margin.bottom;
        float push = legMarginH - node->box.border.top;
        if (push > 0.0f) cursorY += push;
    }
    return fieldsetLegend;
}

} // namespace htmlayout::layout
