#include "layout/text_box_trim.h"

#include "layout/formatting_context.h"
#include "layout/style_cache.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::layout {

namespace {

bool isBlockContainer(const std::string& display) {
    return display == "block" || display == "list-item" || display == "flow-root" || display == "inline-block" ||
           display == "table-cell";
}

// Whether `child` is the first (or last) in-flow content of `parent`.
bool isAtEdge(const LayoutNode* child, LayoutNode* parent, bool first) {
    const std::vector<LayoutNode*>& all = getLayoutChildren(parent);
    for (size_t k = 0; k < all.size(); ++k) {
        LayoutNode* n = all[first ? k : all.size() - 1 - k];
        if (n == child) return true;
        if (n->isTextNode()) {
            const std::string_view text = n->textContent();
            if (text.find_first_not_of(" \t\n\r\f") != std::string_view::npos) return false;
            continue;
        }
        if (styleVal(n, Prop::Display) == "none") continue;
        const std::string& position = styleVal(n, Prop::Position);
        if (position == "absolute" || position == "fixed") continue;
        const std::string& floated = styleVal(n, Prop::Float);
        if (floated == "left" || floated == "right") continue;
        return false;
    }
    return false;
}

} // namespace

TextBoxTrim textBoxTrimOf(LayoutNode* block, const StrutMetrics& strut, float fontSize, TextMetrics& metrics) {
    TextBoxTrim t;
    // The ancestors `n` of which the block is (so far as was looked) at an edge.
    std::vector<LayoutNode*> chain;
    for (LayoutNode* n = block; n; n = n->parent()) {
        if (!isBlockContainer(styleVal(n, Prop::Display))) break;
        const std::string& trim = styleVal(n, Prop::TextBoxTrim);
        if (!trim.empty() && trim != "none") {
            const auto atEdge = [&](bool first) {
                LayoutNode* inner = nullptr;
                for (LayoutNode* outer : chain) {
                    if (inner && !isAtEdge(inner, outer, first)) return false;
                    inner = outer;
                }
                return !inner || isAtEdge(inner, n, first);
            };
            if (!t.start && trim != "trim-end") t.start = atEdge(true);
            if (!t.end && trim != "trim-start") t.end = atEdge(false);
        }
        // A box out of the flow or atomic in it is the end of it.
        const std::string& position = styleVal(n, Prop::Position);
        const std::string& floated = styleVal(n, Prop::Float);
        if (position == "absolute" || position == "fixed" || floated == "left" || floated == "right" ||
            styleVal(n, Prop::Display) == "inline-block")
            break;
        chain.push_back(n);
    }
    if (!t.start && !t.end) return t;

    const std::string& edge = styleVal(block, Prop::TextBoxEdge);
    const std::string& family = styleVal(block, Prop::FontFamily);
    const std::string& weight = styleVal(block, Prop::FontWeight);
    t.over = edge.starts_with("cap")  ? metrics.capHeight(family, fontSize, weight)
             : edge.starts_with("ex") ? strut.xHeight
                                      : strut.ascent;
    t.under = edge.ends_with("alphabetic") ? 0.0f : strut.descent;
    return t;
}

} // namespace htmlayout::layout
