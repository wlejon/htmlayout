#pragma once
// Writing modes (CSS Writing Modes 4).
//
// Every formatting context lays out left to right and down: `width` is the size
// along the lines, `height` the one the lines stack in, and `top` is where the
// first of them is. A box in a vertical writing mode is laid out by the same
// code in the same terms, its own: while it is, styleVal() answers each
// physical property with the one that stands in its place (g_flowProps), and
// the boxes inside are written in the flow's own coordinates. Where a box flows
// another way than its parent, layoutAcrossFlows() turns what the parent asks
// and what comes back. When the pass is over placeFlows() turns every box into
// the page's coordinates, keeping what the flow had written, which
// restoreFlows() puts back before the next pass.
#include "layout/box.h"
#include "layout/style_cache.h"

namespace htmlayout::layout {

// Which way lines run and stack. The values are LayoutBox::textFlow's.
enum class FlowMode : uint8_t {
    Horizontal = 0,   // horizontal-tb
    VerticalRl = 1,   // vertical-rl, sideways-rl: lines go down, stacked leftwards
    VerticalLr = 2,   // vertical-lr: lines go down, stacked rightwards
    SidewaysLr = 3,   // sideways-lr: lines go up, stacked rightwards
};
inline bool isVertical(FlowMode m) { return m != FlowMode::Horizontal; }

// The flow of a box's contents. The parts of a table that are not cells take
// the table's, and the root element its <body>'s (§8.1).
FlowMode flowOf(const LayoutNode* node);

// Whether a box flows otherwise than its parent, by what their styles say.
bool breaksFlow(const LayoutNode* node);

// Whether any box of the tree being laid out has been in a vertical writing
// mode, in this pass or one before it (LayoutNode::flowsSeen of its root).
bool flowsInUse();
void setFlowsInUse(bool inUse);
void noteFlow();

// The flow whose terms layout is speaking in.
FlowMode currentFlow();
class FlowScope {
public:
    explicit FlowScope(FlowMode m);
    ~FlowScope();
    FlowScope(const FlowScope&) = delete;
    FlowScope& operator=(const FlowScope&) = delete;
private:
    FlowMode prev_;
};

// A rectangle in a flow's coordinates as one of the page's, and back, about
// the origin of a box that is `width` by `height` on the page.
Rect toPage(FlowMode m, const Rect& r, float width, float height);
Rect fromPage(FlowMode m, const Rect& r, float width, float height);
Edges toPage(FlowMode m, const Edges& e);
Edges fromPage(FlowMode m, const Edges& e);

// LayoutNode::intrinsicSize() in the current flow's terms.
bool naturalSize(const LayoutNode* node, float& width, float& height, float maxWidth);

// Lay out a node whose flow is not the current one; `inner` does it once the
// current flow is the node's. Its box comes back in the terms it was asked in.
using LayoutInner = void (*)(LayoutNode* node, float availableWidth, TextMetrics& metrics);
void layoutAcrossFlows(LayoutNode* node, float availableWidth, TextMetrics& metrics, LayoutInner inner);

// Whether a node's lines run across the current flow's; and then its width in
// the current flow's terms, which is the size its lines stack to.
bool crossesFlow(const LayoutNode* node);
float crossContentWidth(LayoutNode* node, TextMetrics& metrics);

// A move by (dx, dy) in the current flow's terms, in those of the contents of `node`.
void turnMove(const LayoutNode* node, float& dx, float& dy);

// The page's size, for lines whose containing block has no size to give.
void setFlowPage(float width, float height);

// Every box in `node` that placeFlows() turned, as its flow left it.
void restoreFlows(LayoutNode* node);
// What was kept of a box that has been cleared to be laid out again.
void dropFlowPlace(LayoutNode* node);
// Turn a node's own box, written in the flow `m` about a box of this size.
void placeFlowBox(LayoutNode* node, FlowMode m, float width, float height);
// Turn the boxes inside a node whose own box is in the page's coordinates. An
// absolute or fixed one is left, with all in it, for the pass that places it.
void placeFlows(LayoutNode* node);
// The flow the box of an absolute node is about to be laid out in: another than
// last time and it has to be laid out again.
void noteFlowAround(LayoutNode* node, FlowMode m);

} // namespace htmlayout::layout
