#include "layout/grid.h"
#include "layout/block_internal.h"
#include "layout/flex_items.h"
#include "layout/formatting_context.h"
#include "layout/grid_plan.h"
#include "layout/replaced_size.h"
#include "layout/style_cache.h"
#include "layout/table.h"
#include "layout/style_util.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace htmlayout::layout {

using layout::styleVal;

namespace {

bool isAuto(const std::string& v) { return v.empty() || v == "auto"; }

// An item's content size `v` kept within its min and max property, which name
// the border box under border-box sizing; percentages are of its grid area.
float clampToMinMax(const LayoutNode* n, float v, Prop minP, Prop maxP, float area, float edges, float parentFontSize) {
    float fs = resolveLength(styleVal(n, Prop::FontSize), parentFontSize, parentFontSize);
    if (fs <= 0) fs = parentFontSize;
    const bool borderBox = styleVal(n, Prop::BoxSizing) == "border-box";
    auto limit = [&](Prop p) {
        const std::string& s = styleVal(n, p);
        if (isIntrinsicSizingKeyword(s)) return -1.0f;
        const float r = resolveDim(s, area, fs);
        return borderBox && r >= 0 ? std::max(0.0f, r - edges) : r;
    };
    const float hi = limit(maxP), lo = limit(minP);
    if (hi >= 0 && v > hi) v = hi;
    if (lo >= 0 && v < lo) v = lo;
    return v;
}

bool scrollsVertically(const LayoutNode* n) {
    const auto scrolls = [](const std::string& v) { return v == "auto" || v == "scroll" || v == "hidden"; };
    return scrolls(styleVal(n, Prop::OverflowY)) || scrolls(styleVal(n, Prop::Overflow));
}

bool hasPercentHeight(const LayoutNode* n) {
    for (Prop p : {Prop::Height, Prop::MinHeight, Prop::MaxHeight})
        if (const std::string& v = styleVal(n, p); v.find('%') != std::string::npos || isStretchKeyword(v)) return true;
    return false;
}

float edgesH(const LayoutBox& b) { return b.padding.left + b.padding.right + b.border.left + b.border.right; }
float edgesV(const LayoutBox& b) { return b.padding.top + b.padding.bottom + b.border.top + b.border.bottom; }

// The content width of an auto-width item that is not stretched across its
// area: its contents', no more than the area leaves (Grid §6.2, fit-content).
float fitItemWidth(LayoutNode* n, float areaW, float parentFontSize, TextMetrics& metrics) {
    float fs = resolveLength(styleVal(n, Prop::FontSize), parentFontSize, parentFontSize);
    if (fs <= 0) fs = parentFontSize;
    const Edges m = resolveEdges(n, kMarginProps, areaW, fs), p = resolveEdges(n, kPaddingProps, areaW, fs);
    const Edges b = resolveBorders(n, areaW, fs);
    const float edges = p.left + p.right + b.left + b.right;
    const float avail = std::max(0.0f, areaW - m.left - m.right - edges);
    const float fit = std::min(computeMaxContentWidth(n, metrics), std::max(computeMinContentWidth(n, metrics), avail));
    return clampToMinMax(n, fit, Prop::MinWidth, Prop::MaxWidth, areaW, edges, parentFontSize);
}

// Only normal and stretch grow auto tracks; any other content alignment leaves
// them at their size and places the group of tracks instead.
bool stretchesTracks(const std::string& v) { return v.empty() || v == "normal" || v == "stretch"; }

// Where each track starts (CSS Box Alignment §5): the content alignment gives
// the group its start and what it adds to each gutter, the space-* values
// falling back to start where the tracks overflow. A collapsed track sits
// where the one before it ends, with no gutter.
std::vector<float> placeTracks(const std::string& value, const std::vector<float>& sizes,
                               const std::vector<uint8_t>& collapsed, float available, float gap, bool rtl) {
    const auto shut = [&](size_t i) { return i < collapsed.size() && collapsed[i]; };
    size_t open = 0;
    for (size_t i = 0; i < sizes.size(); ++i) open += !shut(i);
    float at = 0;
    if (open > 0 && available >= 0) {
        float free = available - gap * static_cast<float>(open - 1);
        for (float s : sizes) free -= s;
        const Alignment align = parseAlignment(value);
        const float n = static_cast<float>(open);
        if (align.at == "space-between") {
            if (free > 0 && open > 1) gap += free / (n - 1);
        } else if (align.at == "space-around") {
            if (free > 0) at = free / n * 0.5f, gap += free / n;
        } else if (align.at == "space-evenly") {
            if (free > 0) at = free / (n + 1), gap += free / (n + 1);
        } else {
            at = alignedOffset(align, free, rtl);
        }
    }
    std::vector<float> starts;
    starts.reserve(sizes.size());
    bool first = true;
    for (size_t i = 0; i < sizes.size(); ++i) {
        if (!shut(i) && !first) at += gap;
        first = first && shut(i);
        starts.push_back(at);
        at += sizes[i];
    }
    return starts;
}

struct Span { float from = 0, size = 0; };
Span spanOf(const AxisPlace& p, const GridUsedAxis& axis) {
    if (axis.sizes.empty()) return {};
    const size_t first = std::min(static_cast<size_t>(p.start), axis.sizes.size() - 1);
    const size_t last = std::min(static_cast<size_t>(p.start + p.span - 1), axis.sizes.size() - 1);
    return {axis.starts[first], axis.starts[last] + axis.sizes[last] - axis.starts[first]};
}

class GridLayout {
public:
    GridLayout(LayoutNode* node, TextMetrics& metrics) : node_(node), metrics_(metrics) {
        fontSize_ = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
        if (fontSize_ <= 0) fontSize_ = 16.0f;
        borderBox_ = styleVal(node, Prop::BoxSizing) == "border-box";
    }

    void run(float availableWidth) {
        LayoutBox& box = node_->box;
        const float edgesOf = edgeBasis(node_, availableWidth);
        box.margin = resolveEdges(node_, kMarginProps, edgesOf, fontSize_);
        box.padding = resolveEdges(node_, kPaddingProps, edgesOf, fontSize_);
        box.border = resolveBorders(node_, availableWidth, fontSize_);
        resolveWidth(availableWidth);
        box.contentRect.width = width_;
        shareInlineMargins(node_, availableWidth);
        resolveHeights();

        GridRoom room;
        room.width = width_;
        room.height = height_;
        room.columnGap = std::max(0.0f, resolveLength(styleVal(node_, Prop::ColumnGap), width_, fontSize_));
        room.rowGap = rowGap(height_);
        room.columns = {width_, -1};
        room.rows = {height_ >= 0 ? height_ : maxHeight_, minHeight_};
        plan_ = planGrid(node_, fontSize_, room, metrics_);
        for (LayoutNode* n : plan_.hidden) clearHiddenBox(n);

        sizeColumns(room.columnGap);
        for (GridItem& item : plan_.items) layoutAtColumn(item);
        shimBaselines();
        sizeRows(room.rowGap);
        if (widthsFromRows()) {
            sizeColumns(room.columnGap);
            for (GridItem& item : plan_.items) layoutAtColumn(item);
            shimBaselines();
            sizeRows(room.rowGap);
        }
        for (GridItem& item : plan_.items) place(item);
        finish();
    }

private:
    float contentH(float v) const { return borderBox_ && v >= 0 ? std::max(0.0f, v - edgesV(node_->box)) : v; }

    void resolveWidth(float availableWidth) {
        const LayoutBox& box = node_->box;
        const float edges = edgesH(box), margins = box.margin.left + box.margin.right;
        const auto toContent = [&](float v) { return borderBox_ && v >= 0 ? std::max(0.0f, v - edges) : v; };
        const std::string& value = styleVal(node_, Prop::Width);
        const float room = availableWidth - margins - edges;
        if (isIntrinsicSizingKeyword(value)) {
            width_ = intrinsicKeywordWidth(node_, value, room, metrics_);
        } else if (const float set = resolveDim(value, availableWidth, fontSize_); set >= 0) {
            width_ = toContent(set);
        } else if (const float byRatio = ratioAutoWidth(node_, edges, edgesV(box), fontSize_, metrics_); byRatio >= 0) {
            width_ = byRatio;   // from the height
        } else {
            width_ = std::max(0.0f, room);
            // An auto-width inline-grid is an atomic inline and shrinks to fit; so does a float.
            const std::string& flt = styleVal(node_, Prop::Float);
            if ((styleVal(node_, Prop::Display) == "inline-grid" || flt == "left" || flt == "right") &&
                node_->overrideContentWidth < 0.0f)
                width_ = std::min(computeMaxContentWidth(node_, metrics_),
                                  std::max(computeMinContentWidth(node_, metrics_), width_));
        }
        width_ = holdWidth(node_, width_, availableWidth, fontSize_, metrics_);
        // A parent flex algorithm resolved this box's used width already; a
        // percentage `width` must not be taken again against that result.
        if (node_->overrideContentWidth >= 0.0f) width_ = node_->overrideContentWidth;
    }

    // A percentage against a containing block of no definite height is `auto`
    // or `none`, not 0 (CSS Sizing §5.2).
    float heightOf(Prop p) const {
        return contentH(resolveHeight(node_, styleVal(node_, p), fontSize_));
    }

    void resolveHeights() {
        setHeight_ = node_->overrideContentHeight >= 0 ? node_->overrideContentHeight : heightOf(Prop::Height);
        minHeight_ = heightOf(Prop::MinHeight);
        maxHeight_ = heightOf(Prop::MaxHeight);
        height_ = setHeight_;
        if (height_ >= 0) height_ = clampHeight(height_);
        else if (node_->box.contentRect.height > 0) height_ = node_->box.contentRect.height;   // a parent's preset
        else if (const PreferredRatio ratio = preferredRatio(node_)) {
            height_ = clampHeight(ratio.height(width_, edgesH(node_->box), edgesV(node_->box)));
            fromRatio_ = true;
        }
    }

    float clampHeight(float h) const {
        if (maxHeight_ >= 0) h = std::min(h, maxHeight_);
        return minHeight_ >= 0 ? std::max(h, minHeight_) : h;
    }

    float rowGap(float height) const {
        const std::string& v = styleVal(node_, Prop::RowGap);
        if (height < 0 && v.find('%') != std::string::npos) return 0.0f;
        return std::max(0.0f, resolveLength(v, std::max(0.0f, height), fontSize_));
    }

    void sizeColumns(float gap) {
        const std::string& justify = styleVal(node_, Prop::JustifyContent);
        TrackAxis axis;
        axis.tracks = &plan_.columns;
        axis.collapsed = &plan_.emptyColumns;
        axis.gap = gap;
        axis.available = width_;
        axis.stretch = stretchesTracks(justify);
        GridUsedAxis& used = plan_.used.columns;
        used.sizes = sizeTracks(axis, columnItems(plan_, fontSize_, metrics_));
        used.starts = placeTracks(justify, used.sizes, plan_.emptyColumns, width_, gap, plan_.used.rtl);
    }

    void stretchAcross(LayoutNode* n, float areaW) const {
        const float edges = edgesH(n->box);
        const float w = clampToMinMax(n, areaW - edges - n->box.margin.left - n->box.margin.right,
                                      Prop::MinWidth, Prop::MaxWidth, areaW, edges, fontSize_);
        // (A table is no narrower than its columns.)
        if (isTableDisplay(styleVal(n, Prop::Display))) n->box.contentRect.width = std::max(w, n->box.contentRect.width);
        else if (w > 0) n->box.contentRect.width = w;
    }

    // Lays an item out at its columns' width; the rows take their heights from this.
    void layoutAtColumn(GridItem& item) {
        const float areaW = spanOf(item.place.col, plan_.used.columns).size;
        LayoutNode* n = item.node;
        if (item.text) {
            wrapFlexTextItem(node_, n, std::min(item.textW, areaW), item.textW, fontSize_, metrics_);
            return;
        }
        const std::string& h = styleVal(n, Prop::Height);
        const bool autoW = isAuto(styleVal(n, Prop::Width));
        const bool stretchesH = isAuto(h) && item.align.at == "stretch";
        // An auto width that is not stretched fits the contents. (Replaced
        // boxes and tables have a width of their own already.) The override
        // stays up until the items are placed: every layout of the item in
        // this pass is told the same.
        const std::string& d = styleVal(n, Prop::Display);
        float ownW = 0.0f, ownH = 0.0f;
        if (autoW && item.justify.at != "stretch" && !isTableDisplay(d) &&
            !n->intrinsicSize(ownW, ownH, areaW))
            n->overrideContentWidth = item.rowWidth >= 0 ? item.rowWidth : fitItemWidth(n, areaW, fontSize_, metrics_);
        if (autoW && item.justify.at == "stretch" && isTableDisplay(d)) {
            const TableEdges edges = tableEdges(n, areaW, fontSize_);
            const Edges margin = resolveEdges(n, kMarginProps, areaW, fontSize_);
            const float beside = edges.padding.left + edges.padding.right + edges.border.left + edges.border.right;
            // (Its limits are of what is within its collapsed borders.)
            const Edges halves = styleVal(n, Prop::BoxSizing) == "border-box" ? Edges{} : collapsedInset(n);
            const float inset = halves.left + halves.right;
            const float room = areaW - beside - margin.left - margin.right - inset;
            n->overrideContentWidth = inset + std::max(0.0f, clampToMinMax(n, room, Prop::MinWidth, Prop::MaxWidth,
                                                                           areaW, beside, fontSize_));
        }
        if (!stretchesH || n->box.dirty || !(n->cachedAvailWidth == areaW)) n->availableHeight = 0.0f;

        const bool visited = n->lastLayoutPass == currentLayoutPass();
        if (beginLayoutNode(n, areaW)) {
            if (!visited) {
                item.fresh = true;
                layoutNode(n, areaW, metrics_);
            } else if (!(n->cachedAvailWidth == areaW) || !(n->cachedOverrideWidth == n->overrideContentWidth) ||
                       !(n->cachedAvailHeight == n->availableHeight)) {
                n->box.contentRect.width = 0.0f;
                n->box.contentRect.height = 0.0f;
                item.fresh = true;
                layoutNode(n, areaW, metrics_);
            }
        }

        // (Not as an earlier visit shared the room out.)
        if (isAuto(styleVal(n, Prop::MarginTop))) n->box.margin.top = 0.0f;
        if (isAuto(styleVal(n, Prop::MarginBottom))) n->box.margin.bottom = 0.0f;

        // Its natural size is what this visit laid out. One laid out by an
        // earlier visit of the same pass holds the size it was stretched to
        // then, and its natural size is the one kept from there.
        if (item.fresh || std::isnan(n->gridNaturalContentW)) n->gridNaturalContentW = n->box.contentRect.width;
        if (autoW) {
            if (item.justify.at == "stretch") stretchAcross(n, areaW);
            else if (!item.fresh) n->box.contentRect.width = n->gridNaturalContentW;
        }
        if (item.fresh || std::isnan(n->gridNaturalOuterH)) {
            n->gridNaturalOuterH = n->box.fullHeight() + n->box.margin.top + n->box.margin.bottom;
            n->gridNaturalContentH = n->box.contentRect.height;
        } else if (!stretchesH && isAuto(h) && !std::isnan(n->gridNaturalContentH)) {
            n->box.contentRect.height = n->gridNaturalContentH;
        }
    }

    // Baseline-aligned items that start in one row hang from the lowest of
    // their baselines (CSS Grid §10.6).
    void shimBaselines() {
        std::map<int, float> lowest;
        for (const GridItem& item : plan_.items) {
            if (!item.baseline()) continue;
            float& low = lowest.try_emplace(item.place.row.start, 0.0f).first->second;
            low = std::max(low, flexItemBaseline(node_, item.node, fontSize_, metrics_));
        }
        for (GridItem& item : plan_.items)
            if (item.baseline())
                item.shim = lowest[item.place.row.start] - flexItemBaseline(node_, item.node, fontSize_, metrics_);
    }

    std::vector<TrackItem> rowItems() const {
        std::vector<TrackItem> out;
        out.reserve(plan_.items.size());
        for (const GridItem& item : plan_.items) {
            TrackItem t;
            t.start = item.place.row.start;
            t.span = item.place.row.span;
            const LayoutBox& b = item.node->box;
            const float outer = item.text ? b.contentRect.height : item.node->gridNaturalOuterH;
            t.minContent = t.maxContent = t.minimum = outer + item.shim;
            const std::string& minH = styleVal(item.node, Prop::MinHeight);
            if (item.text) {
                t.automaticMinimum = true;
            } else {
                const float margins = b.margin.top + b.margin.bottom;
                t.edges = std::max(0.0f, margins + edgesV(b));
                if (const std::string& own = styleVal(item.node, Prop::Height);
                    isAuto(own) || own.find('%') != std::string::npos) {
                    // The least it can be (Grid §6.6): its min-height, and
                    // nothing for one that scrolls and sets none.
                    const bool sets = !isAuto(minH) && minH.find('%') == std::string::npos && !isIntrinsicSizingKeyword(minH);
                    if (sets || scrollsVertically(item.node)) {
                        const float v = sets ? std::max(0.0f, resolveLength(minH, 0, fontSize_)) : 0.0f;
                        const bool inner = styleVal(item.node, Prop::BoxSizing) == "border-box";
                        t.minimum = std::min(outer, margins + (inner ? std::max(v, edgesV(b)) : v + edgesV(b))) + item.shim;
                    } else {
                        t.automaticMinimum = true;
                    }
                }
                if (isCompressible(item.node, Prop::Height, Prop::MaxHeight)) {
                    t.automaticMinimum = false;
                    t.minimum = std::min(outer, t.edges) + item.shim;
                }
            }
            out.push_back(t);
        }
        return out;
    }

    void sizeRows(float gap) {
        const std::string& align = styleVal(node_, Prop::AlignContent);
        const std::vector<TrackItem> items = rowItems();
        TrackAxis axis;
        axis.tracks = &plan_.rows;
        axis.collapsed = &plan_.emptyRows;
        axis.gap = gap;
        axis.available = height_;
        axis.minSize = minHeight_;
        axis.maxSize = maxHeight_;
        axis.stretch = stretchesTracks(align);
        GridUsedAxis& used = plan_.used.rows;
        used.sizes = sizeTracks(axis, items);
        naturalH_ = gutterTotal(used.sizes.size(), plan_.emptyRows, gap);
        for (float s : used.sizes) naturalH_ += s;
        finalH_ = setHeight_ >= 0 ? height_ : clampHeight(naturalH_);
        // One the ratio gives is no less than the tracks, unless min-height or
        // overflow says so.
        if (fromRatio_) finalH_ = hasAutomaticMinimum(node_, Prop::MinHeight) ? std::max(height_, finalH_) : height_;

        // Percentages of a height the contents gave are taken of it once it is
        // known; the container keeps that height (CSS Grid §7.2.1).
        if (height_ < 0 && (plan_.percentRows || styleVal(node_, Prop::RowGap).find('%') != std::string::npos)) {
            GridRoom room;
            room.width = width_;
            room.height = finalH_;
            room.columnGap = std::max(0.0f, resolveLength(styleVal(node_, Prop::ColumnGap), width_, fontSize_));
            room.rowGap = gap = rowGap(finalH_);
            room.columns = {width_, -1};
            room.rows = {maxHeight_, minHeight_};
            GridPlan again = planGrid(node_, fontSize_, room, metrics_);
            if (again.rows.size() == plan_.rows.size()) plan_.rows = std::move(again.rows);
            axis.gap = gap;
            axis.available = finalH_;
            used.sizes = sizeTracks(axis, items);
        }
        const float room = height_ >= 0 ? height_ : finalH_;
        used.starts = placeTracks(align, used.sizes, plan_.emptyRows, room, gap, false);
    }

    // An item with a ratio and neither size, stretched down its rows and not
    // across its columns, has its width from its height (Grid §6.2). Whether
    // there are any whose width that changes: the columns are sized again.
    bool widthsFromRows() {
        bool any = false;
        for (GridItem& item : plan_.items) {
            LayoutNode* n = item.node;
            if (item.text || item.justify.at == "stretch" || item.align.at != "stretch" || n->hasIntrinsicRatio() ||
                !isAuto(styleVal(n, Prop::Width)) || !isAuto(styleVal(n, Prop::Height)))
                continue;
            const PreferredRatio ratio = preferredRatio(n);
            if (!ratio) continue;
            const LayoutBox& b = n->box;
            const float areaW = spanOf(item.place.col, plan_.used.columns).size;
            const float w = ratio.width(stretchedHeight(n, spanOf(item.place.row, plan_.used.rows).size), edgesH(b), edgesV(b));
            item.rowWidth = clampToMinMax(n, w, Prop::MinWidth, Prop::MaxWidth, areaW, edgesH(b), fontSize_);
            // Held to another width, it is as high as that makes it.
            if (std::abs(item.rowWidth - w) > 0.01f) item.align.at = "start";
            any |= std::abs(item.rowWidth - b.contentRect.width) > 0.01f;
        }
        return any;
    }

    float stretchedHeight(const LayoutNode* n, float areaH) const {
        const float edges = edgesV(n->box);
        return std::max(0.0f, clampToMinMax(n, areaH - n->box.margin.top - n->box.margin.bottom - edges,
                                            Prop::MinHeight, Prop::MaxHeight, areaH, edges, fontSize_));
    }

    void stretchDown(GridItem& item, float areaW, float areaH) {
        LayoutNode* n = item.node;
        const float edges = edgesV(n->box);
        const float h = clampToMinMax(n, areaH - n->box.margin.top - n->box.margin.bottom - edges,
                                      Prop::MinHeight, Prop::MaxHeight, areaH, edges, fontSize_);
        float natural = n->gridNaturalContentH;
        if (std::isnan(natural)) natural = n->box.contentRect.height;
        // A stretched height is definite (Grid §6.2), shorter than the content
        // too: a pane inside scrolls because its height is this.
        const bool resized = std::abs(h - natural) > 0.01f || (h > 0.0f && hasPercentHeightChild(n));
        const float available = resized ? h + edges : 0.0f;
        const bool changed = !(n->cachedAvailHeight == available);
        if (resized || changed) {
            n->availableHeight = available;
            // (A height of 0 in the box would say it has none.)
            n->overrideContentHeight = resized && h <= 0.0f ? 0.0f : -1.0f;
            if (beginLayoutNode(n, areaW)) {
                // Back at its natural height it must enter with 0
                // (indefinite), just like fresh layout.
                n->box.contentRect.height = resized ? h : 0.0f;
                layoutNode(n, areaW, metrics_);
                if (resized) placeBlockContentAt(n, h);
            }
            if (isAuto(styleVal(n, Prop::Width)) && item.justify.at == "stretch") stretchAcross(n, areaW);
            if (n->box.contentRect.width < 0) n->box.contentRect.width = 0;
            n->overrideContentHeight = -1.0f;
        }
        if (h > 0.0f) n->box.contentRect.height = h;
        else if (!changed && n->lastLayoutPass != currentLayoutPass()) n->box.contentRect.height = natural;
    }

    // Auto margins take the free space of the area (Grid §10.2).
    static void shareMargins(const LayoutNode* n, Prop first, Prop last, float& before, float& after,
                             float area, float size) {
        const bool lo = styleVal(n, first) == "auto", hi = styleVal(n, last) == "auto";
        if (!lo && !hi) return;
        if (lo) before = 0.0f;
        if (hi) after = 0.0f;
        const float free = std::max(0.0f, area - size - before - after) / (lo && hi ? 2.0f : 1.0f);
        if (lo) before = free;
        if (hi) after = free;
    }

    void place(GridItem& item) {
        const Span across = spanOf(item.place.col, plan_.used.columns);
        const Span down = spanOf(item.place.row, plan_.used.rows);
        LayoutNode* n = item.node;
        LayoutBox& b = n->box;
        if (!item.text) {
            if (isAuto(styleVal(n, Prop::Height)) && item.align.at == "stretch") {
                stretchDown(item, across.size, down.size);
            } else if (down.size > 0.0f && hasPercentHeight(n) && !(n->cachedAvailHeight == down.size)) {
                // The rows are known now, and with them what its percentages are of.
                n->availableHeight = down.size;
                if (beginLayoutNode(n, across.size)) {
                    b.contentRect.width = 0.0f;
                    b.contentRect.height = 0.0f;
                    layoutNode(n, across.size, metrics_);
                }
                if (isAuto(styleVal(n, Prop::Width)) && item.justify.at == "stretch") stretchAcross(n, across.size);
            }
            shareMargins(n, Prop::MarginLeft, Prop::MarginRight, b.margin.left, b.margin.right, across.size, b.fullWidth());
            shareMargins(n, Prop::MarginTop, Prop::MarginBottom, b.margin.top, b.margin.bottom, down.size, b.fullHeight());
        }
        const float outerW = b.fullWidth() + b.margin.left + b.margin.right;
        const float outerH = b.fullHeight() + b.margin.top + b.margin.bottom;
        const bool rtl = plan_.used.rtl;
        float x = across.from + alignedOffset(item.justify, across.size - outerW, rtl);
        if (rtl) x = width_ - x - outerW;
        const float y = down.from + (item.baseline() ? item.shim : alignedOffset(item.align, down.size - outerH, false));
        b.contentRect.x = x + b.margin.left + b.padding.left + b.border.left;
        b.contentRect.y = y + b.margin.top + b.padding.top + b.border.top;
        if (item.text) {
            offsetFlexTextRuns(node_, n);
            return;
        }
        n->overrideContentWidth = -1.0f;
        if (styleVal(n, Prop::Position) == "relative") shiftRelative(item);
    }

    // position: relative's offsets (not sticky's: block.cpp). Its containing
    // block is its grid area, whose size is known.
    RelativeShift shiftOf(const GridItem& item) const {
        return relativeShift(item.node, spanOf(item.place.col, plan_.used.columns).size,
                             spanOf(item.place.row, plan_.used.rows).size, fontSize_);
    }
    void shiftRelative(const GridItem& item) const {
        LayoutNode* n = item.node;
        const RelativeShift d = shiftOf(item);
        n->box.contentRect.x += d.x;
        n->box.contentRect.y += d.y;
    }

    // The container's own box, its baseline, and what the absolute pass and
    // getComputedStyle read of the tracks.
    void finish() {
        LayoutBox& box = node_->box;
        box.contentRect.width = width_;
        box.contentRect.height = finalH_;
        if (isCalcSize(styleVal(node_, Prop::Height))) {
            box.contentRect.height = naturalH_;
            applyCalcSizeHeight(node_, fontSize_);
        }
        applyCalcSizeLimits(node_, naturalH_, fontSize_);
        box.flowHeight = naturalH_;
        box.flowExtent = std::max(naturalH_, box.contentRect.height);

        // The first row's baseline-aligned item, else its first (Grid §10.6).
        const GridItem* first = nullptr;
        const auto before = [](const GridItem& a, const GridItem& b) {
            if (a.place.row.start != b.place.row.start) return a.place.row.start < b.place.row.start;
            if (a.baseline() != b.baseline()) return a.baseline();
            return a.place.col.start < b.place.col.start;
        };
        for (const GridItem& item : plan_.items)
            if (!first || before(item, *first)) first = &item;
        box.baselineOffset = box.firstBaselineOffset = kNoBaseline;
        if (first) {
            const LayoutBox& f = first->node->box;
            // (Where it stands in the grid, whatever position: relative moved it by.)
            const bool relative = !first->text && styleVal(first->node, Prop::Position) == "relative";
            const float moved = relative ? shiftOf(*first).y : 0.0f;
            box.baselineOffset = box.firstBaselineOffset =
                f.contentRect.y - moved - f.padding.top - f.border.top - f.margin.top +
                flexItemBaseline(node_, first->node, fontSize_, metrics_);
        }
        // An absolutely positioned child stands as the only item of the
        // container's content box would (Grid §9.2); staticInContainer aligns it.
        for (LayoutNode* n : plan_.outOfFlow) {
            n->staticPosX = n->staticPosY = 0.0f;
            n->staticPosPass = currentLayoutPass();
        }
        box.grid = std::make_shared<const GridUsed>(std::move(plan_.used));
    }

    LayoutNode* node_;
    TextMetrics& metrics_;
    GridPlan plan_;
    float fontSize_ = 16;
    bool borderBox_ = false;
    float width_ = 0;
    float height_ = -1;           // definite before the rows are sized, or negative
    float setHeight_ = -1, minHeight_ = -1, maxHeight_ = -1;   // the properties', as content sizes
    bool fromRatio_ = false;      // height_ follows from the width
    float naturalH_ = 0, finalH_ = 0;
};

} // namespace

void layoutGrid(LayoutNode* node, float availableWidth, TextMetrics& metrics) {
    if (node) GridLayout(node, metrics).run(availableWidth);
}

} // namespace htmlayout::layout
