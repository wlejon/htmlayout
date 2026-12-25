#pragma once
#include "css/properties.h"
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

std::vector<ExpandedDecl> expandAnimationShorthand(const std::string& value);
std::vector<ExpandedDecl> expandTextEmphasisShorthand(const std::string& value);
std::vector<ExpandedDecl> expandTransitionShorthand(const std::string& value);
std::vector<ExpandedDecl> expandPositionTryShorthand(const std::string& value);  // anchor.cpp

// offset, scroll-timeline, view-timeline, animation-range (shorthand_motion.cpp);
// empty for a value that is not one.
bool isMotionShorthand(std::string_view property);
std::vector<ExpandedDecl> expandMotionShorthand(const std::string& property, const std::string& value);
// background, mask, -webkit-mask*, corner-shape, overscroll-behavior
// (shorthand_paint.cpp).
bool isPaintShorthand(std::string_view property);
std::vector<ExpandedDecl> expandPaintShorthand(const std::string& property, const std::string& value);
std::vector<ExpandedDecl> expandBackgroundShorthand(const std::string& value);
// grid, grid-area, grid-row, grid-column (shorthand_grid.cpp); empty for a
// value that is not one.
bool isGridShorthand(std::string_view property);
std::vector<ExpandedDecl> expandGridShorthand(const std::string& property, const std::string& value);
// cover, contain, entry, exit, entry-crossing, exit-crossing, scroll
bool isTimelineRangeName(std::string_view name);

} // namespace htmlayout::css
