// Heights known from the styles alone, before anything is laid out: what a
// content width that follows from a height is taken from.
#include "layout/block_internal.h"
#include "layout/formatting_context.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"
#include <algorithm>

namespace htmlayout::layout {

float setContentHeight(const LayoutNode* node, float of, float fontSize) {
    const std::string& height = styleVal(node, Prop::Height);
    if (height.empty() || height == "auto" || isIntrinsicSizingKeyword(height)) return -1.0f;
    if (of < 0.0f && height.find('%') != std::string::npos) return -1.0f;
    float h = resolveLength(height, std::max(0.0f, of), fontSize);
    if (styleVal(node, Prop::BoxSizing) == "border-box") {
        const Edges p = resolveEdges(node, kPaddingProps, 0.0f, fontSize), b = resolveBorders(node, 0.0f, fontSize);
        h -= p.top + p.bottom + b.top + b.bottom;
    }
    return std::max(0.0f, h);
}

static float ownFontSize(const LayoutNode* node) {
    const float fs = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
    return fs > 0.0f ? fs : 16.0f;
}

float percentContentHeight(const LayoutNode* node) {
    if (node->isTextNode() || styleVal(node, Prop::Height).find('%') == std::string::npos) return -1.0f;
    // (A percentage of a grid area, of a cell's height or of a containing block
    // further up is not the parent's to say.)
    const std::string& position = styleVal(node, Prop::Position);
    if (position == "absolute" || position == "fixed") return -1.0f;
    const LayoutNode* parent = node->parent();
    if (!parent) return node->viewportHeight > 0.0f ? setContentHeight(node, node->viewportHeight, ownFontSize(node)) : -1.0f;
    const std::string& display = styleVal(parent, Prop::Display);
    if (display.find("grid") != std::string::npos || display.find("table") != std::string::npos) return -1.0f;
    const bool shares = styleVal(parent, Prop::Height).find('%') != std::string::npos;
    const float of = shares ? percentContentHeight(parent) : setContentHeight(parent, -1.0f, ownFontSize(parent));
    return of < 0.0f ? -1.0f : setContentHeight(node, of, ownFontSize(node));
}

} // namespace htmlayout::layout
