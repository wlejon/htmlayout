#pragma once
#include "layout/box.h"
#include <string>

namespace htmlayout::layout {

inline bool isTableDisplay(const std::string& d) { return d == "table" || d == "inline-table"; }

// A table's padding and its border beside its content box, which holds the
// outer halves of collapsed borders; a table of those has no padding.
struct TableEdges { Edges padding, border; };
TableEdges tableEdges(const LayoutNode* table, float basis, float fontSize);

// Those halves: what the content box of a table with collapsed borders has
// beside a width or height set for its contents. Nothing for any other.
Edges collapsedInset(LayoutNode* table);

// Table formatting context: lays out children as table rows/cells.
void layoutTable(LayoutNode* node, float availableWidth, TextMetrics& metrics);

// Intrinsic min/max widths of a table's content box per CSS2 §17.5.2.2:
// column min/max sums + border-spacing (+ the collapsed outer half-borders
// in border-collapse mode, which live inside the table's content width).
// Excludes the table's own padding/border/margin. Runs the same column
// algorithm layoutTable() uses, so the two always agree.
void computeTableIntrinsicWidths(LayoutNode* node, TextMetrics& metrics,
                                 float& minWidth, float& maxWidth);

} // namespace htmlayout::layout
