#include "css/zoom.h"
#include "css/math_functions.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>

namespace htmlayout::css {

namespace {

double ownZoom(const ComputedStyle& style) {
    const auto it = style.find("zoom");
    if (it == style.end()) return 1;
    char* end = nullptr;
    double z = std::strtod(it->second.c_str(), &end);
    if (end == it->second.c_str()) return 1;  // normal
    if (*end == '%') z /= 100;
    return z > 0 ? std::min(z, 1e4) : 1;
}

// A font-size word, in what scaleLengths() can take: the absolute ones in px,
// the relative ones in em.
std::string_view fontSizeWord(std::string_view v) {
    static constexpr std::pair<std::string_view, std::string_view> kWords[] = {
        {"xx-small", "9px"}, {"x-small", "10px"},  {"small", "13px"},     {"large", "18px"},   {"x-large", "24px"},
        {"xx-large", "32px"}, {"xxx-large", "48px"}, {"smaller", "0.8333em"}, {"larger", "1.2em"}};
    for (const auto& [word, size] : kWords)
        if (v == word) return size;
    return v;
}

// A font size in em or % is of the parent's, which is zoomed as the parent is.
std::string scaleRelativeSize(const std::string& v, double own) {
    char* end = nullptr;
    const double n = std::strtod(v.c_str(), &end);
    const std::string_view unit(end);
    if (end == v.c_str() || (unit != "em" && unit != "%" && unit != "ex" && unit != "ch")) return {};
    return cssNumber(n * own) + std::string(unit);
}

}  // namespace

double totalZoom(const ComputedStyle* style) {
    if (!style) return 1;
    const auto it = style->find(kTotalZoomKey);
    return it == style->end() ? 1 : std::strtod(it->second.c_str(), nullptr);
}

double zoomDeclared(ComputedStyle& style, const ComputedStyle* parentStyle, const std::vector<std::string_view>& inherited) {
    const double own = ownZoom(style), total = own * totalZoom(parentStyle);
    if (total == 1 && own == 1) return 1;
    for (auto& [name, value] : style) {
        if (name == "zoom" || ComputedStyle::isCustom(name)) continue;
        const bool fromParent = std::find(inherited.begin(), inherited.end(), std::string_view(name)) != inherited.end();
        const double k = fromParent ? own : total;
        if (name == "font-size") {
            if (value == "medium") continue;  // the cascade makes it px, and scales it
            value = std::string(fontSizeWord(value));
            if (std::string relative = scaleRelativeSize(value, own); !relative.empty()) {
                value = std::move(relative);
                continue;
            }
        } else if (name.ends_with("-width") && (value == "thin" || value == "medium" || value == "thick")) {
            value = value == "thin" ? "1px" : value == "medium" ? "3px" : "5px";
        }
        value = scaleLengths(value, k);
    }
    if (total != 1) style[std::string(kTotalZoomKey)] = cssNumber(total);
    return own;
}

}  // namespace htmlayout::css
