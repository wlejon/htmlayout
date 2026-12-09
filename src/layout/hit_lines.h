#pragma once
#include "layout/box.h"

namespace htmlayout::layout {

// Whether a point inside `node`'s border box is on the node itself. An inline
// box or text wrapped over several lines has one box around them all, which
// also covers the neighbours it shares its first and last line with: only its
// own part of each line is it. Any other node fills its box, and answers true.
//
// (offsetX, offsetY) is the parent's content origin and (absX, absY) the
// node's own, in the space of the point, as hitTest() accumulates them.
bool onOwnLines(const LayoutNode* node, float x, float y,
                float offsetX, float offsetY, float absX, float absY);

} // namespace htmlayout::layout
