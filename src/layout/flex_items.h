#pragma once
#include "layout/box.h"
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::layout {

struct FlexItem {
    LayoutNode* node = nullptr;
    float flexGrow = 0;
    float flexShrink = 1;
    float flexBasis = -1;      // resolved basis (px), -1 = auto
    float baseMain = 0;        // flex base size (outer, before min/max clamp)
    float hypotheticalMain = 0; // base size clamped by min/max
    float minMain = 0;
    float maxMain = -1;
    float crossSize = 0;
    int order = 0;
    bool frozen = false;
    float finalMain = 0;
    // Column flex only: the minimum is of the contents (min-height: auto without
    // scrolling, or a keyword), whose height is known once the item is laid out:
    // settled by measureFlexItems where that measures it, else by
    // raiseColumnMinimums.
    bool colAutoMinPending = false;
    // Row flex only: the item was laid out with its stretched height preset
    // (a single line in a container of definite height), so its contents
    // already fill the line and the stretch needs no second layout.
    bool preStretched = false;
    float edgesH = 0, edgesV = 0;   // padding and border, both sides
    // The most an automatic minimum can be, the size the item sets; -1 = any.
    float minCap = -1.0f;
    // Column flex only: flex-basis asks for the contents' height though the
    // item sets one, and the content width it is fitted to (-1: its own).
    bool contentBasis = false;
    float columnWidth = -1.0f;
    // Column flex only: it is as high as its contents make it, in a column that
    // is too, so percentages inside it have no height to be of.
    bool asContents = false;
};

struct FlexLine {
    std::vector<FlexItem*> items;
    float mainSize = 0;
    float crossSize = 0;
    // How far its baseline-aligned items reach before and after the baseline
    // they share, which for a column is the left edge of each inside its margin.
    float baselineBefore = 0, baselineAfter = 0;
};

// How high a container's items make it, before they flex or stretch to its own height.
float contentHeight(const std::vector<FlexLine>& lines, bool isRow, float gapMain, float gapCross);

inline float flexItemMarginMain(const FlexItem& item, bool isRow) {
    if (isRow)
        return item.node->box.margin.left + item.node->box.margin.right;
    return item.node->box.margin.top + item.node->box.margin.bottom;
}

// Whether align-items or the item's align-self stretches it over its line: not
// one with a cross size of its own (a percentage of an indefinite height is
// none) or an auto margin beside it.
// Whether a child's height, a limit of it, how far it is moved, or the gap
// between two is a share of this box's height.
bool hasPercentHeightChild(LayoutNode* n);
bool flexItemStretches(const LayoutNode* item, const std::string& alignItems, bool isRow);

// A stretched item's content cross size held to its min and max. `available` is
// what their percentages are of, `edges` the item's padding and border,
// `fontSize` the container's.
float clampFlexCross(const LayoutNode* item, float size, bool isRow, float available, float edges, float fontSize);

void relayoutStretchedRowItem(FlexItem* item, float stretchCross, float vExtra,
                              TextMetrics& metrics);

std::string collapsedFlexLineText(std::string_view text, const std::string& whiteSpace);

// Measures a text node that is an item of its own in a flex or grid container
// (an anonymous item, in the container's font): its box becomes one line, and
// `widestWord`, when asked for, is the least width it can take. False for
// white space alone, which makes no item.
bool measureTextItem(LayoutNode* container, LayoutNode* text, float fontSize,
                     TextMetrics& metrics, float* widestWord);

// Lays a row container's text-node item (an anonymous flex item) out at its
// resolved `width`: when that is narrower than its one line (`natural`, the
// width measureFlexItems measured) and the
// container's white-space wraps, the text breaks into lines, recorded as the
// node's textRuns relative to its content box (offsetFlexTextRuns moves them
// once the item is placed). Sets and returns the content height.
float wrapFlexTextItem(LayoutNode* container, LayoutNode* text, float width, float natural,
                       float fontSize, TextMetrics& metrics);

// Moves a text-node item's runs by its placed content origin, and each line
// within its box to where the container's text-align puts it.
void offsetFlexTextRuns(const LayoutNode* container, LayoutNode* text);

// The distance from a laid-out item's outer (margin) top edge to its first
// text baseline: the first line's baseline its inline content recorded
// (box.firstBaselineOffset; baselineOffset is the last line's, which would
// sink a one-line key to the last line of a wrapped value beside it), else
// one synthesized from its font the way the line builder places a run —
// half-leading, then the ascent. A text-node item takes the container's font.
float flexItemBaseline(LayoutNode* container, LayoutNode* item, float fontSize, TextMetrics& metrics);

// The container's items in order, with their flex base sizes, minimums and
// maximums (CSS Flexbox §9.2). A column's automatic minimum may be left
// pending where laying the item out will tell (raiseColumnMinimums).
void measureFlexItems(LayoutNode* node, bool isRow, float fontSize,
                      float containerMain, float mainAvailable,
                      float childAvailableHeight, bool columnAutoHeight,
                      TextMetrics& metrics, std::vector<FlexItem>& items);

// The outer height of a laid-out item's contents, whatever height it was given.
float flexItemContentHeight(const FlexItem& item);

// Raises the pending minimum of each laid-out column item that came out shorter
// than its contents. True when one was: the line is to be flexed again.
bool raiseColumnMinimums(FlexLine& line);

// The items in lines no longer than `room` (negative: one line holds them all).
// `balance` takes as few lines, and the shortest that so many can be.
std::vector<FlexLine> breakFlexLines(std::vector<FlexItem>& items, float room, float gapMain, bool isRow, bool balance);

// The max-content width of a wrapping column that has a height or a max-height
// to break its lines at: its lines side by side, each as wide as its widest
// item. `widest` is the widest of them all. Negative for any other box.
float wrappedColumnsWidth(LayoutNode* node, float widest, TextMetrics& metrics);

// What an in-flow child adds to its container's min-content or max-content
// width (formatting_intrinsic.cpp).
float widthContribution(LayoutNode* child, float parentFontSize, bool maxContent, TextMetrics& metrics);

// The same for a column's item, stretched to the width of a line that was not
// known when it was laid out.
void relayoutStretchedColumnItem(FlexItem* item, float width, TextMetrics& metrics);

void resolveFlexibleLineLengths(FlexLine& line, float mainAvailable, float gapMain, bool isRow);

} // namespace htmlayout::layout
