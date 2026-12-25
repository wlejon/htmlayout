#pragma once
// Mathematical layout (MathML Core): a <math> element and everything under it.

#include "layout/box.h"

namespace htmlayout::layout::math {

// Whether layoutMath() lays the node out whole: a <math>, or an element of
// MathML in a box of some other kind, whose `display` is one of mathematics.
bool isMathRoot(const LayoutNode* node);

// The formatting context of a <math> element: its box and every box below it.
// Inline math has its content's width and its baseline (LayoutBox::
// baselineOffset); block math fills the available width with its content
// centred.
void layoutMath(LayoutNode* node, float availableWidth, TextMetrics& metrics);

// The width of its content, which never wraps.
float mathContentWidth(LayoutNode* node, TextMetrics& metrics);

}  // namespace htmlayout::layout::math
