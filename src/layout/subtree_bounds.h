#pragma once
#include "layout/box.h"

namespace htmlayout::layout {

// Works out `node`'s and its descendants' bounds (subtree_bounds.cpp), and
// returns its hitBounds.
Rect computeSubtreeHitBounds(LayoutNode* node, bool contentsKept);

}  // namespace htmlayout::layout
