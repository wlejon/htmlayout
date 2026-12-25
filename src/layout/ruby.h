#pragma once
// Ruby (css-ruby-1): <rt> beside the text before it in its <ruby>. The base is
// the line items since the last annotation; the annotation follows them as an
// item without a width, placed over or under them once the line is. Internal
// to the layout library.

#include "layout/block_inline_items.h"
#include <cstddef>
#include <vector>

namespace htmlayout::layout {

// A `display: ruby-text` child of a `display: ruby` parent.
bool isRubyText(const LayoutNode* node, const LayoutNode* parent);

namespace ifc {

// Lays `rt` out as the annotation of items [base, end), pair number `id`, and
// adds its item. A base narrower than its annotation is given the room.
void addRubyText(std::vector<IFCItem>& items, size_t base, LayoutNode* rt, const InlineCtx& c, int id,
                 float available, TextMetrics& metrics);

// Puts the annotations of the placed line of items [start, end) beside their bases.
void placeRubyText(std::vector<IFCItem>& items, size_t start, size_t end);

} // namespace ifc
} // namespace htmlayout::layout
