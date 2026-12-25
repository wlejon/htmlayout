#include "layout/containment.h"
#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/replaced_size.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace htmlayout::layout {

using layout::styleVal;

namespace {

bool hasWord(std::string_view value, std::string_view word) {
    for (size_t at = value.find(word); at != std::string_view::npos; at = value.find(word, at + 1)) {
        const size_t end = at + word.size();
        if ((at == 0 || value[at - 1] == ' ') && (end == value.size() || value[end] == ' ')) return true;
    }
    return false;
}

enum class Reach : uint8_t { None, NoSize, All };

Reach reachOf(const LayoutNode* node) {
    const std::string& d = styleVal(node, Prop::Display);
    if (d == "none" || d == "contents" || d.starts_with("ruby")) return Reach::None;
    if (d == "inline" || d.empty()) {
        float w = 0.0f, h = 0.0f;
        return node->intrinsicSize(w, h, 0.0f) ? Reach::All : Reach::None;
    }
    if (d == "table" || d == "inline-table" || d == "table-cell") return Reach::NoSize;
    if (d.starts_with("table-") && d != "table-caption") return Reach::None;
    return Reach::All;
}

float fontSizeOf(const LayoutNode* node) {
    const float px = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
    return px > 0.0f ? px : 16.0f;
}

// `none`, or a length; `auto` before either asks for a size remembered from
// when the contents were last laid out, and none is.
float standIn(const LayoutNode* node, Prop p, float fontSize) {
    std::string_view v = styleVal(node, p);
    if (v.starts_with("auto")) {
        v.remove_prefix(4);
        while (!v.empty() && v.front() == ' ') v.remove_prefix(1);
    }
    if (v.empty() || v == "none") return 0.0f;
    return std::max(0.0f, resolveLength(std::string(v), 0.0f, fontSize));
}

} // namespace

Containment containmentOf(const LayoutNode* node) {
    Containment out;
    if (node->isTextNode()) return out;
    const std::string& contain = styleVal(node, Prop::Contain);
    const std::string& container = styleVal(node, Prop::ContainerType);
    const std::string& visibility = styleVal(node, Prop::ContentVisibility);
    const bool contains = !contain.empty() && contain != "none";
    const bool holds = !container.empty() && container != "normal";
    const bool skips = visibility == "hidden" || visibility == "auto";
    if (!contains && !holds && !skips) return out;
    const Reach reach = reachOf(node);
    if (reach == Reach::None) return out;

    if (contains) {
        const bool strict = contain == "strict", most = strict || contain == "content";
        out.size = strict || hasWord(contain, "size");
        out.inlineSize = hasWord(contain, "inline-size");
        out.layout = most || hasWord(contain, "layout");
        out.paint = most || hasWord(contain, "paint");
    }
    if (skips) {
        out.layout = out.paint = true;
        out.size = out.size || visibility == "hidden";
    }
    out.independent = out.layout || out.paint;
    if (holds) {
        const bool both = hasWord(container, "size"), across = hasWord(container, "inline-size");
        out.size = out.size || both;
        out.inlineSize = out.inlineSize || across;
        out.independent = out.independent || both || across;
    }
    if (reach == Reach::NoSize) out.size = out.inlineSize = false;
    return out;
}

bool skipsContents(const LayoutNode* node) {
    return !node->isTextNode() && styleVal(node, Prop::ContentVisibility) == "hidden" && reachOf(node) == Reach::All;
}

void clearSkippedContents(LayoutNode* node) {
    const auto clear = [](LayoutNode* child) {
        if (!child) return;
        clearHiddenBox(child);
        child->box.clampHidden = true;
    };
    clear(node->pseudoBefore());
    for (LayoutNode* child : node->children()) clear(child);
    clear(node->pseudoAfter());
}

float containedWidth(const LayoutNode* node) {
    const Containment c = containmentOf(node);
    return c.size || c.inlineSize ? standIn(node, Prop::ContainIntrinsicWidth, fontSizeOf(node)) : -1.0f;
}

bool applySizeContainment(LayoutNode* node, float preset, float availableWidth, TextMetrics& metrics) {
    const Containment c = containmentOf(node);
    LayoutBox& b = node->box;
    // Nothing outside is aligned with a line inside.
    if (c.layout) b.baselineOffset = b.firstBaselineOffset = -1.0f;
    if (!c.size) return false;

    const float fontSize = fontSizeOf(node);
    float w = 0.0f, h = 0.0f;
    const bool replaced = naturalSize(node, w, h, 0.0f);
    if (replaced && node->overrideContentWidth < 0.0f) {
        const std::string& width = styleVal(node, Prop::Width);
        if (width.empty() || width == "auto")
            b.contentRect.width = holdWidth(node, standIn(node, Prop::ContainIntrinsicWidth, fontSize), availableWidth,
                                            fontSize, metrics);
    }
    const float content = standIn(node, Prop::ContainIntrinsicHeight, fontSize);
    if (b.flowHeight >= 0.0f) b.flowHeight = content;
    if (preset > 0.0f || resolveHeight(node, styleVal(node, Prop::Height), fontSize) >= 0.0f) return false;

    float height = content;
    if (const PreferredRatio ratio = replaced ? PreferredRatio{} : preferredRatio(node)) {
        height = ratio.height(b.contentRect.width, b.padding.left + b.padding.right + b.border.left + b.border.right,
                              b.padding.top + b.padding.bottom + b.border.top + b.border.bottom);
        if (hasAutomaticMinimum(node, Prop::MinHeight)) height = std::max(height, content);
    }
    const float laidOut = b.contentRect.height;
    b.contentRect.height = height;
    applyCalcSizeHeight(node, fontSize);
    b.contentRect.height = clampContentHeight(node, b.contentRect.height, fontSize);
    applyCalcSizeLimits(node, content, fontSize);
    return b.contentRect.height > 0.0f && std::fabs(b.contentRect.height - laidOut) > 0.001f;
}

} // namespace htmlayout::layout
