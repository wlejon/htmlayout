#pragma once
// The calculations in a declared value as the CSSOM writes them back (CSS
// Values 4 §10.13): parsed, typed, simplified and written in order.
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

// What a calculation comes to. LengthPercent: both, added or compared;
// AnglePercent and TimePercent likewise.
enum class CalcType {
    Number, Percent, Length, LengthPercent, Angle, AnglePercent, Time, TimePercent, Frequency, Resolution, Flex
};

enum class CalcState {
    None,     // no calculation in it
    Good,
    Unsure,   // holds a function that is no calculation (`anchor(top)`)
    Named,    // holds a name that has a meaning only in some places (`r` in a relative colour)
    Bad,      // malformed, or of a type nothing takes (`1px * 1px`, `min(1px, 0)`)
};

// Looks at every outermost math function in `value` (strings and url()s left
// alone). When all are Good, `value` has them simplified (`calc(1in + 4px)` is
// `calc(100px)`, `calc(1px + 50%)` is `calc(50% + 1px)`), and `types`, when
// given, what each comes to; otherwise it is left as it was.
CalcState simplifyCalculations(std::string& value, std::vector<CalcType>* types = nullptr);

}  // namespace htmlayout::css
