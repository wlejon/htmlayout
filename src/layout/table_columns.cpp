// What the cells, the <col>s and the captions of a table ask of its columns
// (css-tables-3 §3.8), for both table layouts.
#include "layout/table.h"
#include "layout/table_structure.h"
#include "layout/formatting_context.h"
#include "layout/style_cache.h"
#include <algorithm>
#include <cstdlib>
#include <span>
#include <string>
#include <vector>

namespace htmlayout::layout {

TableLength tableLength(const LayoutNode* node, Prop prop, float fontSize) {
    TableLength length;
    const std::string& v = styleVal(node, prop);
    if (v.empty() || v == "auto" || v == "none" || isIntrinsicSizingKeyword(v) || isStretchKeyword(v)) return length;
    if (v.find('%') != std::string::npos) {
        // (A sum with a percentage in it counts as auto here.)
        if (v.find('(') == std::string::npos) length.percent = std::max(0.0f, std::strtof(v.c_str(), nullptr) / 100.0f);
        return length;
    }
    length.px = std::max(0.0f, resolveLength(v, 0.0f, fontSize));
    return length;
}

namespace {

// A cell's border-box widths.
struct CellMeasure {
    float min = 0.0f, max = 0.0f;
    float percent = -1.0f;
    bool constrained = false;
};

CellMeasure measureCell(const TableStructure& ts, const CellInfo& ci, TextMetrics& metrics) {
    LayoutNode* cell = ci.node;
    const float fontSize = cellFontSize(cell, ts.fontSize);
    const float edges = cellPadBorderH(ts, ci);
    const bool borderBox = styleVal(cell, Prop::BoxSizing) == "border-box";
    const auto asked = [&](Prop p) {
        const float px = tableLength(cell, p, fontSize).px;
        return px < 0.0f ? -1.0f : borderBox ? std::max(px, edges) : px + edges;
    };
    const float width = asked(Prop::Width), lo = asked(Prop::MinWidth), hi = asked(Prop::MaxWidth);

    CellMeasure m;
    m.min = computeMinContentWidth(cell, metrics) + edges;
    float wanted = width >= 0.0f ? width : computeMaxContentWidth(cell, metrics) + edges;
    if (hi >= 0.0f) {
        // `max-width: 0` on a cell with a long name: it takes what room is left.
        wanted = std::min(wanted, hi);
        m.min = std::min(m.min, hi);
    }
    m.min = std::max(m.min, lo);
    m.max = std::max(m.min, wanted);
    m.constrained = width >= 0.0f;
    m.percent = tableLength(cell, Prop::Width, fontSize).percent;
    return m;
}

// The narrowest a caption can be, with its edges.
float captionMinWidth(LayoutNode* caption, float parentFontSize, TextMetrics& metrics) {
    const float fontSize = cellFontSize(caption, parentFontSize);
    const Edges padding = resolveEdges(caption, kPaddingProps, 0.0f, fontSize);
    const Edges margin = resolveEdges(caption, kMarginProps, 0.0f, fontSize);
    const Edges border = resolveBorders(caption, 0.0f, fontSize);
    const float edges = padding.left + padding.right + border.left + border.right;
    const float px = tableLength(caption, Prop::Width, fontSize).px;
    float width = 0.0f;
    if (px < 0.0f) width = computeMinContentWidth(caption, metrics) + edges;
    else width = styleVal(caption, Prop::BoxSizing) == "border-box" ? std::max(px, edges) : px + edges;
    return width + margin.left + margin.right;
}

} // namespace

void measureTableColumns(TableStructure& ts, TextMetrics& metrics) {
    const size_t n = ts.numCols;
    ts.columns.assign(n, TableColumn{});
    std::vector<float> given(n, -1.0f), content(n, 0.0f);

    for (size_t c = 0; c < n; c++) ts.columns[c].merged = true;
    for (const CellInfo& ci : ts.cellInfos) ts.columns[ci.gridCol].merged = false;
    for (size_t c = 0; c < n && c < ts.colInfos.size(); c++) {
        const ColInfo& info = ts.colInfos[c];
        TableColumn& col = ts.columns[c];
        given[c] = info.width.px;
        col.percent = info.width.percent;
        col.min = std::max(0.0f, info.minWidth);
        if (info.width.px >= 0.0f || info.width.percent >= 0.0f || info.minWidth > 0.0f) col.merged = false;
    }

    std::vector<const CellInfo*> wide;
    for (const CellInfo& ci : ts.cellInfos) {
        if (ci.colspan > 1) {
            wide.push_back(&ci);
            continue;
        }
        const CellMeasure m = measureCell(ts, ci, metrics);
        TableColumn& col = ts.columns[ci.gridCol];
        col.min = std::max(col.min, m.min);
        col.percent = std::max(col.percent, m.percent);
        float& most = m.constrained ? given[ci.gridCol] : content[ci.gridCol];
        most = std::max(most, m.max);
    }
    for (size_t c = 0; c < n; c++) {
        TableColumn& col = ts.columns[c];
        col.constrained = given[c] >= 0.0f;
        // Longer text in a column of a given width wraps to it.
        const float most = col.percent >= 0.0f ? std::max(given[c], content[c]) : col.constrained ? given[c] : content[c];
        col.max = std::max(col.min, most);
    }

    std::stable_sort(wide.begin(), wide.end(), [](const CellInfo* a, const CellInfo* b) {
        return a->gridCol != b->gridCol ? a->gridCol < b->gridCol : a->colspan < b->colspan;
    });
    for (const CellInfo* ci : wide) {
        const CellMeasure m = measureCell(ts, *ci, metrics);
        const std::span<TableColumn> spanned = std::span<TableColumn>(ts.columns).subspan(ci->gridCol, ci->colspan);
        size_t there = 0;
        for (const TableColumn& col : spanned) there += col.merged ? 0 : 1;
        const float spacing = there > 1 ? ts.borderSpacingH * static_cast<float>(there - 1) : 0.0f;
        fitSpanningCell(spanned, m.min - spacing, m.max - spacing, m.constrained);
        if (m.percent > 0.0f) fitSpanningPercent(spanned, m.percent);
    }
    limitColumnPercents(ts.columns, false);

    for (LayoutNode* caption : ts.captions)
        ts.captionMin = std::max(ts.captionMin, captionMinWidth(caption, ts.fontSize, metrics));
}

bool usesFixedLayout(const LayoutNode* table) {
    if (styleVal(table, Prop::TableLayout) != "fixed") return false;
    const std::string& width = styleVal(table, Prop::Width);
    return !width.empty() && width != "auto" && width != "max-content" && width != "fit-content";
}

// The fixed layout (CSS2 §17.5.2.1): the <col> elements and the first row's
// cells alone, never what is in a cell. Columns they leave out share the rest.
std::vector<TableColumn> fixedTableColumns(const TableStructure& ts) {
    std::vector<TableColumn> columns(ts.numCols);
    std::vector<char> known(ts.numCols, 0);
    const auto put = [&](size_t c, float px, float percent) {
        if (c >= columns.size() || known[c] || (px < 0.0f && percent < 0.0f)) return;
        known[c] = 1;
        columns[c].percent = percent;
        if (px < 0.0f) return;
        columns[c].min = columns[c].max = px;
        columns[c].constrained = true;
    };
    for (size_t c = 0; c < ts.colInfos.size(); c++) put(c, ts.colInfos[c].width.px, ts.colInfos[c].width.percent);
    for (const CellInfo& ci : ts.cellInfos) {
        if (ci.gridRow != 0) continue;
        const TableLength width = tableLength(ci.node, Prop::Width, cellFontSize(ci.node, ts.fontSize));
        const float parts = static_cast<float>(ci.colspan);
        float px = width.px;
        if (px >= 0.0f) {
            const float edges = cellPadBorderH(ts, ci);
            px = styleVal(ci.node, Prop::BoxSizing) == "border-box" ? std::max(px, edges) : px + edges;
            px = std::max(0.0f, px - ts.borderSpacingH * (parts - 1.0f)) / parts;
        }
        const float percent = width.percent >= 0.0f ? width.percent / parts : -1.0f;
        for (size_t c = ci.gridCol; c < ci.gridCol + ci.colspan; c++) put(c, px, percent);
    }
    limitColumnPercents(columns, true);
    return columns;
}

float widthBesideColumns(const TableStructure& ts, const std::vector<TableColumn>& columns) {
    size_t there = 0;
    for (const TableColumn& col : columns) there += col.merged ? 0 : 1;
    return ts.collapseInset.left + ts.collapseInset.right +
           (there > 0 ? ts.borderSpacingH * static_cast<float>(there + 1) : 0.0f);
}

// Whether the columns' percentages have a say in what the table adds to the
// blocks around it: not in those of a cell or of a flex or grid item.
static bool percentsReachOut(const LayoutNode* table) {
    for (const LayoutNode* n = table->parent(); n; n = n->parent()) {
        const std::string& d = styleVal(n, Prop::Display);
        if (d == "table-cell" || d.ends_with("flex") || d.ends_with("grid")) return false;
        const std::string& width = styleVal(n, Prop::Width);
        if (d != "block" || (!width.empty() && width != "auto")) return true;
    }
    return true;
}

void computeTableIntrinsicWidths(LayoutNode* node, TextMetrics& metrics, float& minWidth, float& maxWidth) {
    minWidth = 0;
    maxWidth = 0;
    if (!node) return;
    const TableStructure ts = buildTableStructure(node, 0.0f, metrics);
    const std::vector<TableColumn> columns = usesFixedLayout(node) ? fixedTableColumns(ts) : ts.columns;
    // (One of no columns has its spacing on both sides as others see it.)
    const float beside = ts.numCols > 0 ? widthBesideColumns(ts, columns) : 2.0f * ts.borderSpacingH;
    // (A caption goes along the table's edges too.)
    const TableEdges edges = tableEdges(node, 0.0f, ts.fontSize);
    const float caption = ts.captionMin - edges.padding.left - edges.padding.right - edges.border.left - edges.border.right;
    minWidth = std::max(columnsMinWidth(columns) + beside, caption);
    const bool percents = percentsReachOut(node);
    maxWidth = std::max((percents ? columnsPercentWidth(columns) : columnsMaxWidth(columns)) + beside, caption);
    // A fixed table that is a part of what it is in takes all there is.
    if (percents && usesFixedLayout(node) && styleVal(node, Prop::Width).find('%') != std::string::npos)
        maxWidth = kUnboundedTableWidth;
}

} // namespace htmlayout::layout
