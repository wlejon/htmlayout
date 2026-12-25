#pragma once
// What a grid container's layout came to: its lines, the sizes of its tracks
// and the names of both. The absolute pass finds a grid area by it, and
// getComputedStyle's grid-template-rows and -columns are written from it.
#include <string>
#include <unordered_map>
#include <vector>

namespace htmlayout::layout {

// A named area of grid-template-areas, as 0-based lines of the explicit grid.
struct GridArea {
    int rowStart = 0, colStart = 0, rowEnd = 0, colEnd = 0;
};
using GridAreas = std::unordered_map<std::string, GridArea>;

struct GridUsedAxis {
    std::vector<float> sizes;       // every track, the implicit ones too
    std::vector<float> starts;      // where each begins in the content box
    std::vector<std::vector<std::string>> names;   // of the explicit lines
    int explicitStart = 0;          // implicit tracks before the first line
    int explicitCount = 0;          // tracks of the template and the areas
    int templateCount = 0;          // tracks of the template alone
};

struct GridUsed {
    GridUsedAxis columns, rows;
    GridAreas areas;
    bool rtl = false;               // the columns run from the right
};

} // namespace htmlayout::layout
