#pragma once

#include <string>
#include <string_view>

namespace htmlayout::layout {

// A counter's value as a counter style writes it (CSS Counter Styles 3's
// decimal, decimal-leading-zero, the alphabetic and roman ones, and the disc,
// circle and square symbols); a style it has none for is decimal.
std::string counterText(int value, std::string_view style);

} // namespace htmlayout::layout
