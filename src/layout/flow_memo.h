#pragma once
// What a long run of block children remembers of its last layout, one compact
// entry per child, so that a change to one of them is answered from these
// entries and not from the children's boxes. Kept on the container
// (LayoutNode::flowMemo) and worked by long_flow.cpp.
#include "layout/margin_strut.h"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

namespace htmlayout::layout {

struct LayoutNode;

// A box grown point by point; empty until something is added.
struct FlowExtents {
    static constexpr float kInf = std::numeric_limits<float>::infinity();
    float minX = kInf, minY = kInf, maxX = -kInf, maxY = -kInf;

    bool empty() const { return maxX < minX; }
    void add(float x0, float y0, float x1, float y1) {
        minX = std::min(minX, x0);
        minY = std::min(minY, y0);
        maxX = std::max(maxX, x1);
        maxY = std::max(maxY, y1);
    }
    void add(const FlowExtents& o) {
        if (!o.empty()) add(o.minX, o.minY, o.maxX, o.maxY);
    }
};

// What a child, or a run of them, adds to its parent's bounds.
struct FlowReach {
    FlowExtents grow;      // hitBounds
    FlowExtents scroll;    // scrollBounds
    float right = 0.0f;    // how far right the flow itself reaches: margin boxes and lines
    float spill = 0.0f;    // how far right what sticks out of it does, padding or not
    float left = 0.0f;     // where its margin boxes and lines begin, when left of the box

    void add(const FlowReach& o) {
        grow.add(o.grow);
        scroll.add(o.scroll);
        right = std::max(right, o.right);
        spill = std::max(spill, o.spill);
        left = std::min(left, o.left);
    }
};

struct FlowEntry {
    enum class Kind : uint8_t {
        Block,    // takes room in the flow
        Empty,    // its margins collapse through it
        Hidden,   // display: none
        Out,      // absolute or fixed
        Blank,    // white space between blocks
    };
    enum Flag : uint8_t {
        kFresh = 1,      // laid out, cleared or new since its bounds were last folded in
        kMoved = 2,      // only its place changed
        kEscapes = 4,    // an out-of-flow box in it looks for its containing block above
        kStacked = 8,    // positioned, or with a z-index
    };

    const LayoutNode* node = nullptr;   // compared, never followed: it may be gone
    Kind kind = Kind::Blank;
    uint8_t flags = 0;
    int8_t positioned = 0;              // LayoutNode::subtreeHasPositioned's codes, the child itself included
    // The flow as it stood on reaching this child.
    BlockFlow in;
    // What the child does to it: the margins at its top, and at its bottom.
    MarginStrut above, below;
    float padTop = 0.0f, borderTop = 0.0f, advance = 0.0f, relY = 0.0f;
    // Its content's top.
    float y = 0.0f;
    FlowReach reach;
};

struct FlowMemo {
    static constexpr size_t kChunk = 64;

    // The inputs the children were measured under.
    float childAvailable = 0.0f, childAvailableHeight = 0.0f, viewportHeight = 0.0f, fontSize = 0.0f;
    bool topHeld = false;
    bool valid = false;         // the entries describe the children's boxes
    bool selfDirty = true;      // the container itself changed, or its child list did
    bool textsKept = false;     // this claim left the text children's boxes alone

    std::vector<FlowEntry> entries;
    BlockFlow end;
    MarginStrut atTop;          // those that settled the container's top, where the flow began open

    std::vector<uint32_t> dirty;       // children marked since the last layout
    std::vector<uint32_t> hitDirty;    // children whose bounds alone were marked

    // Of the pass `pass`: what the flow changed and the later passes have yet to see.
    uint32_t pass = 0;
    std::vector<uint32_t> fresh, moved;

    // The absolute pass's: the children it has to look at every time.
    bool posKnown = false;
    std::vector<uint32_t> loose;       // sorted
    uint32_t contained = 0;            // children whose positioned boxes are all held inside them

    // The hit bounds pass's.
    bool hitsKnown = false;
    uint32_t escapes = 0, stacked = 0;
    std::vector<FlowReach> chunks;     // kChunk children each
    std::vector<uint32_t> visited;     // the children it looked at in `visitedPass`, sorted
    uint32_t visitedPass = 0;
    bool visitedAll = false;
};

}  // namespace htmlayout::layout
