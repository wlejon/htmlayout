#pragma once
// A declaration's value as the CSSOM writes it back (CSSOM §6.7.2): strings
// and urls in double quotes, one space after a comma and none inside a
// bracket, numbers with their zero, units in lower case.
#include <string>
#include <string_view>

namespace htmlayout::css {

// A custom property's value, and one that holds var() or another substituted
// function, keep what was written between the white space around them. A
// trailing `!important` is written ` !important`.
std::string canonicalValue(std::string_view property, std::string_view value);

}  // namespace htmlayout::css
