#pragma once
// Boxes seen through their transforms, and those that share a 3D rendering
// context (CSS Transforms 2 §4). Every child of an element that keeps depth
// (css::preserves3D) is a plane of its element's context, placed by its own
// transform and all of the context's above it; an element that keeps none is
// one plane with everything in it. The nearest plane is hit first.
#include "css/transform.h"
#include "layout/box.h"
#include "layout/flow_memo.h"
#include <vector>

namespace htmlayout::layout {

// How far apart two planes have to be, in px, for one to be in front.
inline constexpr float kSamePlane = 0.01f;

// Whether the node's children are planes of a 3D rendering context.
bool holds3D(const LayoutNode* node);

// The matrix that takes the node, its border box at (bx, by), to where it is
// seen from its parent: its transform about its origin, then its parent's
// perspective, the parent's content beginning at (parentX, parentY). False,
// and `out` left alone, when it stays put.
bool seenThrough(const LayoutNode* node, float bx, float by, float bw, float bh, float parentX, float parentY,
                 css::Matrix3D& out);

// Add where the planes under `node` are seen, `through` taking its content
// space there. Their hitBounds and scrollBounds are before their own
// transform. False when one of them is partly behind the eye.
bool reach3D(const LayoutNode* node, const css::Matrix3D& through, FlowExtents& grow, FlowExtents& scroll);

// A plane under the point.
struct HitPlane {
    LayoutNode* node = nullptr;
    float x = 0, y = 0;              // the point of the plane seen there
    float offsetX = 0, offsetY = 0;  // the parent's content origin in it
    float z = 0;                     // its depth there, nearer larger
    bool own = false;                // the node's own box only: what is in it has planes of its own
    size_t order = 0;                // of painting, for planes that are the same
};

// Planes listed in paint order, nearest first; of those at one depth the last
// painted first.
void sortNearestFirst(std::vector<HitPlane>& planes);

}  // namespace htmlayout::layout
