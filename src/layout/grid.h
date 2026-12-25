#pragma once
#include "layout/box.h"

namespace htmlayout::layout {

// CSS Grid layout formatting context.
void layoutGrid(LayoutNode* node, float availableWidth, TextMetrics& metrics);

// The min-content or max-content inline size of a grid container's content
// box: its columns sized under that constraint, and the gutters between them.
float gridIntrinsicWidth(LayoutNode* node, TextMetrics& metrics, bool max);

} // namespace htmlayout::layout
