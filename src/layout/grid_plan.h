#pragma once
// A grid container before any track has a size: its items, where each goes and
// the tracks of both axes. Layout and the container's own intrinsic widths
// both start from it.
#include "layout/grid_place.h"
#include "layout/grid_sizing.h"
#include <string>
#include <vector>

namespace htmlayout::layout {

// An alignment value's position keyword, `safe` taken off it.
struct Alignment {
    std::string at;
    bool safe = false;
};
Alignment parseAlignment(const std::string& value);

// How far into `free` space the keyword puts a box or a group of tracks;
// `flip` where left is the end side.
float alignedOffset(const Alignment& a, float free, bool flip);

struct GridItem {
    LayoutNode* node = nullptr;
    PlacedItem place;
    Alignment justify, align;    // "stretch" where it stretches; "start" beside an auto margin
    bool text = false;           // an anonymous item: a text node of the container's own
    bool fresh = false;          // laid out by this visit of the container
    float textW = 0, textMin = 0;   // its one line, and its widest word
    float rowWidth = -1;         // the content width its ratio gives it from its rows, once they are known
    float shim = 0;              // what baseline alignment puts above it
    bool baseline() const { return align.at == "baseline"; }
};

struct GridPlan {
    std::vector<GridItem> items;             // in order-modified document order
    std::vector<LayoutNode*> outOfFlow, hidden;
    std::vector<TrackSize> columns, rows;    // the implicit ones too
    std::vector<uint8_t> emptyColumns, emptyRows;   // collapsed auto-fit tracks
    GridUsed used;                           // all but sizes and starts
    bool percentRows = false;
};

struct GridRoom {
    float width = -1, height = -1;           // the content box, negative: indefinite
    RepeatRoom columns, rows;
    float columnGap = 0, rowGap = 0;
};

GridPlan planGrid(LayoutNode* node, float fontSize, const GridRoom& room, TextMetrics& metrics);

// The items' contributions to the columns.
std::vector<TrackItem> columnItems(const GridPlan& plan, float fontSize, TextMetrics& metrics);

} // namespace htmlayout::layout
