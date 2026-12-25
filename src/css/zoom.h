#pragma once
// CSS Viewport 1's `zoom`: an element's lengths come out of the cascade
// multiplied by its own zoom and all of its ancestors'.
#include "css/computed_style.h"

#include <string_view>
#include <vector>

namespace htmlayout::css {

// The computed-style key an element's whole zoom is under when it is not 1:
// its own times its ancestors'.
inline constexpr std::string_view kTotalZoomKey = "-hl-zoom";

// A style's whole zoom (Element.currentCSSZoom); 1 for none.
double totalZoom(const ComputedStyle* style);

// Scale what the element itself declared, with `style` holding only that.
// `inherited` names the properties whose value came from the parent, which is
// zoomed as far as the parent is already. Returns the element's own zoom:
// what the values it goes on to inherit are to be scaled by (scaleLengths).
double zoomDeclared(ComputedStyle& style, const ComputedStyle* parentStyle, const std::vector<std::string_view>& inherited);

}  // namespace htmlayout::css
