#pragma once
// The value of `aspect-ratio` (CSS Sizing 4 §5.1): auto || <ratio>.
#include <string>
#include <string_view>

namespace htmlayout::css {

struct AspectRatioValue {
    bool isAuto = false;
    bool hasRatio = false;
    double width = 0, height = 1;   // of the ratio; a height left out is 1

    // A ratio with a zero or an infinite part is no preferred ratio.
    bool degenerate() const;
    // width / height, or -1 where there is no ratio to use.
    float ratio() const;
};

// False for anything else: a negative part, two numbers without a slash, a
// second `auto`. Math functions count as numbers, a negative one as 0; their
// lengths resolve as css/length.h's do.
bool parseAspectRatioValue(std::string_view text, AspectRatioValue& out);

// As CSS writes it: "auto", "16 / 9", "auto 1.5 / 1".
std::string aspectRatioText(const AspectRatioValue& value);

// The value `t` of the way from one to the other, by the logarithm of the ratio
// (CSS Values 4 §4.6.1). False when the two do not combine: only one is `auto`,
// or a ratio is missing or degenerate.
bool interpolateAspectRatios(std::string_view from, std::string_view to, double t, std::string& out);

}  // namespace htmlayout::css
