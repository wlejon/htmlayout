#pragma once
// Which boxes clip, and which hold fixed boxes.
#include "layout/box.h"

namespace htmlayout::layout {

// Does this element's own `overflow` ask for clipping, ignoring who the clip
// ultimately belongs to?
bool overflowStyleClips(const LayoutNode* node);

// Does this element clip descendants' hit testing to its border box?
// Matches the overflow-clipping rules used at paint time.
bool clipsHitTesting(const LayoutNode* node);
// Whether its position is any but static.
bool isPositionedNode(const LayoutNode* node);

// Is this element the containing block of its fixed-position descendants?
bool establishesFixedContainingBlock(const LayoutNode* node);

}  // namespace htmlayout::layout
