#include "css/ratio.h"

#include "../from_chars_compat.h"
#include "css/length.h"
#include "css/math_functions.h"
#include "css/value_functions.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <system_error>
#include <vector>

namespace htmlayout::css {

namespace {

bool isAutoWord(std::string_view s) {
    constexpr std::string_view word = "auto";
    return s.size() == word.size() && std::equal(s.begin(), s.end(), word.begin(), [](char a, char b) {
               return std::tolower(static_cast<unsigned char>(a)) == b;
           });
}

// One number, not negative, and nothing after it.
bool ratioPart(std::string_view s, double& out) {
    s = trimmed(s);
    if (isLengthMathFunction(s)) {
        out = std::max(0.0f, evalLengthCalc(std::string(s), 0.0f, 16.0f));
        return true;
    }
    if (!s.empty() && s.front() == '+') {
        s.remove_prefix(1);
        if (s.empty() || s.front() == '-' || s.front() == '+') return false;
    }
    // from_chars reads "inf" and "nan", which are no CSS numbers.
    if (s.empty() || !(std::isdigit(static_cast<unsigned char>(s.front())) || s.front() == '.' || s.front() == '-'))
        return false;
    if (std::any_of(s.begin(), s.end(), [](unsigned char c) { return std::isalpha(c) && c != 'e' && c != 'E'; }))
        return false;
    const char* const end = s.data() + s.size();
    const auto [ptr, ec] = htmlayout::from_chars_fp(s.data(), end, out);
    return ec == std::errc() && ptr == end && out >= 0;
}

}  // namespace

bool AspectRatioValue::degenerate() const {
    return !(width > 0) || !(height > 0) || !std::isfinite(width) || !std::isfinite(height);
}

float AspectRatioValue::ratio() const {
    return hasRatio && !degenerate() ? static_cast<float>(width / height) : -1.0f;
}

bool parseAspectRatioValue(std::string_view text, AspectRatioValue& out) {
    out = {};
    text = trimmed(text);
    // `auto` stands before the ratio or after it, apart by white space.
    std::vector<std::string_view> words = topLevelParts(text, ' ');
    if (words.empty()) return false;
    if (isAutoWord(words.front())) {
        out.isAuto = true;
        text.remove_prefix(words.front().size());
    } else if (isAutoWord(words.back())) {
        out.isAuto = true;
        text.remove_suffix(words.back().size());
    }
    text = trimmed(text);
    if (text.empty()) return out.isAuto;

    const std::vector<std::string_view> parts = topLevelParts(text, '/');
    if (parts.empty() || parts.size() > 2 || !ratioPart(parts[0], out.width)) return false;
    out.height = 1;
    if (parts.size() == 2 && !ratioPart(parts[1], out.height)) return false;
    out.hasRatio = true;
    return true;
}

std::string aspectRatioText(const AspectRatioValue& value) {
    std::string out = value.isAuto || !value.hasRatio ? "auto" : "";
    if (!value.hasRatio) return out;
    if (!out.empty()) out += ' ';
    return out + cssNumber(value.width) + " / " + cssNumber(value.height);
}

bool interpolateAspectRatios(std::string_view from, std::string_view to, double t, std::string& out) {
    AspectRatioValue a, b;
    if (!parseAspectRatioValue(from, a) || !parseAspectRatioValue(to, b)) return false;
    if (a.isAuto != b.isAuto || !a.hasRatio || !b.hasRatio || a.degenerate() || b.degenerate()) return false;
    const double la = std::log(a.width / a.height), lb = std::log(b.width / b.height);
    const double mixed = std::exp(la + (lb - la) * t);
    if (!std::isfinite(mixed)) return false;
    AspectRatioValue value;
    value.isAuto = a.isAuto;
    value.hasRatio = true;
    value.width = mixed;
    out = aspectRatioText(value);
    return true;
}

}  // namespace htmlayout::css
