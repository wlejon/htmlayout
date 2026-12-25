#pragma once
#include "layout/box.h"
#include "layout/style_props.h"

namespace htmlayout::layout {

// What holds a box apart from its contents (CSS Containment 2): `contain`, a
// container-type and content-visibility. A kind that has no effect on the box
// (on an inline box none has, on a table or its parts no size) is false.
struct Containment {
    bool size = false;         // sized as if it were empty
    bool inlineSize = false;   // its width only
    bool layout = false;
    bool paint = false;
    bool independent = false;  // a formatting context of its own
};
Containment containmentOf(const LayoutNode* node);

// Whether the box is laid out with nothing in it, its contents having no boxes:
// content-visibility: hidden.
bool skipsContents(const LayoutNode* node);

// Clears the boxes of a skipsContents() box's contents, neither painted nor hit.
void clearSkippedContents(LayoutNode* node);

// The content width that stands for the contents' on both intrinsic measures:
// contain-intrinsic-width, or 0. Negative where the contents are measured.
float containedWidth(const LayoutNode* node);

// Sizes a box under size containment that has been laid out at `availableWidth`.
// `preset` is the content height it was entered with, its container's decision
// when more than 0. True where the height an auto one takes is not what the
// layout came to, and the contents are to be placed in it.
bool applySizeContainment(LayoutNode* node, float preset, float availableWidth, TextMetrics& metrics);

} // namespace htmlayout::layout
