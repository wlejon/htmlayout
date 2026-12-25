#pragma once
// MathML's part of the cascade: the style an element takes from its place in a
// fraction, a root or a script and from its presentation attributes, and what
// math-depth and `font-size: math` compute to.

#include "css/selector.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace htmlayout::css {

// Whether a tag, in any case, is an element of MathML. The <a> of MathML has
// HTML's name and is not told by it.
bool isMathElement(std::string_view tag);

// Adds the presentational hints of a MathML element: those of its place in its
// parent (MathML Core's `mfrac > *`, `msub > :nth-child(2)` and so on), then
// those of its attributes (dir, displaystyle, scriptlevel, mathcolor,
// mathbackground, mathsize, mathvariant="normal"), which win. An <a> or an
// unknown element of the namespace is displayed as a row. Names and values
// view static strings or the element's own attributes. Nothing for another
// element.
void collectMathHints(const ElementRef& elem, std::vector<std::pair<std::string_view, std::string_view>>& out);

// A declared math-depth as an integer: "auto-add" is one more than the
// parent's where the parent's math-style is compact, "add(n)" n more, and an
// integer itself. Anything else is the parent's.
int resolveMathDepth(std::string_view value, int parentDepth, bool parentIsCompact);

// What `font-size: math` multiplies the parent's size by.
float mathDepthScale(int parentDepth, int depth);

}  // namespace htmlayout::css
