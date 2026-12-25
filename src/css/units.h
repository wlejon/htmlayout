#pragma once
// The names of CSS's length units, in one place, and the lengths of a value
// rewritten from one unit to px.
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace htmlayout::css {

// A length unit of CSS Values 4 or CSS Containment 3, in any case; `%` is none.
bool isLengthUnitName(std::string_view unit);

// One that only the element's font, line or query container can tell (lh, cap,
// ic, their root kin, rex, rch, cqw to cqmax). What computes a style turns
// them to px; css/length.h knows them only roughly.
bool isElementUnit(std::string_view unit);

// Whether `value` holds a number in such a unit. May say yes for text in a
// string; never no for one there is.
bool hasElementUnit(std::string_view value);

// Each `<number><unit>` of `value` for whose unit (in lower case) `pxOf` has a
// size, in px. Strings, names and url()s are left alone. False: none was found.
bool rewriteUnits(std::string& value, const std::function<std::optional<double>(std::string_view unit)>& pxOf);

}  // namespace htmlayout::css
