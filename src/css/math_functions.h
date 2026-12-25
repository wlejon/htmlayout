#pragma once
// The math functions of CSS Values 4 §10 and progress() of Values 5: calc,
// min, max, clamp, round, mod, rem, sin, cos, tan, asin, acos, atan, atan2,
// pow, sqrt, hypot, log, exp, abs, sign.
#include <span>
#include <string>
#include <string_view>

namespace htmlayout::css {

// A number and the unit it is in: "" a number, "px" any absolute length,
// "deg" any angle, "s" any time, "%", or a unit left as it was written.
struct MathValue {
    double v = 0;
    std::string_view unit;
};

// `name` in lower case.
bool isMathFunctionName(std::string_view name);

// `name` of `args`. `keyword` is round()'s strategy or progress()'s
// `no-clamp`. False when the arguments are not ones it takes; with `lenient`
// only their count is looked at.
bool applyMathFunction(std::string_view name, std::string_view keyword, std::span<const MathValue> args, bool lenient,
                       MathValue& out);

// Every math function in `value` that comes to a number, an angle or a time
// replaced by it (`calc(3 * 100ms)` is `0.3s`), and every trigonometric,
// exponential, stepped or sign function by what it comes to in any one unit.
// What needs a percentage's basis or a font stays as written. Quoted strings
// and url()s are left alone. Returns whether anything changed.
bool foldMath(std::string& value);

// `v` as CSS writes it, with at most six decimals.
std::string cssNumber(double v);

// Every absolute, root-relative and viewport length in `value` times `k`
// (what `zoom` does to a computed value); em, ch, ex and % follow the font
// and the box, which are scaled already.
std::string scaleLengths(const std::string& value, double k);

}  // namespace htmlayout::css
