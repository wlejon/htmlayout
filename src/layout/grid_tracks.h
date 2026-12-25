#pragma once
// grid-template-rows, -columns and -areas, read into tracks, named lines and
// named areas.
#include "layout/box.h"
#include "layout/grid_used.h"
#include <cstdint>
#include <string>
#include <vector>

namespace htmlayout::layout {

float resolveDim(const std::string& value, float available, float fontSize);

struct TrackBreadth {
    enum class Kind : uint8_t { Length, Fr, Auto, MinContent, MaxContent };
    Kind kind = Kind::Auto;
    float value = 0;         // px, or the flex factor
};

struct TrackSize {
    TrackBreadth min, max;
    float fitLimit = -1;     // fit-content()'s argument: the most `max: auto` grows to
};

// The room a repeat(auto-fill | auto-fit) fills: a definite or maximum size,
// else a minimum one, which it has to reach. Negative: none.
struct RepeatRoom {
    float most = -1, least = -1;
};

struct ParsedTracks {
    std::vector<TrackSize> tracks;
    std::vector<std::vector<std::string>> names;   // of each line: tracks.size() + 1
    int autoBegin = -1, autoEnd = -1;              // the tracks of an auto-fit repeat
    bool percent = false;                          // some track is a percentage
};

// `available` resolves percentages; negative is indefinite, which makes them auto.
ParsedTracks parseTracks(const std::string& value, float available, float fontSize, float gap, RepeatRoom room);

// The rows and columns of a valid grid-template-areas; no areas for another.
struct ParsedAreas {
    GridAreas areas;
    int rows = 0, columns = 0;
};
ParsedAreas parseAreas(const std::string& value);

} // namespace htmlayout::layout
