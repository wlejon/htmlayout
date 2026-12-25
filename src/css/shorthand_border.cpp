// Which values border, its sides, outline, column-rule and border-radius take.
#include "../from_chars_compat.h"
#include "css/math_functions.h"
#include "css/shorthand_internal.h"
#include "css/units.h"
#include "css/value_functions.h"

#include <algorithm>
#include <iterator>
#include <string>

namespace htmlayout::css {

namespace {

constexpr std::string_view kLines[] = {
    "border",       "border-top",   "border-right",        "border-bottom",     "border-left",
    "border-block", "border-inline", "border-block-start", "border-block-end",  "border-inline-start",
    "border-inline-end", "outline", "column-rule"};

std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out = topLevelParts(s, ' ');
    std::erase_if(out, [](std::string_view w) { return w.empty(); });
    return out;
}

// A length of no less than 0, or a percentage where `percent`.
bool isSize(std::string_view v, bool percent) {
    if (v.empty()) return false;
    if (const size_t open = v.find('('); open != std::string_view::npos) return isMathFunctionName(v.substr(0, open));
    if (v.front() == '+') v.remove_prefix(1);
    double n = 0;
    const auto [end, ec] = htmlayout::from_chars_fp(v.data(), v.data() + v.size(), n);
    if (ec != std::errc() || n < 0) return false;
    const std::string_view unit(end, static_cast<size_t>(v.data() + v.size() - end));
    return unit.empty() ? n == 0 : unit == "%" ? percent : isLengthUnitName(unit);
}

bool isStyle(std::string_view v) {
    static constexpr std::string_view kStyles[] = {"none",   "hidden", "dotted", "dashed", "solid",
                                                   "double", "groove", "ridge",  "inset",  "outset"};
    return std::find(std::begin(kStyles), std::end(kStyles), v) != std::end(kStyles);
}

bool isRadii(std::string_view list) {
    const auto w = words(list);
    return !w.empty() && w.size() <= 4 && std::all_of(w.begin(), w.end(), [](std::string_view v) { return isSize(v, true); });
}

}  // namespace

bool isLineShorthand(std::string_view property) {
    return property == "border-radius" || std::find(std::begin(kLines), std::end(kLines), property) != std::end(kLines);
}

bool lineShorthandTakes(std::string_view property, std::string_view value, bool (*isColor)(std::string_view)) {
    if (property == "border-radius") {
        const auto halves = topLevelParts(value, '/');
        return halves.size() <= 2 && std::all_of(halves.begin(), halves.end(), isRadii);
    }
    // A width, a style and a colour, each at most once.
    const bool outline = property == "outline";
    int width = 0, style = 0, color = 0;
    for (const std::string_view w : words(value)) {
        if (w.starts_with("-webkit-") || w.starts_with("-moz-")) return true;   // `outline: 5px auto -webkit-focus-ring-color`
        if (isStyle(w) || (outline && w == "auto")) ++style;
        else if (w == "thin" || w == "medium" || w == "thick" || isSize(w, false)) ++width;
        else if ((outline && w == "invert") || isColor(w)) ++color;
        else return false;
    }
    return width <= 1 && style <= 1 && color <= 1 && width + style + color > 0;
}

}  // namespace htmlayout::css
