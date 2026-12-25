#pragma once
// Grid placement: grid-row-start and its three fellows to lines (CSS Grid 2
// §8.3), items with no place of their own to the holes left (§8.5), and the
// grid area an absolutely positioned box is placed in (§9.1).
#include "layout/grid_tracks.h"
#include "layout/grid_used.h"
#include <string>
#include <vector>

namespace htmlayout::layout {

inline constexpr int kMaxGridLine = 10000;

// The lines of one axis of the explicit grid, 0-based.
struct GridLines {
    const std::vector<std::vector<std::string>>* names = nullptr;
    const GridAreas* areas = nullptr;
    int count = 0;           // explicit tracks: the last line's index
    bool columns = false;
};

// Where an item goes on one axis: lines may be negative, before the explicit
// grid. Not placed: only its span is known.
struct AxisPlace {
    bool placed = false;
    int start = 0, span = 1;
};
AxisPlace resolvePlacement(const std::string& start, const std::string& end, const GridLines& lines);

// The four placement values of a box. The cascade gives the longhands; a style
// map filled by hand may hold grid-area, grid-row or grid-column themselves.
struct PlacementValues { std::string rowStart, rowEnd, colStart, colEnd; };
PlacementValues placementValues(const LayoutNode* node);

struct PlacedItem { AxisPlace row, col; };

// Places the items (§8.5) and moves the whole so that the first track is 0.
// `rowOffset` and `colOffset` are the implicit tracks this put before the
// explicit grid; `rows` and `cols` come in as its size and go out as the grid's.
void autoPlace(std::vector<PlacedItem>& items, bool columnFlow, bool dense,
               int& rows, int& cols, int& rowOffset, int& colOffset);

// The rectangle, in the grid container's padding box, that an absolutely
// positioned box is placed against: an `auto` line, or one that is not in the
// grid, is the padding edge.
Rect gridAreaOf(const LayoutNode* child, const LayoutBox& grid, const GridUsed& used);

} // namespace htmlayout::layout
