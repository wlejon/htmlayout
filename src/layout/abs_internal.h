#pragma once
// The absolute pass's parts that anchor_place.cpp uses too: a containing block,
// one box laid out against it, and the walk that finds the boxes.
#include "css/anchor.h"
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

// The axes on which the caller aligns the box between its offsets itself: an
// `auto` size there is its content's, where it would stretch.
struct AlignedAxes { bool x = false, y = false; };

// Lay `child` out against `cb` and put it there, by its own justify-self and
// align-self unless `byCaller` says that is done elsewhere.
void layoutAbsoluteChild(LayoutNode* child, const AbsoluteBlock& cb, TextMetrics& metrics,
                         const AlignedAxes* byCaller = nullptr);

// One axis of a box between two offsets, on any one scale: what the offsets
// leave, the containing block round it, and where the start side is.
struct AlignedSpan {
    float lo = 0, hi = 0;
    float blockLo = 0, blockHi = 0;
    float anchorMid = 0;
    bool endFirst = false;   // the start side is the high one
};
// Where in it a margin box of this size starts: its alignment, held inside the
// containing block (css-align-3 §4.4).
float placeAligned(const css::SelfAlignment& align, const AlignedSpan& span, float boxSize);

// Where a laid-out child of a flex or grid container has its margin edge, in the
// container's content box, when its offsets are auto (static_align.cpp): both in
// the terms of the container's flow, as is the room its margin box leaves there.
// False, and nothing written, for a child of any other box.
bool staticInContainer(const LayoutNode* child, float freeX, float freeY, float& x, float& y);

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
