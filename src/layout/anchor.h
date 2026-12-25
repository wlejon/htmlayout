#pragma once
// Boxes held by an anchor (CSS Anchor Positioning 1).
//
// The absolute pass places them against where their anchor paints, scrolling
// and sticky clamps included (anchor_place.cpp). Afterwards a scroll that moves
// the anchor and not the box, or the other way about, needs no layout: the
// placement remembers how the two stood, and followAnchor() turns the
// difference into an offset the painter and hit testing add, as they do a
// sticky box's (anchor_follow.cpp).
#include "css/anchor.h"
#include "layout/box.h"
#include <array>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace htmlayout::layout {

// One position option against the anchor it was measured by.
struct AnchorStance {
    LayoutNode* anchor = nullptr;            // whose scrolling it follows, or null
    bool followX = false, followY = false;   // the axes it hangs on the anchor in
    float snapX = 0, snapY = 0;              // the anchor's paint shift less the box's, at layout
    // The offsets from the laid-out place at which the box is inside its
    // (inset-modified) containing block. Empty (min above max) for nowhere.
    float minDx = 0, maxDx = 0, minDy = 0, maxDy = 0;
    bool fits(float dx, float dy) const {
        constexpr float kSlack = 0.05f;
        return dx >= minDx - kSlack && dx <= maxDx + kSlack && dy >= minDy - kSlack && dy <= maxDy + kSlack;
    }
};

// On LayoutBox::anchor of a box an anchor holds.
struct AnchorPlacement {
    // Where it paints now, from where layout put it, and whether
    // position-visibility hides it with all in it. Written by followAnchor().
    float dx = 0, dy = 0;
    bool hidden = false;

    // The rest is good until the layout tree changes.
    AnchorStance stance;
    std::vector<AnchorStance> refused;   // the options before the one used: it is one of them that fits first
    bool hasOptions = false;
    bool fitted = false;                 // the option used fitted
    bool missing = false;                // anchors-valid, and an anchor was not found
    bool hideWithAnchor = false;         // anchors-visible, with a default anchor
    bool hideOnOverflow = false;         // no-overflow
    LayoutNode* block = nullptr;         // the containing block; null for the viewport
};

// What a node keeps between passes: the values its last option gave it (which
// its style cache points at), and what each option came to.
struct AnchorState {
    std::array<std::string, css::PosPropCount> values;
    std::string laidKey;
    struct Measured { std::string key; Rect marginBox; };
    std::vector<Measured> measured;
    std::string options;   // position-try-fallbacks as `lastFitted` counts it
    int lastFitted = -1;
};

// The boxes the last layoutTree() held by an anchor, each after those it hangs on.
const std::vector<LayoutNode*>& anchoredBoxes();

struct AnchorFollow {
    bool changed = false;    // paints elsewhere, or came to be hidden or shown
    bool relayout = false;   // another option is the one that fits now
};
// Bring an anchored box's placement up to date with the scroll offsets, which
// the nodes answer live. In anchoredBoxes()' order for a list of them; the tree
// must be the one that was laid out.
AnchorFollow followAnchor(LayoutNode* node);

// How far a node paints from the plain sum of its and its ancestors' content
// origins, in the viewport. `own`: with its own anchor offset.
struct PaintShift { float x = 0, y = 0; };
PaintShift paintShift(const LayoutNode* node, bool own);

}  // namespace htmlayout::layout
