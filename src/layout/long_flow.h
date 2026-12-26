#pragma once
// Block flow over a long list of children, following what changed.
//
// layoutBlock() walks its children several times over. For a container of many
// block children that is the whole cost of changing one of them, so such a
// container keeps a FlowMemo: when only some children are dirty, those are laid
// out again, the flow is run on from the first of them over compact entries,
// and it stops where it stands as it did before. The absolute pass, the hit
// bounds pass and hit testing look at the same entries and so at the children
// they concern.
//
// A container takes this path when its children are all in-flow blocks, hidden,
// out of flow, or white space between them; anything else (inline content,
// floats, clear, `display: contents`, pseudo-elements, line clamping, columns)
// is layoutBlock()'s own.
#include "layout/box.h"
#include <functional>
#include <vector>

namespace htmlayout::layout {

struct LongFlowInputs {
    float childAvailable = 0.0f;         // content width
    float childAvailableHeight = 0.0f;   // what the children's percentage heights are of
    float fontSize = 16.0f;
    bool topHeld = true;                 // no margin inside the container collapses with its top one
};

// Lay the children out and put them in place. True: `end` is the flow after the
// last of them, and the margins at the container's top are written. False: nothing here
// was decided and the ordinary path has to run (the memo is gone).
bool layoutLongFlow(LayoutNode* node, const LongFlowInputs& in, TextMetrics& metrics, BlockFlow& end);

// Containers with fewer children than this use the ordinary path (32).
void setLongFlowThreshold(size_t children);

// ---- What changed (markDirty and the claims of formatting_context.cpp) ----

void noteFlowDirty(LayoutNode* parent, const LayoutNode* child);
void noteFlowSelfDirty(LayoutNode* node);
// `node` is about to be laid out and its dirty flag cleared: a flag written
// without markDirty() says nothing of where, so the container counts as changed.
void noteFlowClaim(LayoutNode* node);
// Whether a claim may leave the text children's boxes as they are: they are
// white space, and only other children changed.
bool flowKeepsTexts(const LayoutNode* node);
// Something other than layoutLongFlow() is about to write the children.
void dropFlowMemo(LayoutNode* node);

// ---- The absolute pass ----

// The worse of two LayoutNode::subtreeHasPositioned codes.
int8_t worsePositioned(int8_t a, int8_t b);
// Visit the children that may hold a box to place, in order; `visit` returns the
// child's code. False when every child has to be visited by the caller.
bool walkFlowPositioned(LayoutNode* node, const std::function<int8_t(LayoutNode*)>& visit, int8_t& worst);

// ---- The hit bounds pass ----

enum class FlowFold {
    None,       // no memo: visit every child
    Visited,    // the children are up to date, their boxes to be folded in one by one
    Folded,     // `out` holds what they all add
};
// `visit(child, contentsKept)` brings a child's bounds up to date; contentsKept
// says nothing in it was laid out or placed since they were last taken.
using FlowHitVisit = Rect (*)(LayoutNode* child, bool contentsKept);
FlowFold foldFlowHitBounds(LayoutNode* node, FlowHitVisit visit, FlowReach& out);

// The children looked at by this layout pass's bounds walk, or null when that
// was every one (or `node` keeps no memo). Sorted indices into children().
const std::vector<uint32_t>* longFlowVisited(const LayoutNode* node);

// ---- Hit testing ----

// The children a point (in the node's content space) can be on, topmost first.
// False when the caller has to go through them all.
bool flowChildrenAt(const LayoutNode* node, float x, float y, std::vector<LayoutNode*>& out);

}  // namespace htmlayout::layout
