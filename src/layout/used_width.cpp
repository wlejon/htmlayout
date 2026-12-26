// The width a box is used at: held by its limits, and its inline margins
// shared out beside it.
#include "layout/formatting_context.h"
#include "layout/flex_items.h"
#include "layout/replaced_size.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"
#include <algorithm>
#include <string>

namespace htmlayout::layout {

void shareInlineMargins(LayoutNode* node, float availableWidth) {
    const std::string& display = styleVal(node, Prop::Display);
    if (styleVal(node, Prop::Float) != "none" || display.starts_with("inline-")) return;
    // Those of an item are its container's to share.
    if (node->overrideContentWidth >= 0.0f) return;
    LayoutBox& box = node->box;
    const float used = box.contentRect.width + box.padding.left + box.padding.right + box.border.left + box.border.right;
    const bool left = styleVal(node, Prop::MarginLeft) == "auto", right = styleVal(node, Prop::MarginRight) == "auto";
    const bool rtl = node->parent() && styleVal(node->parent(), Prop::Direction) == "rtl";
    if (left || right) {
        const float room = availableWidth - used;
        if (rtl && room < (right ? 0.0f : box.margin.right)) {
            // What does not fit reaches out at the end.
            if (right) box.margin.right = 0.0f;
            box.margin.left = room - box.margin.right;
        } else if (left && right) box.margin.left = box.margin.right = std::max(0.0f, room / 2.0f);
        else if (left) box.margin.left = std::max(0.0f, room - box.margin.right);
        else box.margin.right = std::max(0.0f, room - box.margin.left);
        return;
    }
    // Over-constrained: width and both margins are given and do not come to the
    // containing block's. The margin at the end takes the slack, or is short of
    // it: margin-left where the containing block (not the box itself) is rtl; to
    // the right it moves nothing.
    const std::string& position = styleVal(node, Prop::Position);
    const bool table = display == "table";
    if (!rtl || (styleVal(node, Prop::Width) == "auto" && !table) || position == "absolute" || position == "fixed" ||
        !(display == "block" || display == "flow-root" || display == "list-item" || display == "flex" || display == "grid" || table))
        return;
    if (table) {
        const std::string& around = styleVal(node->parent(), Prop::Display);
        if (around.ends_with("flex") || around.ends_with("grid")) return;
    }
    box.margin.left = availableWidth - used - box.margin.right;
}

float holdWidth(LayoutNode* node, float width, float available, float fontSize, TextMetrics& metrics) {
    const LayoutBox& b = node->box;
    const float edges = b.padding.left + b.padding.right + b.border.left + b.border.right;
    const auto limit = [&](Prop p) {
        const std::string& v = styleVal(node, p);
        if (v.empty() || v == "auto" || v == "none") return -1.0f;
        if (isIntrinsicSizingKeyword(v))
            return intrinsicKeywordWidth(node, v, available - b.margin.left - b.margin.right - edges, metrics);
        const float w = resolveLength(v, available, fontSize);
        return std::max(0.0f, styleVal(node, Prop::BoxSizing) == "border-box" ? w - edges : w);
    };
    if (const std::string& set = styleVal(node, Prop::Width); set.empty() || set == "auto")
        width = ratioHeldWidth(node, width, edges, b.padding.top + b.padding.bottom + b.border.top + b.border.bottom,
                               fontSize);
    if (const float hi = limit(Prop::MaxWidth); hi >= 0) width = std::min(width, hi);
    if (const float lo = limit(Prop::MinWidth); lo >= 0) width = std::max(width, lo);
    return width;
}

} // namespace htmlayout::layout
