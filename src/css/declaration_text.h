#pragma once
// A declaration as the sheet wrote it, made the one the rest of the library
// reads: its name and keywords in lower case, constants worked out, its problem
// noted.
#include "css/parser.h"

#include <string>
#include <string_view>

namespace htmlayout::css {

// Keywords, units, functions and colours of a known property's `value` in
// lower case. Strings, url()s and --names are left, and so is every value of a
// property that takes names of the page's own (animations, fonts, grid lines).
void lowerValue(std::string_view property, std::string& value);

// `property` and `value` are the source text; a custom property keeps both.
void settleDeclaration(Declaration& declaration);

}  // namespace htmlayout::css
