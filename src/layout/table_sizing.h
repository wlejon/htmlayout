#pragma once
#include <cstddef>
#include <span>
#include <vector>

namespace htmlayout::layout {

// The sums of table layout (css-tables-3), apart from any node: how a width is
// shared out over columns, how a height is shared out over rows and row
// groups, and where the tracks end up.

// What the cells of a column, and its <col>, ask of it. Widths are border-box.
struct TableColumn {
    float min = 0.0f;
    float max = 0.0f;         // of a constrained column, the width it was given
    float percent = -1.0f;    // fraction of the columns' width; negative: none
    bool constrained = false; // given a length
    bool merged = false;      // no cell starts in it: no width and no spacing
};

// The widths of the columns when they have `width` between them. Never less
// than the minimums. In turn, as the width allows: the percentages are met,
// the given lengths, the rest reaches its max-content; what is left over goes
// to columns without a width of their own, then to those with a length, then
// to those with a percentage. `growConstrained` false keeps the given lengths.
std::vector<float> shareColumnWidth(std::span<const TableColumn> columns, float width, bool growConstrained = true);

// Raises the spanned columns' minimum and maximum so that a cell over all of
// them fits. The widths are the cell's less the border spacing it covers.
// Cells are to be taken in the order of their first column, shorter spans first.
void fitSpanningCell(std::span<TableColumn> columns, float cellMin, float cellMax, bool cellConstrained);

// Gives what a spanning cell's percentage has over the spanned columns' own to
// those that have none.
void fitSpanningPercent(std::span<TableColumn> columns, float percent);

// Percentages past 100% in total: the later ones are cut (automatic layout), or
// all are scaled down (fixed layout).
void limitColumnPercents(std::span<TableColumn> columns, bool fixedLayout);

float columnsMinWidth(std::span<const TableColumn> columns);
float columnsMaxWidth(std::span<const TableColumn> columns);

// The width at which every column has its max-content width and the percentages
// are true as well; kUnboundedTableWidth when there is none.
inline constexpr float kUnboundedTableWidth = 1.0e6f;
float columnsPercentWidth(std::span<const TableColumn> columns);

struct TableRowMeasure {
    float height = 0.0f;
    float percent = -1.0f;    // fraction of the group's height; negative: none
    bool constrained = false; // it or a cell of it was given a length
    bool startsSpan = false;  // a cell spanning several rows starts here
};

// Adds `extra` to the rows of a group or table that is higher than they are.
// Percentages are of `groupHeight`.
void shareRowHeight(std::span<TableRowMeasure> rows, float extra, float groupHeight);

// Adds the height a cell starting in the first of these rows, and spanning all
// of them, needs beyond theirs.
void shareSpanHeight(std::span<TableRowMeasure> rows, float extra);

struct TableSectionMeasure {
    float height = 0.0f;
    float percent = -1.0f;    // fraction of the table's height; negative: none
    bool constrained = false; // it was given a length, or each of its rows was
    bool body = true;         // not a header or footer group
};

// Adds `extra` to the row groups of a table that is higher than they are.
// Percentages are of `tableHeight`.
void shareSectionHeight(std::span<TableSectionMeasure> sections, float extra, float tableHeight);

struct TableTrack {
    float size = 0.0f;
    bool absent = false; // merged or collapsed: takes neither size nor spacing
};

// The start of each track, with `spacing` before the first, between and after
// the last. `reverse` puts the first track at the far end. `end` receives where
// the last spacing ends (`start` when no track is there).
std::vector<float> placeTableTracks(std::span<const TableTrack> tracks, float spacing, float start, bool reverse, float& end);

// The extent of a cell over these tracks, with the spacing between them.
float spannedTrackSize(std::span<const TableTrack> tracks, float spacing);

} // namespace htmlayout::layout
