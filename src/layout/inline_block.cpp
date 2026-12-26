// What stands in a line as one box: an inline-block, which is a block formatting
// context laid out by the block engine, and an element with a size of its own.

#include "layout/inline.h"
#include "layout/block.h"
#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/long_flow.h"
#include "layout/replaced_size.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"
#include <algorithm>
#include <string>

namespace htmlayout::layout {

using layout::styleVal;

bool tryLayoutInlineBlockOrReplaced(LayoutNode* node, float availableWidth,
                                    float fontSize, TextMetrics& metrics) {
    const std::string& display = styleVal(node, Prop::Display);
    if (float w = 0, h = 0; display == "inline-block" && !node->intrinsicSize(w, h, availableWidth)) {
        layoutBlock(node, availableWidth, metrics);
        return true;
    }
    dropFlowMemo(node);

    // Fresh layout pass: forget any baseline recorded by a previous layout.
    node->box.baselineOffset = kNoBaseline;
    node->box.firstBaselineOffset = kNoBaseline;
    node->box.inlineExtentAbove = -1.0f;
    node->box.inlineExtentBelow = -1.0f;

    const float edgesOf = edgeBasis(node, availableWidth);
    node->box.margin = resolveEdges(node, kMarginProps, edgesOf, fontSize);
    node->box.padding = resolveEdges(node, kPaddingProps, edgesOf, fontSize);
    node->box.border = resolveBorders(node, availableWidth, fontSize);
    const float edgesH = node->box.padding.left + node->box.padding.right +
                         node->box.border.left + node->box.border.right;
    const float edgesV = node->box.padding.top + node->box.padding.bottom +
                         node->box.border.top + node->box.border.bottom;

    float ownW = 0, ownH = 0;
    if (!naturalSize(node, ownW, ownH, availableWidth - edgesH)) return false;

    if (ReplacedSize media; replacedSize(node, availableWidth, fontSize, media)) {
        node->box.contentRect.width = media.width;
        node->box.contentRect.height = media.height;
        return true;
    }

    const bool borderBox = styleVal(node, Prop::BoxSizing) == "border-box";
    float width = ownW;
    const std::string& widthVal = styleVal(node, Prop::Width);
    if (widthVal != "auto" && !widthVal.empty() && !isIntrinsicSizingKeyword(widthVal)) {
        width = resolveLength(widthVal, availableWidth, fontSize);
        if (borderBox) width = std::max(0.0f, width - edgesH);
    }
    // min-width / max-width (CSS2 §10.4) hold for these as for any other: a
    // <select> as wide as its longest option, or an <input style="width:400px">,
    // in a column with `max-width: 100%` on it stays inside the column.
    // What a sizing keyword has room for: the margins count too.
    const float keywordRoom = availableWidth - node->box.margin.left - node->box.margin.right - edgesH;
    const auto limit = [&](const std::string& v) {
        if (isIntrinsicSizingKeyword(v)) return intrinsicKeywordWidth(node, v, keywordRoom, metrics);
        return resolveLength(v, availableWidth, fontSize) - (borderBox ? edgesH : 0.0f);
    };
    const std::string& maxV = styleVal(node, Prop::MaxWidth);
    if (!maxV.empty() && maxV != "none" && maxV != "auto") width = std::min(width, limit(maxV));
    const std::string& minV = styleVal(node, Prop::MinWidth);
    if (!minV.empty() && minV != "auto" && minV != "none") width = std::max(width, limit(minV));
    node->box.contentRect.width = std::max(width, 0.0f);

    // A percentage height resolves against the containing block's definite
    // height (node->availableHeight); where there is none it is auto (CSS2
    // §10.5), which resolveHeight() says by a negative one.
    float height = resolveHeight(node, styleVal(node, Prop::Height), fontSize);
    if (height < 0.0f) height = ownH;
    else if (borderBox) height = std::max(0.0f, height - edgesV);
    node->box.contentRect.height = clampContentHeight(node, height, fontSize);
    return true;
}

} // namespace htmlayout::layout
