#pragma once
// 3D rendering contexts (CSS Transforms 2 §4): which elements keep their
// children in depth, and which side of a box is seen.
#include "css/computed_style.h"
#include "css/transform.h"

namespace htmlayout::css {

// Whether transform-style's used value is preserve-3d: its computed value is,
// and nothing the element has makes one flat picture of what is in it (a
// grouping property: an opacity, a filter, a mask, a clip, a blend mode,
// isolation, paint containment, an overflow other than visible). `overflow:
// clip` flattens too, where the specification lets it be.
bool preserves3D(const ComputedStyle& style);

// Whether transform-style computes to preserve-3d, flattened or not: such an
// element is a stacking context and the containing block of what is in it.
bool asksForDepth(const ComputedStyle& style);

// backface-visibility: hidden.
bool hidesBackface(const ComputedStyle& style);

// Whether a box seen through `m` (its own transform and all of its 3D
// rendering context above it, perspectives too) shows its back.
bool facesAway(const Matrix3D& m);

// `m` with what it shows pressed flat into the plane: the same picture of the
// z = 0 plane, and no depth.
Matrix3D flattened(const Matrix3D& m);

}  // namespace htmlayout::css
