#pragma once
#include "layout/box.h"

namespace htmlayout::layout {

// Works out `node`'s and its descendants' bounds (subtree_bounds.cpp), and
// returns its hitBounds.
Rect computeSubtreeHitBounds(LayoutNode* node, bool contentsKept);

// Whether the box scrolls to the left, and up, from where it rests: its lines
// or what stacks in it run that way, by its direction, its writing mode, or a
// flex-direction or flex-wrap that is reversed.
struct ScrollsBack { bool left = false, up = false; };
ScrollsBack scrollsBack(const LayoutNode* node);

// Where an in-flow child of `node`, which scrolls back so, begins in its
// content: its margin box by the margins it sets, for one too wide for its
// place has been given another on that side.
void startOfMarginBox(const LayoutNode* node, ScrollsBack back, const LayoutNode* child, float& x, float& y);

}  // namespace htmlayout::layout
