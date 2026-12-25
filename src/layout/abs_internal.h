#pragma once
// The absolute pass's parts that anchor_place.cpp uses too: a containing block,
// one box laid out against it, and the walk that finds the boxes.
#include "layout/box.h"
#include <vector>

namespace htmlayout::layout {

// The containing block of an absolute or fixed box: its padding box, in the
// space of layout's plain sums (every ancestor's content origin added up). A
// null node is the viewport.
struct AbsoluteBlock {
    LayoutNode* node = nullptr;
    float x = 0, y = 0, width = 0, height = 0;
};
AbsoluteBlock absoluteBlockOf(LayoutNode* child, bool fixed, const Viewport& viewport);

// A node's content origin in the same space.
struct Offset { float x, y; };
Offset computeAbsolutePosition(LayoutNode* node);

// Lay `child` out against `cb` and put it there. shrinkX and shrinkY keep an
// `auto` size its content's between two offsets, where it would stretch.
void layoutAbsoluteChild(LayoutNode* child, const AbsoluteBlock& cb, TextMetrics& metrics,
                         bool shrinkX = false, bool shrinkY = false);

// Where a laid-out child of a flex or grid container has its margin edge, in the
// container's content box, when its offsets are auto (static_align.cpp). False,
// and nothing written, for a child of any other box.
bool staticInContainer(const LayoutNode* child, float& x, float& y);

// Lay out every absolute and fixed box under `node`. One held by an anchor is
// left, with all in it, for layoutAnchoredBoxes(), and added to `anchored`.
// Returns whether any positioned box is below `node`.
bool layoutAbsoluteElementsRecursive(LayoutNode* node, const Viewport& viewport,
                                     TextMetrics& metrics, std::vector<LayoutNode*>& anchored);

// ---- anchor_place.cpp ----

// Does this absolute or fixed box's position come of an anchor, or have options to try?
bool isAnchored(const LayoutNode* child);

// The anchored boxes the walk left, each after the anchors it hangs on.
void layoutAnchoredBoxes(LayoutNode* root, const Viewport& viewport, TextMetrics& metrics,
                         std::vector<LayoutNode*>& pending);

}  // namespace htmlayout::layout
