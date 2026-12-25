#pragma once
// The flow-relative properties (CSS Logical Properties 1): which side or size of
// the page each one is, by the element's writing-mode and direction.
#include "css/computed_style.h"
#include "css/properties.h"
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

struct FlowSides {
    std::string_view inlineStart = "left", inlineEnd = "right", blockStart = "top", blockEnd = "bottom";
    bool vertical = false;   // lines run down or up the page
};
FlowSides flowSides(std::string_view writingMode, std::string_view direction);
FlowSides flowSides(const ComputedStyle& style);

/// Whether this is a flow-relative size, margin, padding, border or inset, a
/// longhand or a shorthand (`margin-block`, `border-inline-start`).
bool isLogicalProperty(std::string_view property);

/// The physical longhand that a flow-relative longhand is: "margin-top" for
/// `margin-block-start`. Empty for anything else, shorthands too.
std::string physicalProperty(std::string_view property, const FlowSides& flow);

/// expandShorthand(), with the flow-relative properties as the physical
/// longhands they are in this flow.
std::vector<ExpandedDecl> expandDeclaration(const std::string& property, const std::string& value, const FlowSides& flow);

} // namespace htmlayout::css
