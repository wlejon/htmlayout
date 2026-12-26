#pragma once
#include "css/properties.h"
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

// Every property but direction and unicode-bidi (shorthand_all.cpp).
std::vector<ExpandedDecl> expandAllShorthand(const std::string& value);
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
// flex, flex-flow (shorthand_flex.cpp); empty for a value that is not one.
bool isFlexShorthand(std::string_view property);
std::vector<ExpandedDecl> expandFlexShorthand(const std::string& property, const std::string& value);
// The longhands of flex layout, order and box alignment, and whether one takes
// a value (css-wide keywords and var() aside).
bool isFlexLonghand(std::string_view property);
bool flexLonghandTakes(std::string_view property, std::string_view value);
// A flex factor (not negative), or an integer.
bool isFlexNumber(std::string_view value, bool integer);
// border, border-top and its like, outline, column-rule and border-radius, and
// whether one takes a value, in lower case (shorthand_border.cpp).
bool isLineShorthand(std::string_view property);
bool lineShorthandTakes(std::string_view property, std::string_view value, bool (*isColor)(std::string_view));
// cover, contain, entry, exit,entry-crossing, exit-crossing, scroll
bool isTimelineRangeName(std::string_view name);

} // namespace htmlayout::css
