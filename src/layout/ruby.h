#pragma once
// Ruby (css-ruby-1): <rt> beside the text before it in its <ruby>. The base is
// the line items since the last annotation; the annotation follows them as an
// item without a width, placed over or under them once the line is. One between
// characters (ruby-position: inter-character) is an item like any other, to the
// right of its base. Internal to the layout library.

#include "layout/block_inline_items.h"
#include <cstddef>
#include <vector>

namespace htmlayout::layout {

// A `display: ruby-text` child of a `display: ruby` parent.
bool isRubyText(const LayoutNode* node, const LayoutNode* parent);
// Whether such a child stands to the right of its base, its lines going down.
bool isBesideBase(const LayoutNode* rubyText);

namespace ifc {

// Lays `rt` out as the annotation of items [base, end), pair number `id`, and
// adds its item.
void addRubyText(std::vector<IFCItem>& items, size_t base, LayoutNode* rt, const InlineCtx& c, int id,
                 float available, TextMetrics& metrics);

// The items from `start` on are all of the <ruby> `c` is of: gives bases that
// are narrower than their annotations the room, each its own or, where
// ruby-merge has them share it, all together.
void finishRuby(std::vector<IFCItem>& items, size_t start, const InlineCtx& c);

// Lets annotations stand over the text beside their bases (ruby-overhang), by
// half their font size at most: IFCItem::joinW of the base and of what follows
// it. For lines from left to right. False when none does.
bool overhangRubies(std::vector<IFCItem>& items);

// Puts the annotations of the placed line of items [start, end) beside their bases.
void placeRubyText(std::vector<IFCItem>& items, size_t start, size_t end);

} // namespace ifc
} // namespace htmlayout::layout
