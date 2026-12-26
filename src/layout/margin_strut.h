#pragma once
// The margins that adjoin at one place in a block's flow (CSS2 §8.3.1). Any
// number collapse into one: the largest of the positive ones less the largest
// of the negative ones, so both are kept until the place is settled.

#include <algorithm>

namespace htmlayout::layout {

struct MarginStrut {
    float positive = 0.0f, negative = 0.0f;

    void add(float margin) {
        positive = std::max(positive, margin);
        negative = std::min(negative, margin);
    }
    void add(const MarginStrut& o) {
        positive = std::max(positive, o.positive);
        negative = std::min(negative, o.negative);
    }
    float sum() const { return positive + negative; }
    bool operator==(const MarginStrut&) const = default;
};

// Where a block's flow stands between two of its children: `cursor` is the
// bottom edge of what is placed, and `margins` those that adjoin below it.
// While nothing holds the top of the block (`open`), they are the block's own
// top margin's too, and go out through it: the place they will settle is the
// block's top itself, so what is met meanwhile stands at 0.
struct BlockFlow {
    float cursor = 0.0f;
    MarginStrut margins;
    bool open = false;
    // An empty box that a clear moved is the last: its margins do not reach
    // the block's bottom.
    bool cleared = false;

    float next() const { return open ? 0.0f : cursor + margins.sum(); }
    bool operator==(const BlockFlow&) const = default;
};

}  // namespace htmlayout::layout
