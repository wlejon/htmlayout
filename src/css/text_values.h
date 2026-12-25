#pragma once
// What the properties of CSS Text, Writing Modes, Inline, Ruby and Text
// Decoration take, and the one way each value is written.
#include "css/properties.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

// Whether `unit` is "%" or a unit of length, in lower case (check.cpp).
bool isLengthUnit(std::string_view unit);

// Whether textValue() knows `property`, a longhand or a shorthand in lower case.
bool isTextProperty(std::string_view property);

// `value` as it is serialised: words in lower case and in the grammar's order,
// a length of 0 with its unit, strings in double quotes. Empty optional when the
// property does not take it. The css-wide keywords come back as they are;
// a value with var() and its like is not to be asked about.
std::optional<std::string> textValue(std::string_view property, std::string_view value);

// white-space, text-wrap, text-spacing, text-box.
bool isTextShorthand(std::string_view property);
const std::vector<std::string_view>& textShorthandLonghands(std::string_view property);
// Empty for a value that is not one.
std::vector<ExpandedDecl> expandTextShorthand(std::string_view property, std::string_view value);
// The shorthand's value from its longhands'; empty when it cannot say them.
std::string textShorthandValue(std::string_view property,
                               const std::function<std::string(std::string_view longhand)>& get);

// The one word layout reads the two longhands as ("preserve", "nowrap": "pre").
// A pair no word stands for is read as the nearest.
std::string_view layoutWhiteSpace(std::string_view collapse, std::string_view wrapMode);

}  // namespace htmlayout::css
