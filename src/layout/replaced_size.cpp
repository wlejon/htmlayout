#include "layout/replaced_size.h"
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
    if (value.empty() || value == "auto" || value == "none") return -1.0f;
    const char* s = value.c_str();
    if (std::strncmp(s, "auto", 4) == 0 && std::isspace(static_cast<unsigned char>(s[4]))) {
        s += 4;
        while (*s && std::isspace(static_cast<unsigned char>(*s))) ++s;
        if (!*s) return -1.0f;
    }
    char* end = nullptr;
    const double w = std::strtod(s, &end);
    if (end == s || w <= 0) return -1.0f;
    while (*end && std::isspace(static_cast<unsigned char>(*end))) ++end;
    if (*end != '/') return static_cast<float>(w);
    ++end;
    while (*end && std::isspace(static_cast<unsigned char>(*end))) ++end;
    char* end2 = nullptr;
    const double h = std::strtod(end, &end2);
    if (end2 == end || h <= 0) return -1.0f;
    return static_cast<float>(w / h);
}

float clampContentHeight(const LayoutNode* node, float height, float fontSize) {
    return limits(node, Prop::MinHeight, Prop::MaxHeight, node->availableHeight, node->availableHeight > 0.0f,
                  edgesV(node->box), fontSize)(height);
}

float replacedRatio(const LayoutNode* node) {
    if (!node->hasIntrinsicRatio()) return 0.0f;
    float w = 0, h = 0;
    if (!node->intrinsicSize(w, h, 0.0f) || !(w > 0.0f) || !(h > 0.0f)) return 0.0f;
    // `auto` in the value lets the element's own ratio win.
    const std::string& set = styleVal(node, Prop::AspectRatio);
    const float ratio = set.find("auto") == std::string::npos ? parseAspectRatio(set) : -1.0f;
    return ratio > 0.0f ? ratio : w / h;
}

bool replacedSize(const LayoutNode* node, float availableWidth, float fontSize, ReplacedSize& out) {
    const float ratio = replacedRatio(node);
    if (!(ratio > 0.0f)) return false;
    const float eh = edgesH(node->box), ev = edgesV(node->box);
    float naturalW = 0, naturalH = 0;
    node->intrinsicSize(naturalW, naturalH, availableWidth - eh);
    if (!(naturalW > 0.0f)) return false;

    const bool heightKnown = node->availableHeight > 0.0f;
    const Limits lw = limits(node, Prop::MinWidth, Prop::MaxWidth, availableWidth, true, eh, fontSize);
    const Limits lh = limits(node, Prop::MinHeight, Prop::MaxHeight, node->availableHeight, heightKnown, ev, fontSize);
    const float h = contentSize(node, Prop::Height, node->availableHeight, heightKnown, ev, fontSize);
    if (node->overrideContentWidth >= 0.0f) {
        out.width = node->overrideContentWidth;
        out.height = lh(h >= 0.0f ? h : out.width / ratio);
        return true;
    }
    const float w = contentSize(node, Prop::Width, availableWidth, true, eh, fontSize);
    if (w >= 0.0f) {
        out.width = lw(w);
        out.height = lh(h >= 0.0f ? h : out.width / ratio);
    } else if (h >= 0.0f) {
        out.height = lh(h);
        out.width = lw(out.height * ratio);
    } else {
        out = constrain(naturalW, naturalW / ratio, lw, lh);
    }
    return true;
}

bool isCompressible(const LayoutNode* node, Prop size, Prop maxSize) {
    if (!isPercentage(styleVal(node, size)) && !isPercentage(styleVal(node, maxSize))) return false;
    float w = 0, h = 0;
    return node->intrinsicSize(w, h, 0.0f);
}

float replacedAutoWidth(const LayoutNode* node, float natural, float fontSize) {
    const float ratio = replacedRatio(node);
    if (!(ratio > 0.0f)) return natural;
    const float ev = edgesV(node->box);
    const auto length = [&](Prop p) { return contentSize(node, p, 0.0f, false, ev, fontSize); };
    if (const float h = length(Prop::Height); h >= 0.0f) natural = h * ratio;
    const float lo = length(Prop::MinHeight), hi = length(Prop::MaxHeight);
    if (hi >= 0.0f) natural = std::min(natural, hi * ratio);
    if (lo >= 0.0f) natural = std::max(natural, lo * ratio);
    return natural;
}

} // namespace htmlayout::layout
