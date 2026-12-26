#include "layout/replaced_size.h"
#include "css/ratio.h"
#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace htmlayout::layout {

using layout::styleVal;

namespace {

constexpr float kNoLimit = std::numeric_limits<float>::max();

bool isPercentage(const std::string& v) { return v.find('%') != std::string::npos; }

// A size property as a content size: -1 for auto, none, a keyword, and a
// percentage of a size that is not known.
float contentSize(const LayoutNode* n, Prop prop, float reference, bool referenceKnown, float edges, float fontSize) {
    const std::string& v = styleVal(n, prop);
    if (referenceKnown && isStretchKeyword(v)) {
        const bool across = prop == Prop::Width || prop == Prop::MinWidth || prop == Prop::MaxWidth;
        const Edges& m = n->box.margin;
        return std::max(0.0f, reference - edges - (across ? m.left + m.right : m.top + m.bottom));
    }
    if (v.empty() || v == "auto" || v == "none" || isIntrinsicSizingKeyword(v)) return -1.0f;
    if (!referenceKnown && isPercentage(v)) return -1.0f;
    const float px = resolveLength(v, reference, fontSize);
    const bool borderBox = styleVal(n, Prop::BoxSizing) == "border-box";
    return std::max(0.0f, borderBox ? px - edges : px);
}

float edgesH(const LayoutBox& b) { return b.padding.left + b.padding.right + b.border.left + b.border.right; }
float edgesV(const LayoutBox& b) { return b.padding.top + b.padding.bottom + b.border.top + b.border.bottom; }

struct Limits {
    float lo = 0, hi = kNoLimit;
    float operator()(float v) const { return std::max(lo, std::min(hi, v)); }
};

Limits limits(const LayoutNode* n, Prop minP, Prop maxP, float reference, bool known, float edges, float fontSize) {
    Limits out;
    const float lo = contentSize(n, minP, reference, known, edges, fontSize);
    const float hi = contentSize(n, maxP, reference, known, edges, fontSize);
    if (lo >= 0) out.lo = lo;
    if (hi >= 0) out.hi = std::max(hi, out.lo);
    return out;
}

// The §10.4 table for a natural size w x h.
ReplacedSize constrain(float w, float h, const Limits& lw, const Limits& lh) {
    const bool wide = w > lw.hi, narrow = w < lw.lo, tall = h > lh.hi, low = h < lh.lo;
    const float hOverW = h / w, wOverH = w / h;
    if (wide && tall) {
        if (lw.hi / w <= lh.hi / h) return {lw.hi, std::max(lh.lo, lw.hi * hOverW)};
        return {std::max(lw.lo, lh.hi * wOverH), lh.hi};
    }
    if (narrow && low) {
        if (lw.lo / w <= lh.lo / h) return {std::min(lw.hi, lh.lo * wOverH), lh.lo};
        return {lw.lo, std::min(lh.hi, lw.lo * hOverW)};
    }
    if (narrow && tall) return {lw.lo, lh.hi};
    if (wide && low) return {lw.hi, lh.lo};
    if (wide) return {lw.hi, std::max(lh.lo, lw.hi * hOverW)};
    if (narrow) return {lw.lo, std::min(lh.hi, lw.lo * hOverW)};
    if (tall) return {std::max(lw.lo, lh.hi * wOverH), lh.hi};
    if (low) return {std::min(lw.hi, lh.lo * wOverH), lh.lo};
    return {w, h};
}

} // namespace

float parseAspectRatio(const std::string& value) {
    if (value.empty() || value == "auto") return -1.0f;
    css::AspectRatioValue parsed;
    return css::parseAspectRatioValue(value, parsed) ? parsed.ratio() : -1.0f;
}

float clampContentHeight(const LayoutNode* node, float height, float fontSize) {
    return limits(node, Prop::MinHeight, Prop::MaxHeight, node->availableHeight, node->availableHeight > 0.0f,
                  edgesV(node->box), fontSize)(height);
}

float PreferredRatio::width(float height, float edgesH, float edgesV) const {
    return ofBorderBox ? std::max(0.0f, (height + edgesV) * value - edgesH) : height * value;
}

float PreferredRatio::height(float width, float edgesH, float edgesV) const {
    return ofBorderBox ? std::max(0.0f, (width + edgesH) / value - edgesV) : width / value;
}

PreferredRatio preferredRatio(const LayoutNode* node) {
    const std::string& set = styleVal(node, Prop::AspectRatio);
    // `auto` in the value lets the element's own ratio win, and the ratio is
    // of the content box whatever box-sizing says.
    const bool isAuto = set.empty() || set.find("auto") != std::string::npos;
    PreferredRatio out;
    out.value = parseAspectRatio(set);
    // (Of the page's width to its height, whichever of them the lines run along.)
    if (out && isVertical(currentFlow())) out.value = 1.0f / out.value;
    out.ofBorderBox = !isAuto && styleVal(node, Prop::BoxSizing) == "border-box";
    float w = 0, h = 0;
    if (node->hasIntrinsicRatio()) {
        if (!naturalSize(node, w, h, 0.0f) || !(w > 0.0f) || !(h > 0.0f)) return {};
        if (isAuto || !out) return {w / h, false};
        return out;
    }
    if (!out) return {};
    const std::string& d = styleVal(node, Prop::Display);
    if (d == "inline" && !node->intrinsicSize(w, h, 0.0f)) return {};
    // The parts of a table take their sizes from its rows and columns.
    if (d.starts_with("table-") && d != "table-caption") return {};
    return out;
}

float replacedRatio(const LayoutNode* node) {
    return node->hasIntrinsicRatio() ? std::max(0.0f, preferredRatio(node).value) : 0.0f;
}

bool isScrollContainer(const LayoutNode* node) {
    for (Prop p : {Prop::OverflowX, Prop::OverflowY, Prop::Overflow}) {
        const std::string& v = styleVal(node, p);
        if (v == "auto" || v == "scroll" || v == "hidden") return true;
    }
    return false;
}

bool standsOnItsEdge(const LayoutNode* node) {
    const std::string& d = styleVal(node, Prop::Display);
    return isScrollContainer(node) && d.find("flex") == std::string::npos && d.find("grid") == std::string::npos &&
           d.find("table") == std::string::npos;
}

bool hasAutomaticMinimum(const LayoutNode* node, Prop minSize) {
    const std::string& v = styleVal(node, minSize);
    return (v.empty() || v == "auto") && !isScrollContainer(node);
}

float ratioContentWidth(const LayoutNode* node, float edgesH, float edgesV, bool percentages, float fontSize) {
    const PreferredRatio ratio = preferredRatio(node);
    if (!ratio || node->hasIntrinsicRatio()) return -1.0f;
    const bool known = percentages && node->availableHeight > 0.0f;
    const float h = contentSize(node, Prop::Height, node->availableHeight, known, edgesV, fontSize);
    if (h < 0.0f) return -1.0f;
    const Limits lh = limits(node, Prop::MinHeight, Prop::MaxHeight, node->availableHeight, known, edgesV, fontSize);
    return ratio.width(lh(h), edgesH, edgesV);
}

float ratioHeldWidth(const LayoutNode* node, float width, float edgesH, float edgesV, float fontSize, bool percentages) {
    const PreferredRatio ratio = preferredRatio(node);
    if (!ratio || node->hasIntrinsicRatio()) return width;
    const bool known = percentages && node->availableHeight > 0.0f;
    if (contentSize(node, Prop::Height, node->availableHeight, known, edgesV, fontSize) >= 0.0f) return width;
    const Limits lh = limits(node, Prop::MinHeight, Prop::MaxHeight, node->availableHeight, known, edgesV, fontSize);
    if (lh.hi < kNoLimit) width = std::min(width, ratio.width(lh.hi, edgesH, edgesV));
    // A border box is as high as its padding and border at the least.
    if (ratio.ofBorderBox) width = std::max(width, ratio.width(0.0f, edgesH, edgesV));
    return lh.lo > 0.0f ? std::max(width, ratio.width(lh.lo, edgesH, edgesV)) : width;
}

float ratioAutoWidth(LayoutNode* node, float edgesH, float edgesV, float fontSize, TextMetrics& metrics) {
    const float w = ratioContentWidth(node, edgesH, edgesV, true, fontSize);
    return w >= 0.0f && hasAutomaticMinimum(node, Prop::MinWidth) ? std::max(w, computeMinContentWidth(node, metrics)) : w;
}

bool replacedSize(const LayoutNode* node, float availableWidth, float fontSize, ReplacedSize& out) {
    if (!node->hasIntrinsicRatio()) return false;
    const PreferredRatio ratio = preferredRatio(node);
    if (!ratio) return false;
    const float eh = edgesH(node->box), ev = edgesV(node->box);
    float naturalW = 0, naturalH = 0;
    naturalSize(node, naturalW, naturalH, availableWidth - eh);
    if (!(naturalW > 0.0f)) return false;

    const bool heightKnown = node->availableHeight > 0.0f;
    const Limits lw = limits(node, Prop::MinWidth, Prop::MaxWidth, availableWidth, true, eh, fontSize);
    const Limits lh = limits(node, Prop::MinHeight, Prop::MaxHeight, node->availableHeight, heightKnown, ev, fontSize);
    const float h = contentSize(node, Prop::Height, node->availableHeight, heightKnown, ev, fontSize);
    if (node->overrideContentWidth >= 0.0f) {
        out.width = node->overrideContentWidth;
        out.height = lh(h >= 0.0f ? h : ratio.height(out.width, eh, ev));
        return true;
    }
    const float w = contentSize(node, Prop::Width, availableWidth, true, eh, fontSize);
    if (w >= 0.0f) {
        out.width = lw(w);
        out.height = lh(h >= 0.0f ? h : ratio.height(out.width, eh, ev));
    } else if (h >= 0.0f) {
        out.height = lh(h);
        out.width = lw(ratio.width(out.height, eh, ev));
    } else if (ratio.ofBorderBox) {
        // The table's sizes are of the box the ratio is of.
        const auto grown = [](const Limits& l, float edges) {
            return Limits{l.lo + edges, l.hi < kNoLimit ? l.hi + edges : kNoLimit};
        };
        const float border = naturalW + eh;
        out = constrain(border, border / ratio.value, grown(lw, eh), grown(lh, ev));
        out.width = std::max(0.0f, out.width - eh);
        out.height = std::max(0.0f, out.height - ev);
    } else {
        out = constrain(naturalW, naturalW / ratio.value, lw, lh);
    }
    return true;
}

bool isCompressible(const LayoutNode* node, Prop size, Prop maxSize) {
    if (!isPercentage(styleVal(node, size)) && !isPercentage(styleVal(node, maxSize))) return false;
    float w = 0, h = 0;
    return node->intrinsicSize(w, h, 0.0f);
}

float replacedAutoWidth(const LayoutNode* node, float natural, float fontSize) {
    if (!node->hasIntrinsicRatio()) return natural;
    const PreferredRatio ratio = preferredRatio(node);
    if (!ratio) return natural;
    const float eh = edgesH(node->box), ev = edgesV(node->box);
    const auto length = [&](Prop p) { return contentSize(node, p, 0.0f, false, ev, fontSize); };
    if (const float h = length(Prop::Height); h >= 0.0f) natural = ratio.width(h, eh, ev);
    const float lo = length(Prop::MinHeight), hi = length(Prop::MaxHeight);
    if (hi >= 0.0f) natural = std::min(natural, ratio.width(hi, eh, ev));
    if (lo >= 0.0f) natural = std::max(natural, ratio.width(lo, eh, ev));
    return natural;
}

} // namespace htmlayout::layout
