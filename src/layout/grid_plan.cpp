#include "layout/grid_plan.h"
#include "layout/block_internal.h"
#include "layout/flex_items.h"
#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/grid.h"
#include "layout/replaced_size.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"
#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace htmlayout::layout {

namespace {

bool isAuto(const std::string& v) { return v.empty() || v == "auto"; }
bool hasPercent(const std::string& v) { return v.find('%') != std::string::npos; }

// A self-alignment: the item's own, else what the container gives its items.
// `normal` stretches, but leaves replaced media at its own size (Grid §6.2).
Alignment selfAlignment(const std::string& self, const std::string& all, bool media) {
    const std::string& v = !isAuto(self) ? self : all;
    if (v.empty() || v == "normal" || v == "auto" || v == "legacy") return {media ? "start" : "stretch", false};
    return parseAlignment(v);
}

bool scrollsInline(const LayoutNode* n) {
    const auto scrolls = [](const std::string& v) { return v == "auto" || v == "scroll" || v == "hidden"; };
    return scrolls(styleVal(n, Prop::OverflowX)) || scrolls(styleVal(n, Prop::Overflow));
}

// The auto-placed tracks past the template take grid-auto-*'s sizes in turn,
// and those before it the same list from its end.
void addImplicit(std::vector<TrackSize>& tracks, const std::vector<TrackSize>& sizes, int before, int total) {
    const int n = static_cast<int>(sizes.size());
    std::vector<TrackSize> front;
    for (int i = 0; i < before; ++i) front.push_back(sizes[static_cast<size_t>((n - (before - i) % n) % n)]);
    tracks.insert(tracks.begin(), front.begin(), front.end());
    for (int i = 0; static_cast<int>(tracks.size()) < total; ++i) tracks.push_back(sizes[static_cast<size_t>(i % n)]);
}

}  // namespace

Alignment parseAlignment(const std::string& value) {
    Alignment a;
    std::istringstream in(value);
    for (std::string w; in >> w;) {
        if (w == "safe") a.safe = true;
        else if (w == "last") a.at = "end";
        else if (w == "baseline" && a.at == "end") a.safe = true;   // last baseline
        else if (w != "unsafe" && w != "first" && w != "legacy") a.at = w;
    }
    return a;
}

float alignedOffset(const Alignment& a, float free, bool flip) {
    if (a.safe && free < 0) return 0.0f;
    if (a.at == "center") return free * 0.5f;
    if (a.at == "end" || a.at == "flex-end" || a.at == "self-end" || a.at == (flip ? "left" : "right")) return free;
    return 0.0f;
}

GridPlan planGrid(LayoutNode* node, float fontSize, const GridRoom& room, TextMetrics& metrics) {
    GridPlan plan;
    ParsedTracks columns = parseTracks(styleVal(node, Prop::GridTemplateColumns), room.width, fontSize,
                                       room.columnGap, room.columns);
    ParsedTracks rows = parseTracks(styleVal(node, Prop::GridTemplateRows), room.height, fontSize,
                                    room.rowGap, room.rows);
    ParsedAreas areas = parseAreas(styleVal(node, Prop::GridTemplateAreas));
    const auto autoSizes = [&](Prop p, float available) {
        auto sizes = parseTracks(styleVal(node, p), available, fontSize, 0, {});
        plan.percentRows |= p == Prop::GridAutoRows && sizes.percent;
        if (sizes.tracks.empty()) sizes.tracks.emplace_back();
        return sizes.tracks;
    };
    const auto autoColumns = autoSizes(Prop::GridAutoColumns, room.width);
    const auto autoRows = autoSizes(Prop::GridAutoRows, room.height);
    plan.percentRows |= rows.percent;

    GridUsed& used = plan.used;
    used.rtl = styleVal(node, Prop::Direction) == "rtl";
    used.areas = std::move(areas.areas);
    used.columns.names = std::move(columns.names);
    used.rows.names = std::move(rows.names);
    used.columns.templateCount = static_cast<int>(columns.tracks.size());
    used.rows.templateCount = static_cast<int>(rows.tracks.size());
    used.columns.explicitCount = std::max(used.columns.templateCount, areas.columns);
    used.rows.explicitCount = std::max(used.rows.templateCount, areas.rows);
    const GridLines columnLines{&used.columns.names, &used.areas, used.columns.explicitCount, true};
    const GridLines rowLines{&used.rows.names, &used.areas, used.rows.explicitCount, false};

    const std::string& justifyItems = styleVal(node, Prop::JustifyItems);
    const std::string& alignItems = styleVal(node, Prop::AlignItems);
    const LayoutNode* legend = fieldsetLegendOf(node);
    std::vector<int> orders;
    bool ordered = false;
    for (auto* child : getLayoutChildren(node)) {
        if (child == legend) continue;
        GridItem item;
        item.node = child;
        if (child->isTextNode()) {
            // Measuring writes the text's box, which an earlier layout may hold.
            const Rect held = child->box.contentRect;
            const bool any = measureTextItem(node, child, fontSize, metrics, &item.textMin);
            item.textW = child->box.contentRect.width;
            child->box.contentRect = held;
            if (!any) continue;
            item.text = true;
            item.justify = selfAlignment("", justifyItems, false);
            item.align = selfAlignment("", alignItems, false);
            // Across its column a stretched one's line goes where text-align says.
            if (item.justify.at == "stretch") item.justify.at = styleVal(node, Prop::TextAlign);
            orders.push_back(0);
            plan.items.push_back(std::move(item));
            continue;
        }
        if (styleVal(child, Prop::Display) == "none") {
            plan.hidden.push_back(child);
            continue;
        }
        const std::string& position = styleVal(child, Prop::Position);
        if (position == "absolute" || position == "fixed") {
            plan.outOfFlow.push_back(child);
            continue;
        }
        float mediaW = 0.0f, mediaH = 0.0f;
        const bool media = child->hasIntrinsicRatio() && naturalSize(child, mediaW, mediaH, 0.0f);
        // A box with an aspect-ratio is sized as a block is: as wide as its
        // area unless its height gives the width, and as high as that makes it.
        const bool ratio = !media && preferredRatio(child);
        const bool fromHeight = ratio && !isAuto(styleVal(child, Prop::Height));
        const auto eitherAuto = [&](Prop a, Prop b) {
            return styleVal(child, a) == "auto" || styleVal(child, b) == "auto";
        };
        item.justify = eitherAuto(Prop::MarginLeft, Prop::MarginRight)
            ? Alignment{"start", false} : selfAlignment(styleVal(child, Prop::JustifySelf), justifyItems, media || fromHeight);
        // One with neither size that is not stretched across is as high as its
        // rows, and as wide as that makes it.
        const bool fromRows = ratio && item.justify.at != "stretch" && isAuto(styleVal(child, Prop::Width)) && !fromHeight;
        item.align = eitherAuto(Prop::MarginTop, Prop::MarginBottom)
            ? Alignment{"start", false} : selfAlignment(styleVal(child, Prop::AlignSelf), alignItems, media || (ratio && !fromRows));
        const PlacementValues at = placementValues(child);
        item.place.col = resolvePlacement(at.colStart, at.colEnd, columnLines);
        item.place.row = resolvePlacement(at.rowStart, at.rowEnd, rowLines);
        orders.push_back(std::atoi(styleVal(child, Prop::Order).c_str()));
        ordered |= orders.back() != 0;
        plan.items.push_back(std::move(item));
    }
    if (ordered) {
        std::vector<size_t> at(plan.items.size());
        for (size_t i = 0; i < at.size(); ++i) at[i] = i;
        std::stable_sort(at.begin(), at.end(), [&](size_t a, size_t b) { return orders[a] < orders[b]; });
        std::vector<GridItem> sorted;
        sorted.reserve(at.size());
        for (size_t i : at) sorted.push_back(std::move(plan.items[i]));
        plan.items = std::move(sorted);
    }

    std::vector<PlacedItem> places;
    places.reserve(plan.items.size());
    for (const GridItem& it : plan.items) places.push_back(it.place);
    int rowCount = used.rows.explicitCount, columnCount = used.columns.explicitCount;
    const std::string& flow = styleVal(node, Prop::GridAutoFlow);
    autoPlace(places, flow.find("column") != std::string::npos, flow.find("dense") != std::string::npos,
              rowCount, columnCount, used.rows.explicitStart, used.columns.explicitStart);
    for (size_t i = 0; i < places.size(); ++i) plan.items[i].place = places[i];

    // An empty auto-fit track collapses, its gutter with it.
    const auto collapse = [&](const ParsedTracks& parsed, int offset, int count, bool isColumn) {
        std::vector<uint8_t> empty;
        if (parsed.autoBegin < 0) return empty;
        empty.assign(static_cast<size_t>(count), 0);
        for (int i = parsed.autoBegin; i < parsed.autoEnd && i + offset < count; ++i) empty[static_cast<size_t>(i + offset)] = 1;
        for (const GridItem& it : plan.items) {
            const AxisPlace& p = isColumn ? it.place.col : it.place.row;
            for (int i = p.start; i < p.start + p.span && i < count; ++i) empty[static_cast<size_t>(i)] = 0;
        }
        return empty;
    };
    plan.emptyColumns = collapse(columns, used.columns.explicitStart, columnCount, true);
    plan.emptyRows = collapse(rows, used.rows.explicitStart, rowCount, false);
    plan.columns = std::move(columns.tracks);
    plan.rows = std::move(rows.tracks);
    addImplicit(plan.columns, autoColumns, used.columns.explicitStart, columnCount);
    addImplicit(plan.rows, autoRows, used.rows.explicitStart, rowCount);
    return plan;
}

std::vector<TrackItem> columnItems(const GridPlan& plan, float parentFontSize, TextMetrics& metrics) {
    std::vector<TrackItem> out;
    out.reserve(plan.items.size());
    for (const GridItem& item : plan.items) {
        TrackItem t;
        t.start = item.place.col.start;
        t.span = item.place.col.span;
        if (item.text) {
            t.minContent = item.textMin;
            t.maxContent = item.textW;
            t.automaticMinimum = true;
            out.push_back(t);
            continue;
        }
        LayoutNode* n = item.node;
        float fs = resolveLength(styleVal(n, Prop::FontSize), parentFontSize, parentFontSize);
        if (fs <= 0) fs = parentFontSize;
        const Edges m = resolveEdges(n, kMarginProps, 0, fs), p = resolveEdges(n, kPaddingProps, 0, fs);
        const Edges b = resolveBorders(n, 0, fs);
        const float margins = m.left + m.right, inner = p.left + p.right + b.left + b.right;
        t.edges = std::max(0.0f, margins + inner);
        const bool borderBox = styleVal(n, Prop::BoxSizing) == "border-box";
        // The outer size a width property asks for; negative for none.
        const auto outerOf = [&](Prop prop) {
            const std::string& v = styleVal(n, prop);
            if (isAuto(v) || v == "none" || hasPercent(v)) return -1.0f;
            if (isIntrinsicSizingKeyword(v))
                return v == "min-content" ? computeMinContentWidth(n, metrics) + inner + margins
                                          : computeMaxContentWidth(n, metrics) + inner + margins;
            const float w = std::max(0.0f, resolveLength(v, 0, fs));
            return (borderBox ? std::max(w, inner) : w + inner) + margins;
        };
        const float lo = outerOf(Prop::MinWidth), hi = outerOf(Prop::MaxWidth);
        const auto held = [&](float v) {
            if (hi >= 0) v = std::min(v, hi);
            return lo >= 0 ? std::max(v, lo) : v;
        };
        const std::string& width = styleVal(n, Prop::Width);
        const float set = item.rowWidth >= 0 ? item.rowWidth + inner + margins
            : width == "fit-content" ? -1.0f : outerOf(Prop::Width);
        if (set >= 0) {
            t.minContent = t.maxContent = t.minimum = held(set);
        } else {
            // (No less than a ratio makes of the least height.)
            const float edgesV = p.top + p.bottom + b.top + b.bottom;
            const auto outer = [&](float content) {
                return held(std::max(content, ratioHeldWidth(n, content, inner, edgesV, fs, /*percentages=*/false)) + inner + margins);
            };
            t.minContent = outer(computeMinContentWidth(n, metrics));
            t.maxContent = outer(computeMaxContentWidth(n, metrics));
            t.automaticMinimum = isAuto(styleVal(n, Prop::MinWidth)) && !scrollsInline(n);
            t.minimum = std::max(lo, margins + inner);
            if (isCompressible(n, Prop::Width, Prop::MaxWidth)) {
                t.automaticMinimum = false;
                t.minContent = t.minimum;
            }
        }
        out.push_back(t);
    }
    return out;
}

float gridIntrinsicWidth(LayoutNode* node, TextMetrics& metrics, bool max) {
    if (!node) return 0.0f;
    float fontSize = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
    if (fontSize <= 0) fontSize = 16.0f;
    const auto fixed = [&](Prop p) {
        const std::string& v = styleVal(node, p);
        return hasPercent(v) ? -1.0f : resolveDim(v, 0, fontSize);
    };
    GridRoom room;
    room.columnGap = std::max(0.0f, resolveLength(styleVal(node, Prop::ColumnGap), 0, fontSize));
    room.rowGap = std::max(0.0f, resolveLength(styleVal(node, Prop::RowGap), 0, fontSize));
    room.columns = {fixed(Prop::MaxWidth), fixed(Prop::MinWidth)};
    room.height = fixed(Prop::Height);
    room.rows = {room.height >= 0 ? room.height : fixed(Prop::MaxHeight), fixed(Prop::MinHeight)};
    const GridPlan plan = planGrid(node, fontSize, room, metrics);
    TrackAxis axis;
    axis.tracks = &plan.columns;
    axis.collapsed = &plan.emptyColumns;
    axis.gap = room.columnGap;
    axis.constraint = max ? SizeConstraint::MaxContent : SizeConstraint::MinContent;
    float sum = gutterTotal(plan.columns.size(), plan.emptyColumns, room.columnGap);
    for (float s : sizeTracks(axis, columnItems(plan, fontSize, metrics))) sum += s;
    return sum;
}

} // namespace htmlayout::layout
