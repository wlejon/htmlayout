#pragma once
#include "layout/box.h"
#include "layout/style_props.h"
#include "layout/table_sizing.h"
#include <cstddef>
#include <vector>

namespace htmlayout::layout {

// A size a part of a table is given: a length, a fraction, or (both negative)
// neither. Sums with a percentage in them are neither.
struct TableLength {
    float px = -1.0f;
    float percent = -1.0f;
};
TableLength tableLength(const LayoutNode* node, Prop prop, float fontSize);

// A collected row: the <tr> node (or nullptr for anonymous rows), the row
// group it lives in (or nullptr), and its cells.
struct TableRow {
    LayoutNode* rowNode = nullptr;
    LayoutNode* groupNode = nullptr;
    std::vector<LayoutNode*> cells;
};

// Row groups, in document order, plus the [firstRow,lastRow] range they cover.
struct RowGroup {
    LayoutNode* node = nullptr;
    size_t firstRow = 0;
    size_t lastRow = 0; // inclusive
};

// Column metadata from <colgroup>/<col>. Each col contributes a column
// (or `span` columns) with a possibly-explicit width.
struct ColInfo {
    LayoutNode* colNode = nullptr;
    LayoutNode* colGroupNode = nullptr;
    TableLength width;
    float minWidth = -1.0f;
    bool hidden = false;   // visibility: collapse
};

// A grid-placed cell with its span extents.
struct CellInfo {
    LayoutNode* node = nullptr;
    size_t gridRow = 0, gridCol = 0;
    size_t colspan = 1, rowspan = 1;
};

// The rows of one group, or a run of rows that are in none. No cell reaches
// out of its section.
struct TableSection {
    LayoutNode* groupNode = nullptr;
    size_t firstRow = 0, rowCount = 0;
};

// The cell grid, and what is asked of its columns. Built once and shared by
// layoutTable() and the intrinsic width queries so both always agree.
struct TableStructure {
    float fontSize = 16.0f;
    bool collapse = false;
    Edges borderWidth{};   // the table's own computed border widths
    Edges collapseInset{}; // outer half of the collapsed edge borders
    float borderSpacingH = 0;
    float borderSpacingV = 0;

    std::vector<TableRow> rows;
    std::vector<LayoutNode*> captions;
    std::vector<RowGroup> rowGroups;
    std::vector<TableSection> sections;
    std::vector<ColInfo> colInfos;
    std::vector<LayoutNode*> colGroups; // for box assignment
    std::vector<CellInfo> cellInfos;
    // grid[r][c] points at the CellInfo occupying that slot (nullptr = empty).
    std::vector<std::vector<CellInfo*>> grid;
    size_t numRows = 0, numCols = 0;

    std::vector<TableColumn> columns; // of the automatic layout
    float captionMin = 0;             // no table is narrower than its captions
};

float cellFontSize(LayoutNode* cell, float fallback);
float getCellBorderL(LayoutNode* c, float fs);
float getCellBorderR(LayoutNode* c, float fs);
float getCellBorderT(LayoutNode* c, float fs);
float getCellBorderB(LayoutNode* c, float fs);

void cellSharedHalfBorders(const TableStructure& ts, LayoutNode* cell,
                           size_t gridRow, size_t gridCol,
                           size_t colspan, size_t rowspan,
                           float& hL, float& hR, float& hT, float& hB);

float cellPadBorderH(const TableStructure& ts, const CellInfo& ci);

TableStructure buildTableStructure(LayoutNode* node, float availableWidth,
                                   TextMetrics& metrics);

// ---- table_columns.cpp ----

// A cell of its own; any other box stands in an anonymous one.
bool isRealCell(const LayoutNode* node);

// Fills in `columns` and `captionMin`.
void measureTableColumns(TableStructure& ts, TextMetrics& metrics);

// Whether `table-layout: fixed` applies, and the columns by it.
bool usesFixedLayout(const LayoutNode* table);
std::vector<TableColumn> fixedTableColumns(const TableStructure& ts);

// What the table's content box holds beside its columns: the border spacing and
// the outer halves of collapsed borders.
float widthBesideColumns(const TableStructure& ts, const std::vector<TableColumn>& columns);

} // namespace htmlayout::layout
