#pragma once
// text-box-trim (css-inline-3 §5): the room between a block's first and last
// lines' edges and the metric of its text that text-box-edge names. Internal
// to the layout library.

#include "layout/block_internal.h"
#include "layout/box.h"

namespace htmlayout::layout {

struct TextBoxTrim {
    bool start = false, end = false;
    // How far the edges trimmed to are from the baseline.
    float over = 0, under = 0;
};

// What is trimmed of `block`, a block container of lines: what it asks for
// itself, and what a block it is the first or last in-flow content of does.
TextBoxTrim textBoxTrimOf(LayoutNode* block, const StrutMetrics& strut, float fontSize, TextMetrics& metrics);

} // namespace htmlayout::layout
