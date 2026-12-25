#pragma once
#include "layout/box.h"
#include "layout/style_props.h"
#include <string>

namespace htmlayout::layout {

// width / height of an `aspect-ratio` value ("16 / 9", "1.5", "auto 16/9"), or
// -1 when it names none.
float parseAspectRatio(const std::string& value);

// A content height held within the box's min-height and max-height, which name
// the border box under box-sizing: border-box. A percentage of a height that
// is not known counts as none. The box's padding and border are resolved.
float clampContentHeight(const LayoutNode* node, float height, float fontSize);

// The content box a replaced element with an aspect ratio takes (CSS 2.1
// §10.3.2, §10.6.2 and the table of §10.4): each of width and height that is
// auto follows the other through the ratio, and where both are, a limit on one
// scales the other. `overrideContentWidth` stands for the width when a parent
// has set it. The box's padding and border are resolved. False, and nothing
// written, for any other box.
struct ReplacedSize { float width = 0, height = 0; };
bool replacedSize(const LayoutNode* node, float availableWidth, float fontSize, ReplacedSize& out);

// The width over height a replaced element with a ratio keeps, 0 for any other
// box.
float replacedRatio(const LayoutNode* node);

// Whether a replaced element's size in one axis depends on a percentage of its
// container's, by its size or max-size property. Such a box adds nothing to
// its container's min-content size (CSS Sizing §5.2.2).
bool isCompressible(const LayoutNode* node, Prop size, Prop maxSize);

// The content width of a replaced element whose width is auto, as its
// ancestors' intrinsic sizes see it: `natural`, held by the min-height and
// max-height that are lengths through the ratio.
float replacedAutoWidth(const LayoutNode* node, float natural, float fontSize);

} // namespace htmlayout::layout
