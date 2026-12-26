#include "layout/block_internal.h"
#include "layout/flex_items.h"
#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/replaced_size.h"
#include "layout/style_cache.h"
#include "layout/table.h"
#include "layout/style_util.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <limits>

namespace htmlayout::layout {

using layout::styleVal;

namespace {

bool isAuto(const std::string& v) { return v.empty() || v == "auto"; }

// What an item's main size properties are resolved with.
struct MainAxis {
    bool isRow = true;
    float width = 0;           // the container's content width
    float available = -1;      // its main size, negative where that follows from the contents
    float fontSize = 16;       // the item's
    float edges = 0, margins = 0;   // the item's padding and border, and margins, along the axis
    float inset = 0;                // what a table has of its collapsed borders beside a content size
};

// A main size property as the size of the item's border box; negative where it
// is the contents' to say: auto, none, `content`, a keyword on a column, and a
// percentage of a height that is not known.
float outerMainSize(LayoutNode* n, const std::string& v, const MainAxis& axis, const Edges& padding,
                    const Edges& border, TextMetrics& metrics) {
    if (isAuto(v) || v == "none" || v == "content") return -1.0f;
    if (isStretchKeyword(v))
        return axis.available >= 0 ? std::max(axis.edges, axis.available - axis.margins) : -1.0f;
    if (isIntrinsicSizingKeyword(v)) {
        if (!axis.isRow) return -1.0f;
        // calc-size() reads the edges off the box, which is not laid out yet.
        const Edges heldPadding = n->box.padding, heldBorder = n->box.border;
        n->box.padding = padding;
        n->box.border = border;
        const float w = intrinsicKeywordWidth(n, v, axis.width - axis.margins - axis.edges, metrics);
        n->box.padding = heldPadding;
        n->box.border = heldBorder;
        return w + axis.edges;
    }
    if (axis.available < 0 && v.find('%') != std::string::npos) return -1.0f;
    const float px = std::max(0.0f, resolveLength(v, std::max(0.0f, axis.available), axis.fontSize));
    return styleVal(n, Prop::BoxSizing) == "border-box" ? std::max(px, axis.edges) : px + axis.edges + axis.inset;
}

// The flex base size of an item with a ratio whose main size is auto (CSS
// Flexbox §9.2 step 3B): its cross size through the ratio where that is
// definite, stretched in a single line included. Replaced media without one
// takes its natural size within the cross limits, and its automatic minimum is
// the same size; any other box is left to its contents.
void sizeByRatio(LayoutNode* container, FlexItem& item, bool isRow, const PreferredRatio& ratio, float mainAvailable,
                 float crossAvailable, float fontSize, bool minMainAuto) {
    LayoutNode* n = item.node;
    const bool media = n->hasIntrinsicRatio();
    const Edges& margin = n->box.margin;
    const float edgesCross = isRow ? item.edgesV : item.edgesH;
    const bool borderBox = styleVal(n, Prop::BoxSizing) == "border-box";
    const auto cross = [&](Prop p) {
        const std::string& v = styleVal(n, p);
        if (isAuto(v) || v == "none" || isIntrinsicSizingKeyword(v)) return -1.0f;
        if (crossAvailable <= 0.0f && v.find('%') != std::string::npos) return -1.0f;
        const float px = resolveLength(v, crossAvailable, fontSize);
        return std::max(0.0f, borderBox ? px - edgesCross : px);
    };
    const float lo = std::max(0.0f, cross(isRow ? Prop::MinHeight : Prop::MinWidth));
    float hi = cross(isRow ? Prop::MaxHeight : Prop::MaxWidth);
    if (hi >= 0) hi = std::max(hi, lo);

    float size = cross(isRow ? Prop::Height : Prop::Width);
    if (size < 0 && crossAvailable > 0) {
        const std::string& wrap = styleVal(container, Prop::FlexWrap);
        if ((wrap.empty() || wrap == "nowrap") && flexItemStretches(n, styleVal(container, Prop::AlignItems), isRow)) {
            const float margins = isRow ? margin.top + margin.bottom : margin.left + margin.right;
            size = std::max(0.0f, crossAvailable - margins - edgesCross);
        }
    }
    if (size < 0) {
        float w = 0, h = 0;
        if (media) {
            naturalSize(n, w, h, isRow ? mainAvailable : crossAvailable);
            size = isRow ? ratio.height(w, item.edgesH, item.edgesV) : w;
        } else if (lo > 0.0f) {
            size = lo;   // no less than its min-height says
        } else {
            return;
        }
    }
    if (hi >= 0) size = std::min(size, hi);
    size = std::max(size, lo);
    item.flexBasis = isRow ? ratio.width(size, item.edgesH, item.edgesV) + item.edgesH
                           : ratio.height(size, item.edgesH, item.edgesV) + item.edgesV;
    if (!minMainAuto || !media) return;
    item.colAutoMinPending = false;
    item.minMain = item.maxMain >= 0 ? std::min(item.flexBasis, item.maxMain) : item.flexBasis;
}

// A column item's outer height at the width the container gives it, as its
// contents make it. Kept on the node for as long as nothing in it changes,
// though not for an item whose contents' height is read off its box besides:
// by then the box has been laid out at the height it was given.
float measureOuterHeight(const FlexItem& item, float containerWidth, TextMetrics& metrics) {
    LayoutNode* n = item.node;
    const bool readsBox = item.contentBasis || (item.colAutoMinPending && item.minCap >= 0);
    if (!readsBox && !n->box.dirty && n->measuredAtW == containerWidth && n->cachedAvailHeight == n->availableHeight &&
        n->cachedOverrideWidth == item.columnWidth)
        return n->measuredOuterMain;
    if (n->lastLayoutPass == currentLayoutPass()) {
        // The box holds the height an earlier visit of this pass gave it.
        n->box.contentRect.width = n->box.contentRect.height = 0.0f;
        n->visitPresetH = std::numeric_limits<float>::quiet_NaN();
    } else {
        // Or the last pass, which is no answer to this question either.
        n->cachedAvailWidth = std::numeric_limits<float>::quiet_NaN();
    }
    // Under a flex-basis the height it sets only holds its automatic minimum:
    // a child that is a share of that height is no higher than its contents.
    const bool asAuto = item.colAutoMinPending && item.minCap > item.flexBasis && item.flexBasis >= 0 && hasPercentHeightChild(n);
    n->overrideContentWidth = item.columnWidth;
    if (asAuto) n->overrideContentHeight = LayoutNode::kHeightAsAuto;
    layoutNode(n, containerWidth, metrics);
    n->overrideContentWidth = -1.0f;
    if (asAuto) n->overrideContentHeight = -1.0f;
    n->measuredAtW = containerWidth;
    n->measuredOuterMain = n->box.fullHeight();
    return n->measuredOuterMain;
}

// The content width of a column item that takes its contents' width (CSS
// Flexbox §9.4 step 7): one with an auto width that is not stretched, or that
// stands in a line whose width is not known yet. Negative for any other, and
// for boxes that find a width of their own.
float fittedColumnWidth(LayoutNode* container, const FlexItem& item, float containerWidth, float fontSize,
                        TextMetrics& metrics) {
    LayoutNode* n = item.node;
    const std::string& wrap = styleVal(container, Prop::FlexWrap);
    const bool oneLine = wrap.empty() || wrap == "nowrap";
    float w = 0, h = 0;
    if (!isAuto(styleVal(n, Prop::Width)) || isTableDisplay(styleVal(n, Prop::Display)) || n->intrinsicSize(w, h, 0.0f) ||
        (oneLine && flexItemStretches(n, styleVal(container, Prop::AlignItems), /*isRow=*/false)))
        return -1.0f;
    const float room = containerWidth - n->box.margin.left - n->box.margin.right - item.edgesH;
    const float fit = std::min(computeMaxContentWidth(n, metrics), std::max(computeMinContentWidth(n, metrics), room));
    return clampFlexCross(n, fit, /*isRow=*/false, containerWidth, item.edgesH, fontSize);
}

int orderOf(const LayoutNode* n) {
    const float raw = resolveLength(styleVal(n, Prop::Order), 0, 16.0f);
    if (!std::isfinite(raw)) return 0;
    return static_cast<int>(std::clamp(raw, static_cast<float>(INT_MIN / 2), static_cast<float>(INT_MAX / 2)));
}

} // namespace

float flexItemContentHeight(const FlexItem& item) {
    const LayoutBox& b = item.node->box;
    float w = 0, h = 0;
    if (b.flowHeight < 0 || item.node->intrinsicSize(w, h, b.contentRect.width)) return b.fullHeight();
    float height = b.flowHeight;
    if (const PreferredRatio ratio = preferredRatio(item.node))
        height = std::max(height, ratio.height(b.contentRect.width, item.edgesH, item.edgesV));
    return height + item.edgesV;
}

float contentHeight(const std::vector<FlexLine>& lines, bool isRow, float gapMain, float gapCross) {
    float height = 0.0f;
    for (const FlexLine& line : lines) {
        float size = isRow || line.items.empty() ? 0.0f : gapMain * static_cast<float>(line.items.size() - 1);
        for (const FlexItem* item : line.items) {
            const Edges& m = item->node->box.margin;
            if (isRow) {
                float outer = item->crossSize;
                if (item->preStretched) outer = std::min(outer, flexItemContentHeight(*item) + m.top + m.bottom);
                size = std::max(size, outer);
                continue;
            }
            float outer = item->hypotheticalMain;
            if (item->colAutoMinPending) {
                float content = flexItemContentHeight(*item);
                if (item->minCap >= 0) content = std::min(content, item->minCap);
                if (item->maxMain >= 0) content = std::min(content, item->maxMain);
                outer = std::max(outer, content);
            }
            size += outer + m.top + m.bottom;
        }
        // Lines are stacked down the page in a row, side by side in a column.
        height = isRow ? height + size : std::max(height, size);
    }
    return isRow && lines.size() > 1 ? height + gapCross * static_cast<float>(lines.size() - 1) : height;
}

bool raiseColumnMinimums(FlexLine& line) {
    bool raised = false;
    for (FlexItem* item : line.items) {
        if (!item->colAutoMinPending) continue;
        float content = flexItemContentHeight(*item);
        if (item->minCap >= 0) content = std::min(content, item->minCap);
        if (item->maxMain >= 0) content = std::min(content, item->maxMain);
        if (content <= item->finalMain + 0.01f) continue;
        item->colAutoMinPending = false;
        item->minMain = std::max(item->minMain, content);
        item->hypotheticalMain = std::max(item->hypotheticalMain, item->minMain);
        raised = true;
    }
    return raised;
}

void measureFlexItems(LayoutNode* node, bool isRow, float fontSize,
                      float containerMain, float mainAvailable,
                      float childAvailableHeight, bool columnAutoHeight,
                      TextMetrics& metrics, std::vector<FlexItem>& items) {
    const LayoutNode* legend = fieldsetLegendOf(node);
    for (auto* child : getLayoutChildren(node)) {
        if (child == legend) continue;
        FlexItem item;
        item.node = child;
        if (child->isTextNode()) {
            float widestWord = 0.0f;
            if (!measureTextItem(node, child, fontSize, metrics, isRow ? &widestWord : nullptr)) continue;
            const std::string& ws = styleVal(node, Prop::WhiteSpace);
            const Rect& r = child->box.contentRect;
            // In a column its lines break at the column's width, and make its height.
            if (!isRow) wrapFlexTextItem(node, child, std::min(r.width, containerMain), r.width, fontSize, metrics);
            item.flexBasis = isRow ? r.width : r.height;
            item.minMain = isRow && (ws == "nowrap" || ws == "pre") ? r.width : widestWord;
            items.push_back(item);
            continue;
        }
        child->viewportHeight = node->viewportHeight;
        child->availableHeight = childAvailableHeight;
        if (styleVal(child, Prop::Display) == "none") {
            clearHiddenBox(child);
            continue;
        }
        const std::string& position = styleVal(child, Prop::Position);
        if (position == "absolute" || position == "fixed") continue;

        float fs = resolveLength(styleVal(child, Prop::FontSize), fontSize, fontSize);
        if (fs <= 0) fs = fontSize;
        item.flexGrow = resolveLength(styleVal(child, Prop::FlexGrow), 0, fs);
        item.flexShrink = resolveLength(styleVal(child, Prop::FlexShrink), 0, fs);
        if (item.flexShrink < 0) item.flexShrink = 1.0f;
        item.order = orderOf(child);

        // Percentages of all four sides are of the container's width.
        setEdgeBasis(child, containerMain);
        const bool table = isTableDisplay(styleVal(child, Prop::Display));
        const TableEdges around = table ? tableEdges(child, containerMain, fs)
                                        : TableEdges{resolveEdges(child, kPaddingProps, containerMain, fs),
                                                     resolveBorders(child, containerMain, fs)};
        const Edges& padding = around.padding;
        const Edges& border = around.border;
        child->box.margin = resolveEdges(child, kMarginProps, containerMain, fs);
        const Edges& margin = child->box.margin;
        item.edgesH = padding.left + padding.right + border.left + border.right;
        item.edgesV = padding.top + padding.bottom + border.top + border.bottom;

        MainAxis axis;
        axis.isRow = isRow;
        axis.width = containerMain;
        axis.available = columnAutoHeight ? -1.0f : mainAvailable;
        axis.fontSize = fs;
        axis.edges = isRow ? item.edgesH : item.edgesV;
        axis.margins = isRow ? margin.left + margin.right : margin.top + margin.bottom;
        if (table) {
            const Edges halves = collapsedInset(child);
            axis.inset = isRow ? halves.left + halves.right : halves.top + halves.bottom;
        }
        const auto sizeOf = [&](const std::string& v) { return outerMainSize(child, v, axis, padding, border, metrics); };

        const std::string& basis = styleVal(child, Prop::FlexBasis);
        const std::string& size = styleVal(child, isRow ? Prop::Width : Prop::Height);
        item.flexBasis = sizeOf(isAuto(basis) ? size : basis);
        item.contentBasis = !isRow && item.flexBasis < 0 && !isAuto(basis) && !isAuto(size);

        const std::string& least = styleVal(child, isRow ? Prop::MinWidth : Prop::MinHeight);
        item.maxMain = sizeOf(styleVal(child, isRow ? Prop::MaxWidth : Prop::MaxHeight));
        const bool minMainAuto = isAuto(least) && !isScrollContainer(child);
        if (minMainAuto) {
            // The automatic minimum (Flexbox §4.5): the contents' size, no
            // more than the size the item sets.
            item.minCap = isIntrinsicSizingKeyword(size) && !isStretchKeyword(size) ? -1.0f : sizeOf(size);
            if (isRow) {
                item.minMain = computeMinContentWidth(child, metrics) + item.edgesH;
                if (item.minCap >= 0) item.minMain = std::min(item.minMain, item.minCap);
                if (item.maxMain >= 0) item.minMain = std::min(item.minMain, item.maxMain);
            } else {
                item.colAutoMinPending = true;
            }
        } else {
            item.minMain = std::max(0.0f, sizeOf(least));
            item.colAutoMinPending = !isRow && isIntrinsicSizingKeyword(least);
        }

        // Whatever is set, a table is no smaller than its cells.
        if (table) {
            item.minCap = -1.0f;
            if (isRow) item.minMain = std::max(item.minMain, computeMinContentWidth(child, metrics) + item.edgesH);
            else item.colAutoMinPending = true;
        }

        if (item.flexBasis < 0 && !item.contentBasis) {
            const PreferredRatio ratio = preferredRatio(child);
            if (ratio && (isRow || child->hasIntrinsicRatio())) {
                const float cross = !isRow ? containerMain
                    : childAvailableHeight > 0 ? childAvailableHeight : node->box.contentRect.height;
                sizeByRatio(node, item, isRow, ratio, mainAvailable, cross, fs, minMainAuto);
                // Its height's limits hold the least its contents make it too.
                if (minMainAuto && !child->hasIntrinsicRatio())
                    item.minMain = item.flexBasis >= 0 && item.maxMain < 0
                        ? std::max(item.minMain, item.flexBasis)
                        : ratioHeldWidth(child, item.minMain - item.edgesH, item.edgesH, item.edgesV, fs) + item.edgesH;
            }
        }
        // Beside a basis of its own, the least a ratio's item is still counts
        // what its cross size makes of it.
        else if (item.flexBasis >= 0 && isRow && minMainAuto && isAuto(size)) {
            if (const PreferredRatio ratio = preferredRatio(child)) {
                FlexItem sized = item;
                sized.flexBasis = -1.0f;
                const float cross = childAvailableHeight > 0 ? childAvailableHeight : node->box.contentRect.height;
                sizeByRatio(node, sized, isRow, ratio, mainAvailable, cross, fs, minMainAuto);
                float least = std::max(item.minMain, sized.flexBasis);
                if (item.maxMain >= 0) least = std::min(least, item.maxMain);
                item.minMain = least;
            }
        }
        if (!isRow) item.columnWidth = fittedColumnWidth(node, item, containerMain, fontSize, metrics);
        items.push_back(item);
    }

    std::stable_sort(items.begin(), items.end(),
        [](const FlexItem& a, const FlexItem& b) { return a.order < b.order; });

    for (auto& item : items) {
        // Settles a pending minimum with the item laid out `measured` high.
        const auto settleMinimum = [&](float measured) {
            if (!item.colAutoMinPending) return;
            float least = item.minCap >= 0 ? std::min(flexItemContentHeight(item), item.minCap) : measured;
            if (item.maxMain >= 0) least = std::min(least, item.maxMain);
            item.minMain = std::max(item.minMain, least);
            item.colAutoMinPending = false;
        };
        if (item.flexBasis >= 0) {
            item.hypotheticalMain = item.flexBasis;
            // A column as high as its contents is as high as their minimums
            // make it; elsewhere the minimum waits until the item is laid out.
            const bool raises = item.colAutoMinPending && (item.minCap < 0 || item.minCap > item.flexBasis);
            if (columnAutoHeight && raises && !item.node->isTextNode()) {
                settleMinimum(measureOuterHeight(item, containerMain, metrics));
            } else if (raises && !item.node->isTextNode() && hasPercentHeightChild(item.node)) {
                // Laid out at its size, a child that is a share of that would
                // count as contents: those are measured with no height given.
                settleMinimum(measureOuterHeight(item, containerMain, metrics));
            }
        } else if (isRow) {
            const float most = computeMaxContentWidth(item.node, metrics);
            float fs = item.node->isTextNode() ? fontSize : resolveLength(styleVal(item.node, Prop::FontSize), fontSize, fontSize);
            if (fs <= 0) fs = fontSize;
            item.hypotheticalMain = ratioHeldWidth(item.node, most, item.edgesH, item.edgesV, fs) + item.edgesH;
        } else {
            const float measured = measureOuterHeight(item, containerMain, metrics);
            item.hypotheticalMain = item.contentBasis ? flexItemContentHeight(item) : measured;
            settleMinimum(measured);
        }
        item.baseMain = item.hypotheticalMain;
        if (item.maxMain >= 0 && item.hypotheticalMain > item.maxMain) item.hypotheticalMain = item.maxMain;
        if (item.hypotheticalMain < item.minMain) item.hypotheticalMain = item.minMain;
    }
}

float wrappedColumnsWidth(LayoutNode* node, float widest, TextMetrics& metrics) {
    const std::string& display = styleVal(node, Prop::Display);
    if (display != "flex" && display != "inline-flex") return -1.0f;
    if (!styleVal(node, Prop::FlexDirection).starts_with("column")) return -1.0f;
    const std::string& wrap = styleVal(node, Prop::FlexWrap);
    if (wrap.empty() || wrap == "nowrap") return -1.0f;

    float fontSize = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
    if (fontSize <= 0) fontSize = 16.0f;
    const Edges p = resolveEdges(node, kPaddingProps, 0.0f, fontSize), b = resolveBorders(node, 0.0f, fontSize);
    const float edges = styleVal(node, Prop::BoxSizing) == "border-box" ? p.top + p.bottom + b.top + b.bottom : 0.0f;
    // A content height that is a length: percentages count as auto here, but
    // for a height's that is known.
    const auto lengthOf = [&](Prop prop) {
        const std::string& v = styleVal(node, prop);
        if (isAuto(v) || v == "none" || v.find('%') != std::string::npos || isIntrinsicSizingKeyword(v)) return -1.0f;
        return std::max(0.0f, resolveLength(v, 0.0f, fontSize) - edges);
    };
    const float shared = percentContentHeight(node);
    const float height = shared >= 0 ? shared : lengthOf(Prop::Height), most = lengthOf(Prop::MaxHeight);
    float room = height < 0 ? most : most < 0 ? height : std::min(height, most);
    if (room < 0) return -1.0f;
    room = std::max(room, lengthOf(Prop::MinHeight));

    std::vector<FlexItem> items;
    measureFlexItems(node, /*isRow=*/false, fontSize, widest, height < 0 ? widest : room, height < 0 ? 0.0f : room,
                     /*columnAutoHeight=*/height < 0, metrics, items);
    const float rowGap = resolveLength(styleVal(node, Prop::RowGap), height < 0 ? 0.0f : room, fontSize);
    const std::vector<FlexLine> lines =
        breakFlexLines(items, room, rowGap, /*isRow=*/false, wrap.find("balance") != std::string::npos);
    float width = lines.empty() ? 0.0f
        : resolveLength(styleVal(node, Prop::ColumnGap), 0.0f, fontSize) * static_cast<float>(lines.size() - 1);
    for (const FlexLine& line : lines) {
        float across = 0.0f;
        for (const FlexItem* item : line.items)
            across = std::max(across, item->node->isTextNode()
                                          ? item->node->box.contentRect.width
                                          : widthContribution(item->node, fontSize, /*maxContent=*/true, metrics));
        width += across;
    }
    // The items stand as they were measured: whatever holds them is laid out
    // again, though it be asked for the width it had.
    for (LayoutNode* n = node; n; n = n->parent()) n->cachedAvailWidth = std::numeric_limits<float>::quiet_NaN();
    return width;
}

} // namespace htmlayout::layout
