#pragma once
// Pieces of block layout shared between block.cpp (the block formatting
// context), block_floats.cpp, and block_inline.cpp (a block container's inline
// formatting context). Internal to the layout library.

#include "layout/box.h"
#include <functional>
#include <utility>
#include <vector>

namespace htmlayout::layout {

// CSS2 §10.8 strut for an inline formatting context: a zero-width inline box
// with the box's own font and line-height. The font's natural box (ascent +
// descent) is distributed in the line-height by half-leading; Blink floors
// the ascent-side half (CalculateLeadingSpace) and the descent side takes the
// remainder, so an odd leading puts the extra half-pixel below the baseline.
// font-size:0 produces an empty strut — the font backend is not consulted (it
// may clamp degenerate sizes). The same numbers are an inline element's own
// contribution to the line boxes it sits on (its leaded box).
struct StrutMetrics {
    float above = 0;      // line-top to baseline when only the strut is present
    float below = 0;      // baseline to line-bottom
    float ascent = 0;     // font natural ascent (no leading)
    float descent = 0;    // font natural descent (no leading)
    float xHeight = 0;    // for vertical-align: middle
    float lineHeight = 0; // used line-height
};

StrutMetrics computeStrut(const LayoutNode* node, float fontSize,
                          TextMetrics& metrics);
StrutMetrics computeStrut(const std::string& family, const std::string& weight,
                          const std::string& lineHeight, float fontSize, TextMetrics& metrics);

// Inline space an inside list marker (list-style-position: inside) occupies
// at the start of the list item's first line.
float insideMarkerInlineSize(LayoutNode* node, float fontSize, TextMetrics& metrics);

// The inline formatting context of a block container whose in-flow children
// are all inline-level: breaks them into line boxes `childAvailable` wide,
// places every item, records the block's line boxes and baseline, and
// advances `cursorY` past the last line. See block_inline.cpp.
void layoutBlockInlineContent(LayoutNode* node, float childAvailable, float fontSize,
                              TextMetrics& metrics, float& cursorY);

// How a block formatting context hands an anonymous inline run (the inline
// children between two block-level ones) to the same line builder.
struct InlineRunEnv {
    // The run's children, in order; null means all of the block's children.
    const std::vector<LayoutNode*>* children = nullptr;
    // The float-free band [left, right) at a line top `y` for a line about
    // `h` tall, in the block's content coordinates. Null: [0, childAvailable).
    std::function<std::pair<float, float>(float y, float h)> band;
    // Where the next of the floats beside y ends; -1 where none is.
    std::function<float(float y)> floatsEnd;
    // Places a float met inside the run with its margin-box top at `y`.
    std::function<void(LayoutNode* flt, float y)> placeFloat;
    // Called once, before the first line, when the run produces a line box
    // (a line box resolves the pending collapsed margin above it).
    std::function<void()> beforeLines;
    // The run holds the block's first formatted line: text-indent and an
    // inside list marker apply to it.
    bool firstFormattedLine = true;
    // Nothing in the block's flow comes before the run: ::first-letter and
    // ::first-line apply to it.
    bool startsBlock = true;
    // Takes the margin box of a floated ::first-letter into the formatting
    // context's floats. Null: the run keeps its lines clear of it by itself.
    std::function<void(const Rect& marginBox, bool isLeft)> addFloat;
    // An anonymous run: lines holding nothing are not placed, and the block's
    // baseline is left to its formatting context.
    bool anonymous = false;
};

void layoutInlineRun(LayoutNode* node, float childAvailable, float fontSize,
                     TextMetrics& metrics, float& cursorY, const InlineRunEnv& env);

using BlockFloatRect = FloatRect;

// Tells a child that is about to be laid out which of the floats reach below
// its top, its border box standing at (x, y). Others than it was last laid out
// with make it a child to lay out again.
void setFloatsBeside(LayoutNode* child, const std::vector<FloatRect>& floats, float x, float y);

std::pair<float, float> blockAvailableAtY(const std::vector<BlockFloatRect>& floats,
                                          float childAvailable, float y, float h);

// Where the first to end of the floats at y does; -1 where none is.
float nextFloatEnd(const std::vector<BlockFloatRect>& floats, float y, float h);

// Lays out a child that keeps clear of the floats as a whole (one that contains
// its own, a table, a replaced box) at y or below the floats it has no room
// beside, and returns where its border box starts. Its margins and percentages
// are of the whole width; an auto width is what the floats leave.
float layoutBesideFloats(LayoutNode* child, const std::vector<BlockFloatRect>& floats, float childAvailable,
                         TextMetrics& metrics, float& y);

// Whether justify-self, or the parent's justify-items, places an in-flow block
// across its container (CSS Box Alignment §6.1.1); and the width it then has
// where its own is auto, its contents': negative where it is not.
bool alignsAcross(const LayoutNode* child, const LayoutNode* parent);
float fitAcross(LayoutNode* child, float room, float fontSize, TextMetrics& metrics);

// Before a box whose height its container does not decide is laid out: on a
// repeat visit in a pass its box still holds the last visit's answer (a measure
// at another width, when an outer grid or flex sized the container first), which
// layoutNode would take for the container's decision. So that is cleared, unless
// that visit was asked this very question: then the box holds its answer.
void askAfresh(LayoutNode* child, float available);

// Whether a block's height is its contents' to give.
bool isAutoOrIndefinite(LayoutNode* node);

// An in-flow child's baselines are the block's: its first one the first of
// them, its last one the last. `y` is where its content is, before any shift of
// position: relative.
void takeBaselines(LayoutNode* node, const LayoutNode* child, float y);

void placeBlockFloat(LayoutNode* child, float atY, float childAvailable, float fontSize,
                     TextMetrics& metrics, std::vector<BlockFloatRect>& floats);

// The margins a box has in a flow, those inside it that go out through its top
// and bottom collapsed into them.
inline float flowMarginTop(const LayoutBox& b) {
    MarginStrut m = b.marginsAtTop;
    m.add(b.margin.top);
    return m.sum();
}
inline float flowMarginBottom(const LayoutBox& b) {
    MarginStrut m = b.marginsAtBottom;
    m.add(b.margin.bottom);
    return m.sum();
}

// A fieldset's legend, which is no item of its flex or grid.
LayoutNode* fieldsetLegendOf(LayoutNode* node);
LayoutNode* layoutFieldsetLegend(LayoutNode* node, float childAvailable,
                                 TextMetrics& metrics, float& cursorY);

} // namespace htmlayout::layout
