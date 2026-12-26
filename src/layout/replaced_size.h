#pragma once
#include "layout/box.h"
#include "layout/style_props.h"
#include <string>

namespace htmlayout::layout {

// width / height of an `aspect-ratio` value ("16 / 9", "1.5", "auto 16/9"), or
// -1 when it names none.
float parseAspectRatio(const std::string& value);

// The ratio a box keeps between its width and its height where one of them is
// auto (CSS Sizing 4 §5.1): its aspect-ratio, or a replaced element's own. It
// is of the border box under box-sizing: border-box, unless it is an `auto`
// one. False where there is none, as in a table's parts and inline boxes.
struct PreferredRatio {
    float value = 0;
    bool ofBorderBox = false;
    explicit operator bool() const { return value > 0.0f; }
    // One content size from the other, `edges` being padding and border.
    float width(float height, float edgesH, float edgesV) const;
    float height(float width, float edgesH, float edgesV) const;
};
PreferredRatio preferredRatio(const LayoutNode* node);

// Whether the box scrolls: `overflow` other than visible and clip, on either
// axis, for the other then computes to auto.
bool isScrollContainer(const LayoutNode* node);

// Whether the box stands on its bottom margin edge whatever lines are in it: a
// block that scrolls (CSS2 §10.8.1). A flex or grid container or a table that
// does keeps its contents' baseline.
bool standsOnItsEdge(const LayoutNode* node);

// Whether the box is no smaller than its contents on the axis its ratio gives
// (CSS Sizing 4 §5.3): the min property is auto and it does not scroll.
bool hasAutomaticMinimum(const LayoutNode* node, Prop minSize);
// An auto content width with its height's limits carried over through its
// aspect-ratio, where it has one and the height is auto too (CSS Sizing 4 §5.1).
// Without `percentages` those among them count as none.
float ratioHeldWidth(const LayoutNode* node, float width, float edgesH, float edgesV, float fontSize, bool percentages = true);

// The content width a box that is not replaced takes from its height through
// its ratio, or -1 where it has no ratio or no definite height. `percentages`
// says that node->availableHeight is known; without it they count as auto.
float ratioContentWidth(const LayoutNode* node, float edgesH, float edgesV, bool percentages, float fontSize);

// The same as the used value of `width: auto`, no less than the automatic
// minimum. The box's own min-width and max-width are the caller's.
float ratioAutoWidth(LayoutNode* node, float edgesH, float edgesV, float fontSize, TextMetrics& metrics);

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
