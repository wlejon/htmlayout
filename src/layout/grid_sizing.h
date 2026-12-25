#pragma once
// The grid track sizing algorithm (CSS Grid 2 §12.3-12.8), for one axis.
#include "layout/grid_tracks.h"
#include <cstdint>
#include <vector>

namespace htmlayout::layout {

// An item in the axis being sized. Sizes are outer (margin box) ones.
struct TrackItem {
    int start = 0, span = 1;
    float minContent = 0, maxContent = 0;
    // The size a definite preferred size gives it, or its min size property;
    // what it is held to when its minimum is not automatic.
    float minimum = 0;
    // min-width/height: auto on a box that does not scroll and has no definite
    // preferred size: the minimum is its content's where the tracks allow.
    bool automaticMinimum = false;
    float edges = 0;     // margins, borders and padding, the least it can be
};

enum class SizeConstraint : uint8_t { None, MinContent, MaxContent };

struct TrackAxis {
    const std::vector<TrackSize>* tracks = nullptr;
    const std::vector<uint8_t>* collapsed = nullptr;   // empty auto-fit tracks, gutter and all
    float gap = 0;
    float available = -1;      // the container's content size; negative: indefinite
    float minSize = -1, maxSize = -1;   // of an indefinite container; negative: none
    SizeConstraint constraint = SizeConstraint::None;
    bool stretch = false;      // auto tracks take the space left (align-content: normal)
};

std::vector<float> sizeTracks(const TrackAxis& axis, const std::vector<TrackItem>& items);

// The gutters of the axis: one between each two tracks not collapsed.
float gutterTotal(size_t tracks, const std::vector<uint8_t>& collapsed, float gap);

} // namespace htmlayout::layout
