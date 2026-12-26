#pragma once

namespace htmlayout::layout {

// The margin box of a float, about the content origin of the block it is told
// to. shapeR >= 0 carries a shape-outside: circle() exclusion (center cx/cy,
// radius r).
struct FloatRect {
    float x = 0, y = 0, width = 0, height = 0;
    bool isLeft = true;
    float shapeCx = 0, shapeCy = 0, shapeR = -1.0f;

    FloatRect moved(float dx, float dy) const {
        return {x + dx, y + dy, width, height, isLeft, shapeCx + dx, shapeCy + dy, shapeR};
    }
    bool operator==(const FloatRect&) const = default;
};

}  // namespace htmlayout::layout
