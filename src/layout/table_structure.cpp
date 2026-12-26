#include "layout/table_structure.h"
#include "layout/table.h"
#include "css/properties.h"
#include "layout/formatting_context.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace htmlayout::layout {

using layout::styleVal;

namespace {

// HTML Living Standard §4.9.11 limits.
constexpr int kMaxColSpan = 1000;
constexpr int kMaxRowSpan = 65534;

bool isTableRowGroup(const std::string& display) {
    return display == "table-row-group" || display == "table-header-group" ||
           display == "table-footer-group";
}

float cellBorderSide(LayoutNode* cell, Prop styleProp, Prop widthProp, float fallbackFs) {
    float cfs = cellFontSize(cell, fallbackFs);
    if (styleVal(cell, styleProp) == "none") return 0;
    return resolveLength(styleVal(cell, widthProp), 0, cfs);
}

// Whether a child has a place in the table. One that is not displayed loses
// the box it had.
bool isInFlow(LayoutNode* child) {
    if (child->isTextNode()) return true;
    if (styleVal(child, Prop::Display) == "none") {
        clearHiddenBox(child);
        return false;
    }
    const std::string& position = styleVal(child, Prop::Position);
    return position != "absolute" && position != "fixed";
}

bool isBlank(const LayoutNode* node) {
    if (!node->isTextNode()) return false;
    const std::string_view text = node->textContent();
    return std::all_of(text.begin(), text.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; });
}

// Puts a child of a row into it: a cell, or what stands loose in one with the
// siblings just before it (`open`). White space beside a part of the table is
// not there.
void addToRow(TableStructure& ts, TableRow& row, LayoutNode* parent, LayoutNode* child, AnonymousCell*& open) {
    if (!child->isTextNode() && styleVal(child, Prop::Display) == "table-cell") {
        row.cells.push_back(child);
        open = nullptr;
        return;
    }
    if (!open) {
        ts.anonymousCells.push_back(std::make_unique<AnonymousCell>(parent));
        open = ts.anonymousCells.back().get();
        row.cells.push_back(open);
    }
    open->add(child);
}

bool dropBlank(LayoutNode* child, const AnonymousCell* open) {
    if (open || !isBlank(child)) return false;
    child->box = LayoutBox{};
    return true;
}

TableRow rowOf(TableStructure& ts, LayoutNode* rowNode, LayoutNode* groupNode) {
    TableRow row;
    row.rowNode = rowNode;
    row.groupNode = groupNode;
    AnonymousCell* open = nullptr;
    for (LayoutNode* cell : getLayoutChildren(rowNode))
        if (isInFlow(cell) && !dropBlank(cell, open)) addToRow(ts, row, rowNode, cell, open);
    return row;
}

// The anonymous row of the siblings that are in none, while it goes on.
struct LooseRow {
    bool on = false;
    AnonymousCell* cell = nullptr;
};

void addLoose(TableStructure& ts, std::vector<TableRow>& rows, LayoutNode* parent, LayoutNode* child,
              LayoutNode* groupNode, LooseRow& loose) {
    if (dropBlank(child, loose.cell)) return;
    if (!loose.on) {
        rows.push_back(TableRow{});
        rows.back().groupNode = groupNode;
        loose.on = true;
    }
    addToRow(ts, rows.back(), parent, child, loose.cell);
}

void addColumns(TableStructure& ts, LayoutNode* colNode, LayoutNode* groupNode) {
    LayoutNode* own = colNode ? colNode : groupNode;
    ColInfo info;
    info.colNode = colNode;
    info.colGroupNode = groupNode;
    info.width = tableLength(own, Prop::Width, ts.fontSize);
    if (groupNode && info.width.px < 0.0f && info.width.percent < 0.0f)
        info.width = tableLength(groupNode, Prop::Width, ts.fontSize);
    info.minWidth = tableLength(own, Prop::MinWidth, ts.fontSize).px;
    info.hidden = styleVal(own, Prop::Visibility) == "collapse";
    std::string span(own->attribute("span"));
    if (span.empty()) span = styleVal(own, Prop::Span);
    const int count = span.empty() ? 1 : std::clamp(std::atoi(span.c_str()), 1, kMaxColSpan);
    for (int s = 0; s < count && ts.colInfos.size() < static_cast<size_t>(kMaxColSpan); s++) ts.colInfos.push_back(info);
}

void collectParts(TableStructure& ts, LayoutNode* table) {
    std::vector<TableRow> headerRows, bodyRows, footerRows;
    std::vector<LayoutNode*> groupNodes;
    std::vector<EmptyGroup> emptyHeader, emptyBodies, emptyFooter;
    const LayoutNode* header = nullptr;
    const LayoutNode* footer = nullptr;
    LooseRow loose;

    for (LayoutNode* child : getLayoutChildren(table)) {
        if (!isInFlow(child)) continue;
        if (child->isTextNode()) {
            addLoose(ts, bodyRows, table, child, nullptr, loose);
            continue;
        }
        const std::string& d = styleVal(child, Prop::Display);
        if (d == "table-row") {
            bodyRows.push_back(rowOf(ts, child, nullptr));
        } else if (isTableRowGroup(d)) {
            // The first header group goes to the top and the first footer group
            // to the bottom; any other is a body.
            if (d == "table-header-group" && !header) header = child;
            if (d == "table-footer-group" && !footer) footer = child;
            std::vector<TableRow>& rows = child == header ? headerRows : child == footer ? footerRows : bodyRows;
            const size_t before = rows.size();
            LooseRow looseInGroup;
            for (LayoutNode* groupChild : getLayoutChildren(child)) {
                if (!isInFlow(groupChild)) continue;
                if (!groupChild->isTextNode() && styleVal(groupChild, Prop::Display) == "table-row") {
                    rows.push_back(rowOf(ts, groupChild, child));
                    looseInGroup = {};
                } else {
                    addLoose(ts, rows, child, groupChild, child, looseInGroup);
                }
            }
            if (rows.size() > before) {
                groupNodes.push_back(child);
            } else {
                (child == header ? emptyHeader : child == footer ? emptyFooter : emptyBodies).push_back({child, before});
            }
        } else if (d == "table-column-group") {
            ts.colGroups.push_back(child);
            bool hasCols = false;
            for (LayoutNode* col : getLayoutChildren(child)) {
                if (col->isTextNode()) continue;
                const std::string& cd = styleVal(col, Prop::Display);
                if (cd == "table-column") {
                    hasCols = true;
                    addColumns(ts, col, child);
                } else if (cd == "none") {
                    clearHiddenBox(col);
                } else {
                    col->box = LayoutBox{};
                    col->lastLayoutPass = currentLayoutPass();
                }
            }
            if (!hasCols) addColumns(ts, nullptr, child);
        } else if (d == "table-column") {
            addColumns(ts, child, nullptr);
        } else if (d == "table-caption") {
            ts.captions.push_back(child);
        } else {
            addLoose(ts, bodyRows, table, child, nullptr, loose);
            continue;
        }
        loose = {};
    }

    const auto keepEmpty = [&](const std::vector<EmptyGroup>& groups, size_t first) {
        for (const EmptyGroup& g : groups) ts.emptyGroups.push_back({g.node, first + g.before});
    };
    keepEmpty(emptyHeader, 0);
    keepEmpty(emptyBodies, headerRows.size());
    keepEmpty(emptyFooter, headerRows.size() + bodyRows.size());

    std::vector<TableRow>& rows = ts.rows;
    rows.reserve(headerRows.size() + bodyRows.size() + footerRows.size());
    for (auto& r : headerRows) rows.push_back(std::move(r));
    for (auto& r : bodyRows)   rows.push_back(std::move(r));
    for (auto& r : footerRows) rows.push_back(std::move(r));

    for (size_t r = 0; r < rows.size(); r++) {
        if (r == 0 || rows[r].groupNode != rows[r - 1].groupNode) ts.sections.push_back({rows[r].groupNode, r, 0});
        ts.sections.back().rowCount++;
    }
    for (LayoutNode* group : groupNodes)
        for (const TableSection& s : ts.sections)
            if (s.groupNode == group) {
                ts.rowGroups.push_back({group, s.firstRow, s.firstRow + s.rowCount - 1});
                break;
            }
}

// colspan/rowspan from the HTML attribute when the consumer bridges it, or from
// the computed style otherwise (the cascade surfaces the attributes as computed
// keys).
int readSpan(LayoutNode* cell, const char* name, int maxSpan, float fontSize) {
    const std::string attribute(cell->attribute(name));
    int v = attribute.empty() ? 0 : std::atoi(attribute.c_str());
    // rowspan="0" goes to the end of the row group.
    if (maxSpan == kMaxRowSpan && attribute == "0") return maxSpan;
    if (v <= 0) {
        const float f = resolveLength(styleVal(cell->computedStyle(), name), 0, fontSize);
        if (std::isfinite(f) && f >= 1.0f) v = f > static_cast<float>(maxSpan) ? maxSpan : static_cast<int>(f);
    }
    return std::clamp(v, 1, maxSpan);
}

void placeCells(TableStructure& ts) {
    const std::vector<TableRow>& rows = ts.rows;
    size_t numCols = ts.colInfos.size();
    size_t totalCells = 0;
    for (const TableRow& row : rows) totalCells += row.cells.size();
    // (The grid holds pointers into it.)
    ts.cellInfos.reserve(totalCells);
    ts.grid.assign(rows.size(), std::vector<CellInfo*>(numCols, nullptr));
    const auto ensureCols = [&](size_t needed) {
        if (needed <= numCols) return;
        numCols = needed;
        for (auto& gridRow : ts.grid) gridRow.resize(numCols, nullptr);
    };

    for (const TableSection& section : ts.sections) {
        const size_t end = section.firstRow + section.rowCount;
        for (size_t r = section.firstRow; r < end; r++) {
            size_t col = 0;
            for (LayoutNode* cell : rows[r].cells) {
                // Past the cells that reach down from the rows above.
                while (col < numCols && ts.grid[r][col]) col++;
                const size_t colspan = static_cast<size_t>(readSpan(cell, "colspan", kMaxColSpan, ts.fontSize));
                const size_t rowspan =
                    std::min(end - r, static_cast<size_t>(readSpan(cell, "rowspan", kMaxRowSpan, ts.fontSize)));
                ensureCols(col + colspan);
                ts.cellInfos.push_back({cell, r, col, colspan, rowspan});
                CellInfo* ci = &ts.cellInfos.back();
                for (size_t dr = 0; dr < rowspan; dr++)
                    for (size_t dc = 0; dc < colspan; dc++) ts.grid[r + dr][col + dc] = ci;
                col += colspan;
            }
        }
    }
    ts.numRows = rows.size();
    ts.numCols = numCols;
}

} // anonymous namespace

TableEdges tableEdges(const LayoutNode* table, float basis, float fontSize) {
    if (styleVal(table, Prop::BorderCollapse) == "collapse") return {};
    return {resolveEdges(table, kPaddingProps, basis, fontSize), resolveBorders(table, basis, fontSize)};
}

AnonymousCell::AnonymousCell(LayoutNode* parent) : parent_(parent) {
    const css::ComputedStyle& from = parent->computedStyle();
    for (const auto& [name, value] : from)
        if (css::isInherited(name)) style_[name] = value;
    style_["display"] = "table-cell";
    style_.inheritedVars = from.varsForChildren();
    style_.registered = from.registered;
    viewportHeight = parent->viewportHeight;
}

void AnonymousCell::placeChildren() {
    const float dx = box.contentRect.x, dy = box.contentRect.y;
    for (LayoutNode* child : children_) {
        child->box.contentRect.x += dx;
        child->box.contentRect.y += dy;
        if (box.clampHidden) child->box.clampHidden = true;
        if (!child->isTextNode()) continue;
        for (PlacedTextRun& run : child->box.textRuns) {
            run.x += dx;
            run.y += dy;
        }
    }
    parent_->changedPass = currentLayoutPass();
}

float cellFontSize(LayoutNode* cell, float fallback) {
    float cfs = resolveLength(styleVal(cell, Prop::FontSize), fallback, fallback);
    return cfs > 0 ? cfs : fallback;
}

float getCellBorderL(LayoutNode* c, float fs) {
    return cellBorderSide(c, Prop::BorderLeftStyle, Prop::BorderLeftWidth, fs);
}
float getCellBorderR(LayoutNode* c, float fs) {
    return cellBorderSide(c, Prop::BorderRightStyle, Prop::BorderRightWidth, fs);
}
float getCellBorderT(LayoutNode* c, float fs) {
    return cellBorderSide(c, Prop::BorderTopStyle, Prop::BorderTopWidth, fs);
}
float getCellBorderB(LayoutNode* c, float fs) {
    return cellBorderSide(c, Prop::BorderBottomStyle, Prop::BorderBottomWidth, fs);
}

// Compute the four shared half-borders for a cell at its grid position.
// Looks at actual neighbors in the grid (not column-wise max) so e.g.
// a thin cell next to a thick cell only shares the gridline with that
// specific neighbor, not the max across all rows. At the table's outer
// edge the cell shares the gridline with the table border.
void cellSharedHalfBorders(const TableStructure& ts, LayoutNode* cell,
                           size_t gridRow, size_t gridCol,
                           size_t colspan, size_t rowspan,
                           float& hL, float& hR, float& hT, float& hB) {
    size_t rcol = gridCol + colspan - 1;
    size_t rrow = gridRow + rowspan - 1;
    float fs = ts.fontSize;
    float ownL = getCellBorderL(cell, fs);
    float ownR = getCellBorderR(cell, fs);
    float ownT = getCellBorderT(cell, fs);
    float ownB = getCellBorderB(cell, fs);

    // Left and right edges: scan over rowspan rows on each side. From right to
    // left the column before is the one to the right.
    float leftMax = ownL, rightMax = ownR;
    const auto beside = [&](bool left) {
        float& most = left ? leftMax : rightMax;
        const bool before = left != ts.rtl;
        if (before ? gridCol == 0 : rcol + 1 >= ts.numCols) {
            most = std::max(most, left ? ts.borderWidth.left : ts.borderWidth.right);
            return;
        }
        for (size_t dr = 0; dr < rowspan && gridRow + dr < ts.numRows; dr++) {
            const CellInfo* nb = ts.grid[gridRow + dr][before ? gridCol - 1 : rcol + 1];
            if (nb && nb->node) most = std::max(most, left ? getCellBorderR(nb->node, fs) : getCellBorderL(nb->node, fs));
        }
    };
    beside(true);
    beside(false);
    // Top edge.
    float topMax = ownT;
    if (gridRow == 0) {
        topMax = std::max(topMax, ts.borderWidth.top);
    } else {
        for (size_t dc = 0; dc < colspan && gridCol + dc < ts.numCols; dc++) {
            CellInfo* nb = ts.grid[gridRow - 1][gridCol + dc];
            if (nb && nb->node) topMax = std::max(topMax, getCellBorderB(nb->node, fs));
        }
    }
    // Bottom edge.
    float bottomMax = ownB;
    if (rrow >= ts.numRows - 1) {
        bottomMax = std::max(bottomMax, ts.borderWidth.bottom);
    } else {
        for (size_t dc = 0; dc < colspan && gridCol + dc < ts.numCols; dc++) {
            CellInfo* nb = ts.grid[rrow + 1][gridCol + dc];
            if (nb && nb->node) bottomMax = std::max(bottomMax, getCellBorderT(nb->node, fs));
        }
    }
    hL = leftMax   * 0.5f;
    hR = rightMax  * 0.5f;
    hT = topMax    * 0.5f;
    hB = bottomMax * 0.5f;
}

// Horizontal padding + border a cell adds around its content when it
// contributes to column intrinsic widths. In collapse mode each gridline's
// border is shared: the cell contributes half of the collapsed (max) border
// it actually shares with its neighbors — matching how the cell's border box
// is later sized — instead of its full own border.
float cellPadBorderH(const TableStructure& ts, const CellInfo& ci) {
    float cfs = cellFontSize(ci.node, ts.fontSize);
    float pl = resolveLength(styleVal(ci.node, Prop::PaddingLeft), 0, cfs);
    float pr = resolveLength(styleVal(ci.node, Prop::PaddingRight), 0, cfs);
    float bl, br;
    if (ts.collapse) {
        float hL, hR, hT, hB;
        cellSharedHalfBorders(ts, ci.node, ci.gridRow, ci.gridCol,
                              ci.colspan, ci.rowspan, hL, hR, hT, hB);
        bl = hL;
        br = hR;
    } else {
        bl = getCellBorderL(ci.node, ts.fontSize);
        br = getCellBorderR(ci.node, ts.fontSize);
    }
    return pl + pr + bl + br;
}

Edges collapsedInset(LayoutNode* table) {
    if (styleVal(table, Prop::BorderCollapse) != "collapse") return {};
    return collectTableStructure(table, 0.0f).collapseInset;
}

// Collect rows/columns/captions, and place cells into the span-aware grid.
TableStructure collectTableStructure(LayoutNode* node, float availableWidth) {
    TableStructure ts;
    ts.rtl = styleVal(node, Prop::Direction) == "rtl";
    float fontSize = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
    if (fontSize <= 0.0f) fontSize = 16.0f;
    ts.fontSize = fontSize;

    ts.borderWidth = resolveBorders(node, availableWidth, fontSize);
    ts.collapse = (styleVal(node, Prop::BorderCollapse) == "collapse");
    if (ts.collapse) {
        ts.collapseInset.top    = ts.borderWidth.top    * 0.5f;
        ts.collapseInset.right  = ts.borderWidth.right  * 0.5f;
        ts.collapseInset.bottom = ts.borderWidth.bottom * 0.5f;
        ts.collapseInset.left   = ts.borderWidth.left   * 0.5f;
    } else {
        // Border spacing — accepts one or two lengths: "H" or "H V". Default V = H.
        const std::string& bsVal = styleVal(node, Prop::BorderSpacing);
        if (!bsVal.empty()) {
            size_t i = 0;
            while (i < bsVal.size() && std::isspace(static_cast<unsigned char>(bsVal[i]))) i++;
            size_t aStart = i;
            while (i < bsVal.size() && !std::isspace(static_cast<unsigned char>(bsVal[i]))) i++;
            std::string a = bsVal.substr(aStart, i - aStart);
            while (i < bsVal.size() && std::isspace(static_cast<unsigned char>(bsVal[i]))) i++;
            std::string b = bsVal.substr(i);
            ts.borderSpacingH = resolveLength(a, availableWidth, fontSize);
            ts.borderSpacingV = b.empty() ? ts.borderSpacingH
                                          : resolveLength(b, availableWidth, fontSize);
        }
    }

    collectParts(ts, node);
    placeCells(ts);
    const size_t numRows = ts.numRows, numCols = ts.numCols;

    // In border-collapse mode the table's outer edge gets a half-share of
    // max(tableBorder, max boundary-cell border) — the outer half of the
    // collapsed edge border, which the table reserves as a cell inset.
    if (ts.collapse) {
        // (Around no cells there is none.)
        Edges most = ts.cellInfos.empty() ? Edges{} : ts.borderWidth;
        for (const CellInfo& ci : ts.cellInfos) {
            const bool first = ci.gridCol == 0, last = ci.gridCol + ci.colspan == numCols;
            if (ts.rtl ? last : first) most.left = std::max(most.left, getCellBorderL(ci.node, fontSize));
            if (ts.rtl ? first : last) most.right = std::max(most.right, getCellBorderR(ci.node, fontSize));
            if (ci.gridRow == 0) most.top = std::max(most.top, getCellBorderT(ci.node, fontSize));
            if (ci.gridRow + ci.rowspan == numRows) most.bottom = std::max(most.bottom, getCellBorderB(ci.node, fontSize));
        }
        ts.collapseInset = {most.top * 0.5f, most.right * 0.5f, most.bottom * 0.5f, most.left * 0.5f};
    }

    return ts;
}

TableStructure buildTableStructure(LayoutNode* node, float availableWidth, TextMetrics& metrics) {
    TableStructure ts = collectTableStructure(node, availableWidth);
    measureTableColumns(ts, metrics);
    return ts;
}

} // namespace htmlayout::layout
